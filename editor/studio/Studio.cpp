#include "engine/platform/Platform.h"
#include "engine/platform/Window.h"
#include "engine/rhi/src/d3d12/D3D12Device.h"

#include <algorithm>
#include <array>
#include <format>
#include <fstream>
#include <stdexcept>

#include "Scene.h"
#include <DirectXCollision.h>
#include <backends/imgui_impl_dx12.h>
#include <backends/imgui_impl_win32.h>
#include <commctrl.h>
#include <commdlg.h>
#include <d3dcompiler.h>
#include <imgui.h>
using namespace DirectX;
using namespace Engine;
using namespace Engine::RHI;
namespace fs = std::filesystem;
using namespace ImGui;
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);
static LRESULT CALLBACK events(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (ImGui_ImplWin32_WndProcHandler(h, m, w, l))
        return 1;
    return DefSubclassProc(h, m, w, l);
}
static void check(HRESULT hr) {
    if (FAILED(hr))
        throw std::runtime_error(std::format("D3D12 error {:x}", unsigned(hr)));
}
struct Constants {
    XMFLOAT4X4 vp;
    XMFLOAT4 camera, base, glowMetal, settings, offset;
};
struct Renderer {
    ID3D12Device* dev;
    ComPtr<ID3D12RootSignature> root;
    ComPtr<ID3D12PipelineState> pipeline;
    ComPtr<ID3D12Resource> mesh, depth, readback;
    ComPtr<ID3D12DescriptorHeap> dsv, gui;
    ComPtr<ID3D12QueryHeap> times;
    UINT64 frequency{};
    UINT width{}, height{};
    float radius = 1;
    XMFLOAT3 center{};
    Model model;
    XMFLOAT4X4 lastVP{};
    bool cameraReady = false;
    int pick(float x, float y) const {
        if (!cameraReady)
            return -1;
        auto inverse = XMMatrixInverse(nullptr, XMLoadFloat4x4(&lastVP));
        auto origin = XMVector3TransformCoord(XMVectorSet(x, y, 0, 1), inverse);
        auto ray = XMVector3Normalize(XMVector3TransformCoord(XMVectorSet(x, y, 1, 1), inverse) - origin);
        float nearest = FLT_MAX;
        int result = -1;
        for (int i = 0; i < int(model.parts.size()); i++) {
            auto& part = model.parts[i];
            if (!part.visible)
                continue;
            auto local = origin - XMLoadFloat3(&part.offset);
            for (unsigned j = 0; j < part.count; j += 3) {
                auto* tri = model.vertices.data() + part.first + j;
                float distance;
                if (TriangleTests::Intersects(local, ray, XMLoadFloat3(&tri[0].position),
                                              XMLoadFloat3(&tri[1].position), XMLoadFloat3(&tri[2].position),
                                              distance) &&
                    distance < nearest) {
                    result = i;
                    nearest = distance;
                }
            }
        }
        return result;
    }
    ComPtr<ID3D12Resource> buffer(UINT64 size, bool read = false) {
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = read ? D3D12_HEAP_TYPE_READBACK : D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC d{};
        d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        d.Width = size;
        d.Height = d.DepthOrArraySize = d.MipLevels = d.SampleDesc.Count = 1;
        d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        ComPtr<ID3D12Resource> result;
        check(dev->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &d,
                                           read ? D3D12_RESOURCE_STATE_COPY_DEST : D3D12_RESOURCE_STATE_GENERIC_READ,
                                           nullptr, IID_PPV_ARGS(&result)));
        return result;
    }
    Renderer(D3D12::D3D12Device& device, fs::path folder) : dev((ID3D12Device*)device.GetNativeDevice()) {
        D3D12_DESCRIPTOR_HEAP_DESC heap{D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1};
        check(dev->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&dsv)));
        heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        heap.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        check(dev->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&gui)));
        D3D12_QUERY_HEAP_DESC q{D3D12_QUERY_HEAP_TYPE_TIMESTAMP, 2};
        check(dev->CreateQueryHeap(&q, IID_PPV_ARGS(&times)));
        check(device.GetDirectQueue()->GetTimestampFrequency(&frequency));
        readback = buffer(16, true);
        D3D12_ROOT_PARAMETER param{};
        param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        param.Constants = {0, 0, sizeof(Constants) / 4};
        D3D12_ROOT_SIGNATURE_DESC desc{1, &param, 0, nullptr,
                                       D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        ComPtr<ID3DBlob> sig, vs, ps;
        check(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &sig, nullptr));
        check(dev->CreateRootSignature(0, sig->GetBufferPointer(), sig->GetBufferSize(), IID_PPV_ARGS(&root)));
        auto compile = [&](auto entry, auto target, ID3DBlob** bin) {
            ComPtr<ID3DBlob> error;
            HRESULT hr = D3DCompileFromFile((folder / L"Studio.hlsl").c_str(), nullptr, nullptr, entry, target,
                                            D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, bin, &error);
            if (FAILED(hr) && error)
                throw std::runtime_error((char*)error->GetBufferPointer());
            check(hr);
        };
        compile("vs", "vs_5_1", vs.GetAddressOf());
        compile("ps", "ps_5_1", ps.GetAddressOf());
        D3D12_INPUT_ELEMENT_DESC layout[] = {{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0},
                                             {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12}};
        D3D12_GRAPHICS_PIPELINE_STATE_DESC p{};
        p.InputLayout = {layout, 2};
        p.pRootSignature = root.Get();
        p.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
        p.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
        p.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        p.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        p.RasterizerState.DepthClipEnable = TRUE;
        p.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        p.SampleMask = UINT_MAX;
        p.SampleDesc.Count = 1;
        p.NumRenderTargets = 1;
        p.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
        p.DSVFormat = DXGI_FORMAT_D32_FLOAT;
        p.DepthStencilState.DepthEnable = TRUE;
        p.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
        p.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
        p.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        check(dev->CreateGraphicsPipelineState(&p, IID_PPV_ARGS(&pipeline)));
    }
    void load(const fs::path& file) {
        auto next = importScene(file);
        auto size = next.vertices.size() * sizeof(Vertex);
        auto gpu = buffer(size);
        void* dst = nullptr;
        check(gpu->Map(0, nullptr, &dst));
        memcpy(dst, next.vertices.data(), size);
        gpu->Unmap(0, nullptr);
        auto lo = XMLoadFloat3(&next.vertices.front().position), hi = lo;
        for (auto& v : next.vertices) {
            auto x = XMLoadFloat3(&v.position);
            lo = XMVectorMin(lo, x);
            hi = XMVectorMax(hi, x);
        }
        XMStoreFloat3(&center, (lo + hi) * .5f);
        radius = std::max(.001f, XMVectorGetX(XMVector3Length(hi - lo)) * .5f);
        model = std::move(next);
        mesh = gpu;
    }
    void resize(UINT w, UINT h) {
        if (w == width && h == height)
            return;
        D3D12_RESOURCE_DESC d{};
        d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        d.Width = w;
        d.Height = h;
        d.SampleDesc.Count = d.DepthOrArraySize = d.MipLevels = 1;
        d.Format = DXGI_FORMAT_D32_FLOAT;
        d.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        D3D12_CLEAR_VALUE clear{DXGI_FORMAT_D32_FLOAT};
        clear.DepthStencil.Depth = 1;
        D3D12_HEAP_PROPERTIES hp{};
        hp.Type = D3D12_HEAP_TYPE_DEFAULT;
        depth.Reset();
        check(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_DEPTH_WRITE, &clear,
                                           IID_PPV_ARGS(&depth)));
        dev->CreateDepthStencilView(depth.Get(), nullptr, dsv->GetCPUDescriptorHandleForHeapStart());
        width = w;
        height = h;
    }
    void draw(ID3D12GraphicsCommandList* c, D3D12_CPU_DESCRIPTOR_HANDLE target, D3D12_VIEWPORT vp, int selected,
              float yaw, float pitch, float zoom, float exposure) {
        auto z = dsv->GetCPUDescriptorHandleForHeapStart();
        c->EndQuery(times.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0);
        c->OMSetRenderTargets(1, &target, FALSE, &z);
        c->ClearDepthStencilView(z, D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, nullptr);
        c->RSSetViewports(1, &vp);
        D3D12_RECT rect{LONG(vp.TopLeftX), LONG(vp.TopLeftY), LONG(vp.TopLeftX + vp.Width),
                        LONG(vp.TopLeftY + vp.Height)};
        c->RSSetScissorRects(1, &rect);
        c->SetGraphicsRootSignature(root.Get());
        c->SetPipelineState(pipeline.Get());
        c->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        D3D12_VERTEX_BUFFER_VIEW vb{mesh->GetGPUVirtualAddress(), UINT(model.vertices.size() * sizeof(Vertex)),
                                    sizeof(Vertex)};
        c->IASetVertexBuffers(0, 1, &vb);
        auto focus = XMLoadFloat3(&center);
        float ratio = vp.Width / vp.Height;
        auto eye =
            focus + XMVectorSet(sinf(yaw) * cosf(pitch), sinf(pitch), cosf(yaw) * cosf(pitch), 0) * radius * zoom;
        Constants k{};
        XMStoreFloat4x4(&k.vp, XMMatrixLookAtRH(eye, focus, XMVectorSet(0, 1, 0, 0)) *
                                   XMMatrixPerspectiveFovRH(.76f, ratio, radius * .005f, radius * 40));
        XMStoreFloat4(&k.camera, eye);
        lastVP = k.vp;
        cameraReady = true;
        // A far depth triangle supplies the studio backdrop inside the scene scissor.
        k.settings.w = ratio;
        c->SetGraphicsRoot32BitConstants(0, sizeof(k) / 4, &k, 0);
        c->DrawInstanced(3, 1, 0, 0);
        for (int i = 0; i < int(model.parts.size()); i++) {
            auto& part = model.parts[i];
            if (!part.visible)
                continue;
            auto& m = part.surface;
            k.offset = {part.offset.x, part.offset.y, part.offset.z, 0};
            k.base = XMFLOAT4(m.color);
            k.glowMetal = {m.glow[0], m.glow[1], m.glow[2], m.metal};
            k.settings = {m.rough, i == selected ? 1.f : 0.f, exposure, 0};
            c->SetGraphicsRoot32BitConstants(0, sizeof(k) / 4, &k, 0);
            c->DrawInstanced(part.count, 1, part.first, 0);
        }
        c->EndQuery(times.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 1);
        c->ResolveQueryData(times.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0, 2, readback.Get(), 0);
    }
    double milliseconds() {
        void* data;
        D3D12_RANGE range{0, 16};
        check(readback->Map(0, &range, &data));
        auto t = static_cast<UINT64*>(data);
        double ms = 1000. * double(t[1] - t[0]) / frequency;
        D3D12_RANGE empty{};
        readback->Unmap(0, &empty);
        return ms;
    }
};
namespace {
constexpr ImVec4 mint{.39f, .91f, .76f, 1}, dim{.62f, .69f, .76f, 1};
void panel(const char* label, float x, float y, float w, float h) {
    SetNextWindowPos({x, y});
    SetNextWindowSize({w, h});
    Begin(label, nullptr,
          ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus |
              ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse);
}
void theme(const fs::path& dir) {
    auto& io = GetIO();
    io.IniFilename = nullptr;
    auto file = (dir / "Inter.ttf").string();
    if (fs::exists(file))
        io.Fonts->AddFontFromFileTTF(file.c_str(), 16.f);
    auto& s = GetStyle();
    s.WindowPadding = {16, 14};
    s.FramePadding = {9, 7};
    s.ItemSpacing = {8, 9};
    s.FrameRounding = 5;
    s.GrabRounding = 5;
    s.ScrollbarSize = 10;
    s.WindowBorderSize = 0;
    auto* c = s.Colors;
    c[ImGuiCol_WindowBg] = {.073f, .09f, .12f, 1};
    c[ImGuiCol_Text] = {.9f, .93f, .96f, 1};
    c[ImGuiCol_FrameBg] = c[ImGuiCol_Button] = {.14f, .17f, .22f, 1};
    c[ImGuiCol_SliderGrab] = c[ImGuiCol_CheckMark] = c[ImGuiCol_PlotLines] = mint;
    c[ImGuiCol_Header] = c[ImGuiCol_ButtonActive] = {.06f, .30f, .29f, 1};
    c[ImGuiCol_HeaderHovered] = c[ImGuiCol_ButtonHovered] = c[ImGuiCol_FrameBgHovered] = {.15f, .31f, .34f, 1};
}
fs::path choose(HWND owner, bool save) {
    wchar_t file[32768]{};
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner = owner;
    dialog.lpstrFile = file;
    dialog.nMaxFile = 32768;
    dialog.lpstrFilter = save ? L"Arcglass Material\0*.agmat\0" : L"Model or material\0*.glb;*.gltf;*.agmat\0";
    dialog.lpstrDefExt = save ? L"agmat" : L"glb";
    dialog.Flags = OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    if (save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog))
        return file;
    return {};
}
void preset(const fs::path& file, Material& m, bool save) {
    float* fields[] = {&m.color[0], &m.color[1], &m.color[2], &m.metal, &m.rough, &m.glow[0], &m.glow[1], &m.glow[2]};
    if (save) {
        std::ofstream out(file);
        out.imbue(std::locale::classic());
        out.precision(9);
        out << "AGMAT1";
        for (auto f : fields)
            out << ' ' << *f;
        out.close();
        if (!out)
            throw std::runtime_error("Cannot write material.");
    } else {
        std::ifstream in(file);
        in.imbue(std::locale::classic());
        std::string magic;
        in >> magic;
        float values[8];
        for (auto& v : values)
            if (magic != "AGMAT1" || !(in >> v) || !std::isfinite(v) || v < 0 || v > 1)
                throw std::runtime_error("Invalid material.");
        for (int i = 0; i < 8; i++)
            *fields[i] = values[i];
    }
}
struct Workspace {
    int selected = 0;
    float yaw = .77f, pitch = .32f, zoom = 2.22f, exposure = .65f;
    std::string name = "Meridian.glb", message;
    Material original;
    std::array<float, 120> history{};
    unsigned head = 0;
    ImGuiTextFilter filter;
    void open(Renderer& r, fs::path file) {
        if (file.empty())
            return;
        try {
            if (file.extension() == ".agmat") {
                preset(file, r.model.parts.at(selected).surface, false);
                message = "Material applied";
                return;
            }
            r.load(file);
            selected = 0;
            original = r.model.parts.front().surface;
            filter.Clear();
            name = file.filename().string();
            message = r.model.unsupportedMaps ? "Factor preview only. Texture maps omitted." : "";
        } catch (const std::exception& e) {
            message = e.what();
        }
    }
    D3D12_VIEWPORT ui(HWND hwnd, Renderer& r, float w, float h) {
        float left = std::clamp(w * .19f, 188.f, 290.f), right = std::clamp(w * .225f, 250.f, 340.f);
        bool narrow = w < 840;
        if (narrow)
            left = 0;
        if (w < 540)
            right = 0;
        float mid = std::max(1.f, w - left - right);
        float bottom = h > 560 ? 114.f : 0;
        float height = std::max(1.f, h - 59 - bottom);
        panel("Header", 0, 0, w, 57);
        TextColored(mint, "ARCGLASS");
        SameLine(125);
        TextColored(dim, "/");
        SameLine();
        TextUnformatted(name.c_str());
        if (w > 900) {
            SameLine(w * .46f);
            TextColored(mint, "Material studio");
        }
        SameLine(std::max(260.f, w - 156));
        PushStyleColor(ImGuiCol_Button, ImVec4(.045f, .35f, .31f, 1));
        if (Button("Import file", {140, 30}))
            open(r, choose(hwnd, false));
        PopStyleColor();
        End();
        auto& parts = r.model.parts;
        if (left) {
            panel("Outliner", 0, 59, left - 1, h - 59);
            TextColored(dim, "SCENE OBJECTS");
            SameLine(left - 65);
            TextColored(mint, "%zu", parts.size());
            SetNextItemWidth(-1);
            if (InputTextWithHint("##Find", "Find object", filter.InputBuf, sizeof(filter.InputBuf)))
                filter.Build();
            Separator();
            BeginChild("Nodes");
            ImGuiListClipper clipper;
            std::vector<int> rows;
            for (int i = 0; i < int(parts.size()); ++i)
                if (filter.PassFilter(parts[i].name.c_str()))
                    rows.push_back(i);
            clipper.Begin(int(rows.size()));
            while (clipper.Step())
                for (int j = clipper.DisplayStart; j < clipper.DisplayEnd; j++) {
                    int i = rows[j];
                    PushID(i);
                    if (Selectable(std::format("{:02}    {}", i + 1, parts[i].name).c_str(), selected == i, 0,
                                   {0, 24})) {
                        selected = i;
                        original = parts[i].surface;
                    }
                    PopID();
                }
            EndChild();
            End();
        }
        if (right) {
            panel("Properties", w - right + 1, 59, right - 1, h - 59);
            BeginChild("Scroll");
            TextColored(dim, "INSPECTOR");
            int previous = selected;
            if (narrow) {
                if (Button("Previous"))
                    selected = (selected + int(parts.size()) - 1) % int(parts.size());
                SameLine();
                if (Button("Next"))
                    selected = (selected + 1) % int(parts.size());
            }
            auto& part = parts[selected];
            if (previous != selected)
                original = part.surface;
            TextUnformatted(part.name.c_str());
            TextColored(dim, "%u triangles", part.count / 3);
            Checkbox("Visible", &part.visible);
            TextColored(dim, "Position offset");
            SetNextItemWidth(-1);
            DragFloat3("##translation", &part.offset.x, r.radius * .002f, 0, 0, "%.2f");
            Separator();
            Spacing();
            TextColored(mint, "Surface  /  GGX");
            auto& m = part.surface;
            PushItemWidth(-1);
            TextColored(dim, "Base color");
            ColorEdit3("##Base", m.color, ImGuiColorEditFlags_Float);
            TextColored(dim, "Metallic");
            SliderFloat("##Metal", &m.metal, 0, 1, "%.2f", ImGuiSliderFlags_AlwaysClamp);
            TextColored(dim, "Roughness");
            SliderFloat("##Rough", &m.rough, .06f, 1, "%.2f", ImGuiSliderFlags_AlwaysClamp);
            TextColored(dim, "Emission");
            ColorEdit3("##Emit", m.glow, ImGuiColorEditFlags_Float);
            if (Button("Copper"))
                m = {{.95f, .38f, .16f, 1}, {}, 1, .24f};
            SameLine();
            if (Button("Ceramic"))
                m = {{.78f, .8f, .83f, 1}, {}, 0, .42f};
            if (Button("Revert edits", {-1, 30}))
                m = original;
            if (Button("Save material", {-1, 30})) {
                auto file = choose(hwnd, true);
                if (!file.empty())
                    try {
                        preset(file, m, true);
                        message = "Material saved";
                    } catch (const std::exception& e) {
                        message = e.what();
                    }
            }
            Separator();
            TextColored(dim, "Exposure");
            SliderFloat("##EV", &exposure, .2f, 3);
            PopItemWidth();
            if (Button("Reset camera")) {
                yaw = .77f;
                pitch = .32f;
                zoom = 2.22f;
            }
            TextWrapped("%s", message.c_str());
            EndChild();
            End();
        }
        if (bottom) {
            panel("Telemetry", left, h - bottom + 1, mid, bottom - 1);
            TextColored(mint, "GPU   %.3f ms", history[(head + 119) % 120]);
            SameLine();
            TextColored(dim, "/   %zu triangles    /   D3D12", r.model.vertices.size() / 3);
            PlotLines("##GPU", history.data(), 120, head % 120, nullptr, 0,
                      1.15f * std::max(.01f, *std::max_element(history.begin(), history.end())), {-1, 49});
            End();
        }
        auto& io = GetIO();
        if (!io.WantCaptureMouse && io.MousePos.x > left && io.MousePos.x < w - right && io.MousePos.y > 59 &&
            io.MousePos.y < 59 + height) {
            if (IsMouseReleased(0) && io.MouseDragMaxDistanceSqr[0] < 16) {
                int hit = r.pick((io.MousePos.x - left) * 2 / mid - 1, 1 - (io.MousePos.y - 59) * 2 / height);
                if (hit >= 0 && hit != selected) {
                    selected = hit;
                    original = parts[hit].surface;
                    filter.Clear();
                }
            }
            if (IsMouseDragging(0)) {
                yaw -= io.MouseDelta.x * .009f;
                pitch = std::clamp(pitch + io.MouseDelta.y * .009f, -1.5f, 1.5f);
            }
            zoom = std::clamp(zoom * expf(-io.MouseWheel * .11f), .25f, 16.f);
        }
        GetBackgroundDrawList()->AddText({left + 18, 79}, IM_COL32(178, 199, 210, 255), "Perspective    /    Lit");
        GetBackgroundDrawList()->AddText({left + 18, 59 + height - 32}, IM_COL32(178, 199, 210, 255),
                                         "Click to select     Drag to orbit     Scroll to zoom");
        return {left, 59, mid, height, 0, 1};
    }
};
} // namespace
int main(int argc, char** argv) try {
    Platform::Initialize();
    Platform::Window window;
    Platform::WindowDesc desc{};
    desc.width = 1440;
    desc.height = 900;
    desc.title = "Arcglass Studio";
    desc.resizable = true;
    if (!window.Initialize(desc))
        return 1;
    auto hwnd = static_cast<HWND>(window.GetNativeHandle());
    auto& device = static_cast<D3D12::D3D12Device&>(RHIDevice::Get());
    if (!device.Initialize(hwnd, desc.width, desc.height))
        return 2;
    auto swap = device.CreateSwapChain(hwnd, desc.width, desc.height);
    auto list = device.CreateCommandList();
    if (!swap || !list)
        return 3;
    wchar_t exe[32768]{};
    GetModuleFileNameW(nullptr, exe, 32768);
    auto dir = fs::path(exe).parent_path();
    Renderer renderer(device, dir);
    renderer.load(dir / "Meridian.glb");
    Workspace workspace;
    workspace.original = renderer.model.parts.front().surface;
    bool capture = argc == 2 && std::string(argv[1]) == "--gpu-capture";
    if (argc == 2 && !capture)
        workspace.open(renderer, fs::absolute(argv[1]));
    IMGUI_CHECKVERSION();
    CreateContext();
    theme(dir);
    if (!ImGui_ImplWin32_Init(hwnd) ||
        !ImGui_ImplDX12_Init(renderer.dev, 2, DXGI_FORMAT_R8G8B8A8_UNORM, renderer.gui.Get(),
                             renderer.gui->GetCPUDescriptorHandleForHeapStart(),
                             renderer.gui->GetGPUDescriptorHandleForHeapStart()))
        return 4;
    SetWindowSubclass(hwnd, events, 1, 0);
    window.SetResizeCallback([&](unsigned w, unsigned h) {
        if (!w || !h)
            return;
        device.WaitForGPU();
        swap->Resize(w, h);
        desc.width = w;
        desc.height = h;
    });
    std::vector<double> samples;
    samples.reserve(300);
    while (window.PollEvents()) {
        if (IsIconic(hwnd)) {
            Sleep(40);
            continue;
        }
        renderer.resize(desc.width, desc.height);
        ImGui_ImplDX12_NewFrame();
        ImGui_ImplWin32_NewFrame();
        NewFrame();
        auto vp = workspace.ui(hwnd, renderer, float(desc.width), float(desc.height));
        Render();
        auto target = swap->GetCurrentBackBuffer();
        list->Reset(nullptr);
        list->TransitionBarrier(target, ResourceState::RenderTarget);
        list->ClearRenderTarget(target, .037f, .052f, .075f, 1);
        auto cmd = static_cast<ID3D12GraphicsCommandList*>(list->GetNativeCommandList());
        D3D12_CPU_DESCRIPTOR_HANDLE color{target->GetRTVDescriptorHandle()};
        renderer.draw(cmd, color, vp, workspace.selected, workspace.yaw, workspace.pitch, workspace.zoom,
                      workspace.exposure);
        cmd->OMSetRenderTargets(1, &color, FALSE, nullptr);
        auto heap = renderer.gui.Get();
        cmd->SetDescriptorHeaps(1, &heap);
        ImGui_ImplDX12_RenderDrawData(GetDrawData(), cmd);
        list->TransitionBarrier(target, ResourceState::Present);
        list->Close();
        device.ExecuteCommandList(list.get());
        swap->Present(true);
        device.WaitForGPU();
        auto ms = renderer.milliseconds();
        workspace.history[workspace.head++ % 120] = float(ms);
        if (capture && workspace.head > 60) {
            samples.push_back(ms);
            if (samples.size() == 300) {
                std::ofstream out("studio-gpu.csv");
                out << "frame,gpu_ms\n";
                for (size_t i = 0; i < samples.size(); i++)
                    out << i + 1 << ',' << samples[i] << '\n';
                out.close();
                if (!out)
                    return 5;
                break;
            }
        }
    }
    RemoveWindowSubclass(hwnd, events, 1);
    ImGui_ImplDX12_Shutdown();
    ImGui_ImplWin32_Shutdown();
    DestroyContext();
    return 0;
} catch (const std::exception& e) {
    std::ofstream("studio-error.log") << e.what();
    return 1;
}
