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
    XMFLOAT4 camera, base, glowMetal, settings, offset, ground;
    XMUINT4 maps, extra;
    XMFLOAT4 footprints[2];
};
static_assert(sizeof(Constants) / 4 + 5 <= 64);
struct Renderer {
    ID3D12Device* dev;
    ComPtr<ID3D12RootSignature> root;
    ComPtr<ID3D12PipelineState> pipeline;
    ComPtr<ID3D12Resource> mesh, depth, readback, atlas;
    ComPtr<ID3D12Resource> shadow, light;
    ComPtr<ID3D12PipelineState> caster, particles;
    ComPtr<ID3D12DescriptorHeap> shadowDepth, shadowView;
    float floorY{};
    ComPtr<ID3D12DescriptorHeap> dsv, gui;
    ComPtr<ID3D12QueryHeap> times;
    UINT64 frequency{};
    UINT width{}, height{};
    float radius = 1;
    XMFLOAT3 center{};
    Model model;
    XMFLOAT4X4 lastVP{};
    std::vector<Vertex> posed;
    std::vector<XMFLOAT4X4> cached;
    float lastTime = -1;
    void pose() {
        auto n = model.vertices.size();
        bool animated = !model.frames.empty();
        if (animated && model.playing)
            model.time = fmodf(model.time + GetIO().DeltaTime, model.duration);
        float frame = animated ? model.time / model.duration * float(model.frames.size() / n - 1) : 0;
        size_t a = size_t(frame) * n, b = animated ? std::min(a + n, model.frames.size() - n) : 0;
        void* dst = nullptr;
        for (size_t i = 0; i < model.parts.size(); ++i) {
            auto& p = model.parts[i];
            auto pivot = XMLoadFloat3(&p.center);
            auto t = XMMatrixTranslationFromVector(-pivot) * XMMatrixScalingFromVector(XMLoadFloat3(&p.scale)) *
                     XMMatrixRotationRollPitchYawFromVector(XMLoadFloat3(&p.rotation) * (XM_PI / 180)) *
                     XMMatrixTranslationFromVector(pivot);
            XMFLOAT4X4 current;
            XMStoreFloat4x4(&current, t);
            if (lastTime == model.time && !memcmp(&cached[i], &current, sizeof(current)))
                continue;
            cached[i] = current;
            auto normal = XMMatrixTranspose(XMMatrixInverse(nullptr, t));
            for (unsigned j = p.first; j < p.first + p.count; ++j) {
                auto& v = animated ? model.frames[a + j] : model.vertices[j];
                auto pos = XMLoadFloat3(&v.position), nor = XMLoadFloat3(&v.normal);
                if (animated) {
                    auto& w = model.frames[b + j];
                    float f = frame - floorf(frame);
                    pos = XMVectorLerp(pos, XMLoadFloat3(&w.position), f);
                    nor = XMVectorLerp(nor, XMLoadFloat3(&w.normal), f);
                }
                XMStoreFloat3(&posed[j].position, XMVector3TransformCoord(pos, t));
                XMStoreFloat3(&posed[j].normal, XMVector3Normalize(XMVector3TransformNormal(nor, normal)));
            }
            if (!dst) {
                D3D12_RANGE empty{};
                check(mesh->Map(0, &empty, &dst));
            }
            memcpy(static_cast<Vertex*>(dst) + p.first, posed.data() + p.first, p.count * sizeof(Vertex));
        }
        if (dst)
            mesh->Unmap(0, nullptr);
        lastTime = model.time;
    }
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
                auto* tri = posed.data() + part.first + j;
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
        check(dev->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&shadowView)));
        heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        heap.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        check(dev->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&shadowDepth)));
        D3D12_RESOURCE_DESC tex{};
        tex.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        tex.Width = tex.Height = 2048;
        tex.SampleDesc.Count = tex.MipLevels = tex.DepthOrArraySize = 1;
        tex.Format = DXGI_FORMAT_R32_TYPELESS;
        tex.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        D3D12_HEAP_PROPERTIES hp{};
        hp.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_CLEAR_VALUE clear{DXGI_FORMAT_D32_FLOAT};
        clear.DepthStencil.Depth = 1;
        check(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &tex, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                           &clear, IID_PPV_ARGS(&shadow)));
        D3D12_DEPTH_STENCIL_VIEW_DESC ds{};
        ds.Format = DXGI_FORMAT_D32_FLOAT;
        ds.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        dev->CreateDepthStencilView(shadow.Get(), &ds, shadowDepth->GetCPUDescriptorHandleForHeapStart());
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = DXGI_FORMAT_R32_FLOAT;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Texture2D.MipLevels = 1;
        dev->CreateShaderResourceView(shadow.Get(), &srv, shadowView->GetCPUDescriptorHandleForHeapStart());
        light = buffer(256);
        D3D12_ROOT_PARAMETER params[4]{};
        D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1, 0, 0};
        params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[2].DescriptorTable = {1, &range};
        params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        params[3].Descriptor.ShaderRegister = 1;
        auto& param = params[0];
        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        param.Constants = {0, 0, sizeof(Constants) / 4};
        D3D12_ROOT_SIGNATURE_DESC desc{4, params, 0, nullptr,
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
                                             {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12},
                                             {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24}};
        D3D12_GRAPHICS_PIPELINE_STATE_DESC p{};
        p.InputLayout = {layout, 3};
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
        auto pass = p;
        pass.PS = {};
        pass.NumRenderTargets = 0;
        pass.RTVFormats[0] = DXGI_FORMAT_UNKNOWN;
        pass.RasterizerState.DepthBias = 80;
        pass.RasterizerState.SlopeScaledDepthBias = 1.4f;
        check(dev->CreateGraphicsPipelineState(&pass, IID_PPV_ARGS(&caster)));
        vs.Reset();
        ps.Reset();
        compile("sparkVS", "vs_5_1", vs.GetAddressOf());
        compile("sparkPS", "ps_5_1", ps.GetAddressOf());
        p.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
        p.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
        p.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        p.InputLayout = {};
        auto& blend = p.BlendState.RenderTarget[0];
        blend.BlendEnable = TRUE;
        blend.SrcBlend = blend.DestBlend = blend.SrcBlendAlpha = blend.DestBlendAlpha = D3D12_BLEND_ONE;
        blend.BlendOp = blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        check(dev->CreateGraphicsPipelineState(&p, IID_PPV_ARGS(&particles)));
    }
    void upload(const Model& next) {
        auto n = next.atlas.size() * sizeof(XMFLOAT4);
        auto resource = buffer(n);
        void* data;
        check(resource->Map(0, nullptr, &data));
        memcpy(data, next.atlas.data(), n);
        resource->Unmap(0, nullptr);
        atlas = resource;
    }
    void load(const fs::path& file) {
        if (file.extension() == ".hdr") {
            Model staging;
            staging.atlas = model.atlas;
            staging.environment = model.environment;
            setEnvironment(staging, file);
            upload(staging);
            model.atlas.swap(staging.atlas);
            model.environment = staging.environment;
            return;
        }
        auto next = file.extension() == ".agscene" ? readProject(file) : importScene(file);
        for (auto& part : next.parts) {
            auto lo = XMLoadFloat3(&next.vertices[part.first].position), hi = lo;
            for (unsigned j = 0; j < part.count; j++) {
                auto point = XMLoadFloat3(&next.vertices[part.first + j].position);
                lo = XMVectorMin(lo, point);
                hi = XMVectorMax(hi, point);
            }
            XMStoreFloat3(&part.extent, (hi - lo) * .5f);
            XMStoreFloat3(&part.center, (lo + hi) * .5f);
        }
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
        for (auto& v : next.frames) {
            auto x = XMLoadFloat3(&v.position);
            lo = XMVectorMin(lo, x);
            hi = XMVectorMax(hi, x);
        }
        auto nextPosed = next.vertices;
        std::vector<XMFLOAT4X4> nextCached(next.parts.size());
        upload(next);
        floorY = XMVectorGetY(lo);
        cameraReady = false;
        XMStoreFloat3(&center, (lo + hi) * .5f);
        radius = std::max(.001f, XMVectorGetX(XMVector3Length(hi - lo)) * .5f);
        posed.swap(nextPosed);
        cached.swap(nextCached);
        lastTime = -1;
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
        pose();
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
        struct Lighting {
            XMFLOAT4X4 matrix;
            XMFLOAT4 origin;
        };
        Lighting sun{};
        auto direction = XMVector3Normalize(XMVectorSet(-.6f, .8f, .42f, 0));
        XMStoreFloat4x4(&sun.matrix, XMMatrixLookAtRH(focus + direction * radius * 4, focus, XMVectorSet(0, 1, 0, 0)) *
                                         XMMatrixOrthographicRH(radius * 3, radius * 3, .01f * radius, 8 * radius));
        sun.origin = {center.x, center.y, center.z, radius};
        void* mapped;
        D3D12_RANGE empty{};
        check(light->Map(0, &empty, &mapped));
        memcpy(mapped, &sun, sizeof(sun));
        light->Unmap(0, nullptr);
        c->SetGraphicsRootConstantBufferView(3, light->GetGPUVirtualAddress());
        if (model.shadows) {
            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Transition = {shadow.Get(), 0, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                  D3D12_RESOURCE_STATE_DEPTH_WRITE};
            c->ResourceBarrier(1, &barrier);
            auto handle = shadowDepth->GetCPUDescriptorHandleForHeapStart();
            c->OMSetRenderTargets(0, nullptr, FALSE, &handle);
            c->ClearDepthStencilView(handle, D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, nullptr);
            D3D12_VIEWPORT sv{0, 0, 2048, 2048, 0, 1};
            D3D12_RECT sr{0, 0, 2048, 2048};
            c->RSSetViewports(1, &sv);
            c->RSSetScissorRects(1, &sr);
            c->SetPipelineState(caster.Get());
            Constants depthPass{};
            depthPass.vp = sun.matrix;
            for (auto& part : model.parts)
                if (part.visible) {
                    depthPass.offset = {part.offset.x, part.offset.y, part.offset.z, 0};
                    c->SetGraphicsRoot32BitConstants(0, sizeof(depthPass) / 4, &depthPass, 0);
                    c->DrawInstanced(part.count, 1, part.first, 0);
                }
            c->OMSetRenderTargets(1, &target, FALSE, &z);
            std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
            c->ResourceBarrier(1, &barrier);
            c->RSSetViewports(1, &vp);
            c->RSSetScissorRects(1, &rect);
            c->SetPipelineState(pipeline.Get());
        }
        auto heap = shadowView.Get();
        c->SetDescriptorHeaps(1, &heap);
        c->SetGraphicsRootDescriptorTable(2, heap->GetGPUDescriptorHandleForHeapStart());
        // A far depth triangle supplies the studio backdrop inside the scene scissor.
        c->SetGraphicsRootShaderResourceView(1, atlas->GetGPUVirtualAddress());
        k.ground = {center.x, floorY, center.z, model.shadows ? radius : 0};
        k.offset = {yaw, pitch, 0, 0};
        k.settings.z = exposure;
        k.maps.w = model.environment;
        k.extra.x = model.environment;
        k.extra.z = model.dust ? 1 : 0;
        k.extra.w = unsigned(GetTime() * 1000);
        for (auto& p : model.parts) {
            if (!p.visible)
                continue;
            float lift = std::max(0.f, p.center.y + p.offset.y - p.extent.y - floorY);
            float width = std::max(p.extent.x, p.extent.z);
            XMFLOAT4 candidate{p.center.x + p.offset.x, p.center.z + p.offset.z, width, expf(-9 * lift / radius)};
            for (auto& spot : k.footprints)
                if (spot.z * spot.w < candidate.z * candidate.w)
                    std::swap(candidate, spot);
        }
        k.settings.w = ratio;
        c->SetGraphicsRoot32BitConstants(0, sizeof(k) / 4, &k, 0);
        c->DrawInstanced(3, 1, 0, 0);
        for (int i = 0; i < int(model.parts.size()); i++) {
            auto& part = model.parts[i];
            if (!part.visible)
                continue;
            auto& m = part.surface;
            k.extra.y = part.emissive;
            k.footprints[0] = {part.tiling, part.normalStrength, part.emissionGain, 0};
            k.maps = part.maps;
            k.offset = {part.offset.x, part.offset.y, part.offset.z, 0};
            k.base = XMFLOAT4(m.color);
            k.glowMetal = {m.glow[0], m.glow[1], m.glow[2], m.metal};
            k.settings = {m.rough, i == selected ? 1.f : 0.f, exposure, 0};
            c->SetGraphicsRoot32BitConstants(0, sizeof(k) / 4, &k, 0);
            c->DrawInstanced(part.count, 1, part.first, 0);
        }
        if (model.sparks) {
            k.settings = {float(GetTime()) * model.speed, ratio, 0, 0};
            c->SetPipelineState(particles.Get());
            c->SetGraphicsRoot32BitConstants(0, sizeof(k) / 4, &k, 0);
            c->DrawInstanced(6, model.sparks, 0, 0);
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
fs::path choose(HWND owner, bool save, bool project = false) {
    wchar_t file[32768]{};
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner = owner;
    dialog.lpstrFile = file;
    dialog.nMaxFile = 32768;
    dialog.lpstrFilter = project ? L"Arcglass Studio scene\0*.agscene\0"
                         : save  ? L"Arcglass Material\0*.agmat\0"
                                 : L"Scene, model, HDR or material\0*.glb;*.gltf;*.agmat;*.agscene;*.hdr\0";
    dialog.lpstrDefExt = project ? L"agscene" : save ? L"agmat" : L"glb";
    dialog.Flags = OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    if (save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog))
        return file;
    return {};
}
void preset(const fs::path& file, Part& part, bool save) {
    auto& m = part.surface;
    float* fields[] = {&m.color[0], &m.color[1], &m.color[2], &m.metal, &m.rough, &m.glow[0], &m.glow[1], &m.glow[2]};
    if (save) {
        std::ofstream out(file);
        out.imbue(std::locale::classic());
        out.precision(9);
        out << "AGMAT2";
        for (auto f : fields)
            out << ' ' << *f;
        out << ' ' << part.tiling << ' ' << part.normalStrength << ' ' << part.emissionGain;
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
            if ((magic != "AGMAT1" && magic != "AGMAT2") || !(in >> v) || !std::isfinite(v) || v < 0 || v > 1)
                throw std::runtime_error("Invalid material.");
        float tile = 1, strength = 1, gain = 2;
        if (magic == "AGMAT2" && (!(in >> tile >> strength >> gain) || !(tile >= .1f && tile <= 16 && strength >= 0 &&
                                                                         strength <= 3 && gain >= 0 && gain <= 12)))
            throw std::runtime_error("Invalid material settings.");
        part.tiling = tile;
        part.normalStrength = strength;
        part.emissionGain = gain;
        for (int i = 0; i < 8; i++)
            *fields[i] = values[i];
    }
}
struct Workspace {
    int selected = 0;
    float yaw = .77f, pitch = .32f, zoom = 2.22f, exposure = .65f;
    std::string name = "Meridian.glb", message;
    Part original;
    std::array<float, 120> history{};
    unsigned head = 0;
    ImGuiTextFilter filter;
    int mode = 0;
    struct Edit {
        int index;
        Part before, after;
    };
    std::vector<Edit> undo, redo;

    Part baseline;
    int watched = -1;
    static bool changed(const Part& a, const Part& b) {
        return a.visible != b.visible || memcmp(&a.surface, &b.surface, sizeof(Material)) ||
               memcmp(&a.rotation, &b.rotation, 12) || memcmp(&a.offset, &b.offset, 12) ||
               memcmp(&a.scale, &b.scale, 12) || a.tiling != b.tiling || a.normalStrength != b.normalStrength ||
               a.emissionGain != b.emissionGain;
    }
    void historyStep(Model& model, bool forward) {
        auto& from = forward ? redo : undo;
        auto& to = forward ? undo : redo;
        if (from.empty())
            return;
        auto& e = from.back();
        selected = e.index;
        model.parts[selected] = forward ? e.after : e.before;
        original = e.before;
        to.push_back(std::move(e));
        from.pop_back();
        watched = -1;
        axis = -1;
    }
    void record(Model& model) {
        if (watched >= 0 && changed(baseline, model.parts[watched]) &&
            (watched != selected || (!IsAnyItemActive() && axis < 0))) {
            if (undo.size() == 100)
                undo.erase(undo.begin());
            undo.push_back({watched, baseline, model.parts[watched]});
            redo.clear();
            watched = -1;
        }
        if (watched != selected) {
            watched = selected;
            baseline = model.parts[selected];
        }
    }
    bool showGizmo = true;
    int axis = -1;
    ImVec2 dragStart{}, direction{};
    XMFLOAT3 initial{};
    float units{};
    bool manipulate(Renderer& r, D3D12_VIEWPORT vp) {
        auto& p = r.model.parts[selected];
        if (!r.cameraReady || !showGizmo || !p.visible) {
            axis = -1;
            return false;
        }
        auto project = [&](XMVECTOR point) {
            auto clip = XMVector3TransformCoord(point, XMLoadFloat4x4(&r.lastVP));
            return ImVec2(vp.TopLeftX + (XMVectorGetX(clip) + 1) * vp.Width * .5f,
                          vp.TopLeftY + (1 - XMVectorGetY(clip)) * vp.Height * .5f);
        };
        auto world = XMLoadFloat3(&p.center) + XMLoadFloat3(&p.offset);
        auto origin = project(world);
        auto& io = GetIO();
        auto draw = GetBackgroundDrawList();
        draw->PushClipRect({vp.TopLeftX, vp.TopLeftY}, {vp.TopLeftX + vp.Width, vp.TopLeftY + vp.Height});
        bool used = axis >= 0;
        for (int i = 0; i < 3; i++) {
            auto end = project(world + XMVectorSet(i == 0, i == 1, i == 2, 0) * r.radius * .1f);
            float dx = end.x - origin.x, dy = end.y - origin.y, len = std::hypot(dx, dy);
            if (len < .1f)
                continue;
            dx /= len;
            dy /= len;
            ImVec2 tip{origin.x + dx * 74, origin.y + dy * 74};
            float mx = io.MousePos.x - origin.x, my = io.MousePos.y - origin.y, d = mx * dx + my * dy;
            bool hover = d > 10 && d < 84 && std::abs(mx * dy - my * dx) < 9;
            if (hover && IsMouseClicked(0) && !io.WantCaptureMouse && axis < 0) {
                axis = i;
                dragStart = io.MousePos;
                initial = mode == 0 ? p.offset : mode == 1 ? p.rotation : p.scale;
                direction = {dx, dy};
                units = r.radius * .1f / len;
                used = true;
            }
            ImU32 color = hover || axis == i ? IM_COL32_WHITE
                          : i == 0           ? IM_COL32(255, 104, 89, 255)
                          : i == 1           ? IM_COL32(112, 236, 163, 255)
                                             : IM_COL32(101, 179, 255, 255);
            draw->AddLine(origin, tip, IM_COL32(8, 15, 24, 200), 6);
            draw->AddLine(origin, tip, color, 3);
            if (mode == 2)
                draw->AddRectFilled({tip.x - 10, tip.y - 10}, {tip.x + 10, tip.y + 10}, color, 2);
            else
                draw->AddCircleFilled(tip, 10, color);
            if (mode == 1)
                draw->AddCircle(tip, 14, color, 24, 2);
            draw->AddText({tip.x - 5, tip.y - 8}, IM_COL32(15, 21, 30, 255), i == 0 ? "X" : i == 1 ? "Y" : "Z");
        }
        draw->PopClipRect();
        if (axis >= 0) {
            float delta =
                ((io.MousePos.x - dragStart.x) * direction.x + (io.MousePos.y - dragStart.y) * direction.y) * units;
            auto& field = mode == 0 ? p.offset : mode == 1 ? p.rotation : p.scale;
            field = initial;
            auto& value = axis == 0 ? field.x : axis == 1 ? field.y : field.z;
            if (mode == 0)
                value += delta;
            if (mode == 1)
                value += delta * 180 / r.radius;
            if (mode == 2)
                value = std::clamp(value + delta * 2 / r.radius, .01f, 100.f);
            if (IsMouseReleased(0) || !io.MouseDown[0])
                axis = -1;
        }
        return used;
    }
    void save(Renderer& r, const fs::path& file) {
        if (file.empty())
            return;
        auto& m = r.model;
        m.active = selected;
        m.view[0] = yaw;
        m.view[1] = pitch;
        m.view[2] = zoom;
        m.view[3] = exposure;
        try {
            saveProject(file, m);
            message = "Scene saved";
            name = file.filename().string();
        } catch (const std::exception& e) {
            message = e.what();
        }
    }
    void open(Renderer& r, fs::path file) {
        if (file.empty())
            return;
        try {
            if (file.extension() == ".agmat") {
                preset(file, r.model.parts.at(selected), false);
                message = "Material applied";
                return;
            }
            r.load(file);
            if (file.extension() == ".hdr") {
                message = "HDR environment loaded";
                return;
            }
            undo.clear();
            redo.clear();
            watched = -1;
            axis = -1;
            selected = int(r.model.active);
            yaw = r.model.view[0];
            pitch = r.model.view[1];
            zoom = r.model.view[2];
            if (file.extension() != ".agscene")
                zoom = 2.95f;
            exposure = r.model.view[3];
            original = r.model.parts[selected];
            filter.Clear();
            name = file.filename().string();
            message = r.model.unsupportedMaps ? "Some texture coordinates or images are unsupported." : "";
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
        TextUnformatted(name.substr(0, 20).c_str());
        if (w > 1080) {
            SameLine(w * .36f);
            Checkbox("Gizmo", &showGizmo);
            SameLine();
            Checkbox("Shadows", &r.model.shadows);
            SameLine();
            Checkbox("Dust", &r.model.dust);
        }
        SameLine(std::max(220.f, w - 285));
        if (Button("Save scene", {125, 30}))
            save(r, choose(hwnd, true, true));
        SameLine();
        PushStyleColor(ImGuiCol_Button, ImVec4(.045f, .35f, .31f, 1));
        if (Button("Open / Import", {140, 30}))
            open(r, choose(hwnd, false));
        PopStyleColor();
        End();
        auto& parts = r.model.parts;
        if (mid >= 374) {
            SetNextWindowPos({left + 10, 69});
            SetNextWindowBgAlpha(.93f);
            Begin("##Tools", nullptr,
                  ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove |
                      ImGuiWindowFlags_NoSavedSettings);
            auto& keys = GetIO();
            const bool hot = !keys.WantTextInput && !IsAnyItemActive() && axis < 0;
            const char* labels[] = {"Move", "Rotate", "Scale"};
            ImGuiKey shortcuts[] = {ImGuiKey_W, ImGuiKey_E, ImGuiKey_R};
            for (int i = 0; i < 3; i++) {
                if (mode == i)
                    PushStyleColor(ImGuiCol_Button, ImVec4(.04f, .36f, .31f, 1));
                bool pressed = Button(labels[i]);
                if (mode == i)
                    PopStyleColor();
                if (pressed || (hot && !keys.KeyCtrl && IsKeyPressed(shortcuts[i], false))) {
                    mode = i;
                    showGizmo = true;
                }
                SameLine();
            }
            BeginDisabled(undo.empty());
            bool back = Button("Undo");
            EndDisabled();
            SameLine();
            BeginDisabled(redo.empty());
            bool next = Button("Redo");
            EndDisabled();
            if (back || (hot && keys.KeyCtrl && IsKeyPressed(ImGuiKey_Z)))
                historyStep(r.model, false);
            if (next || (hot && keys.KeyCtrl && IsKeyPressed(ImGuiKey_Y)))
                historyStep(r.model, true);
            End();
        }
        if (left) {
            panel("Outliner", 0, 59, left - 1, h - 59);
            TextColored(dim, "HIERARCHY");
            SameLine(left - 65);
            TextColored(mint, "%zu", parts.size());
            SetNextItemWidth(-1);
            if (InputTextWithHint("##Find", "Find object", filter.InputBuf, sizeof(filter.InputBuf)))
                filter.Build();
            Separator();
            BeginChild("Nodes");
            std::string group;
            bool expanded = true;
            for (int i = 0; i < int(parts.size()); ++i) {
                auto& part = parts[i];
                auto category = part.group.empty() ? std::string("Scene root") : part.group;
                if (!filter.PassFilter(part.name.c_str()))
                    continue;
                if (category != group) {
                    group = category;
                    PushID(i);
                    expanded = CollapsingHeader(group.c_str(), ImGuiTreeNodeFlags_DefaultOpen);
                    PopID();
                }
                if (!expanded && !filter.IsActive())
                    continue;
                PushID(i);
                auto cursor = GetCursorScreenPos();
                if (Selectable("##mesh", selected == i, 0, {0, 22})) {
                    selected = i;
                    original = part;
                }
                auto* draw = GetWindowDrawList();
                ImVec2 c{cursor.x + 14, cursor.y + 11};
                auto ink = part.visible ? IM_COL32(102, 219, 196, 255) : IM_COL32(92, 99, 110, 255);
                draw->AddNgon(c, 7, ink, 6, 1.5f);
                draw->AddLine({c.x - 6, c.y - 3}, c, ink);
                draw->AddLine({c.x + 6, c.y - 3}, c, ink);
                draw->AddLine(c, {c.x, c.y + 7}, ink);
                draw->AddText({cursor.x + 32, cursor.y + 3}, part.visible ? IM_COL32_WHITE : ink, part.name.c_str());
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
                original = part;
            TextWrapped("%s", part.name.c_str());
            TextColored(dim, "%u triangles", part.count / 3);
            Checkbox("Visible", &part.visible);
            TextColored(dim, mode == 0   ? "World offset    /    X   Y   Z"
                             : mode == 1 ? "Rotation    /    degrees"
                                         : "Scale    /    X   Y   Z");
            SetNextItemWidth(-1);
            if (mode == 1)
                DragFloat3("##rotation", &part.rotation.x, .5f);
            else if (mode == 2)
                DragFloat3("##scale", &part.scale.x, .01f, .01f, 100, "%.2f", ImGuiSliderFlags_AlwaysClamp);
            else
                DragFloat3("##translation", &part.offset.x, r.radius * .002f, 0, 0, "%.2f");
            Separator();
            Spacing();
            TextColored(mint, "Surface  /  GGX");
            if (part.maps.x || part.maps.y || part.maps.z || part.maps.w || part.emissive)
                TextColored(dim, "%s%s%s%s%s", part.maps.x ? "Color  " : "", part.maps.y ? "MR  " : "",
                            part.maps.z ? "Normal  " : "", part.maps.w ? "AO  " : "", part.emissive ? "Emission" : "");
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
            if (Button("Revert edits", {-1, 30})) {
                m = original.surface;
                part.tiling = original.tiling;
                part.normalStrength = original.normalStrength;
                part.emissionGain = original.emissionGain;
            }
            if (Button("Save material", {-1, 30})) {
                auto file = choose(hwnd, true);
                if (!file.empty())
                    try {
                        preset(file, part, true);
                        message = "Material saved";
                    } catch (const std::exception& e) {
                        message = e.what();
                    }
            }
            Separator();
            TextColored(dim, "Exposure");
            SliderFloat("##EV", &exposure, .2f, 3, "%.2f", ImGuiSliderFlags_AlwaysClamp);
            PopItemWidth();
            if (Button("Reset camera")) {
                yaw = .77f;
                pitch = .32f;
                zoom = 2.22f;
            }
            if (CollapsingHeader("Material details")) {
                SliderFloat("UV tile", &part.tiling, .1f, 16, "%.2f", ImGuiSliderFlags_AlwaysClamp);
                SliderFloat("Normal", &part.normalStrength, 0, 3, "%.2f", ImGuiSliderFlags_AlwaysClamp);
                SliderFloat("Glow", &part.emissionGain, 0, 12, "%.2f", ImGuiSliderFlags_AlwaysClamp);
                if (Button("Graphite"))
                    m = {{.035f, .043f, .055f, 1}, {}, .67f, .32f};
                SameLine();
                if (Button("Amber"))
                    m = {{.43f, .12f, .01f, 1}, {1, .27f, .04f}, .12f, .22f};
            }
            if (CollapsingHeader("Particle emitter")) {
                int count = int(r.model.sparks);
                if (SliderInt("Count", &count, 0, 4096, "%d", ImGuiSliderFlags_AlwaysClamp))
                    r.model.sparks = unsigned(count);
                SliderFloat("Speed", &r.model.speed, .1f, 4, "%.2f", ImGuiSliderFlags_AlwaysClamp);
                if (Button("Embers"))
                    r.model.sparks = 384;
                SameLine();
                if (Button("Stop"))
                    r.model.sparks = 0;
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
            if (r.model.duration > 0) {
                Checkbox("Play", &r.model.playing);
                SameLine();
                SetNextItemWidth(-1);
                if (SliderFloat("##Clip", &r.model.time, 0, r.model.duration, "%.2f s", ImGuiSliderFlags_AlwaysClamp))
                    r.model.playing = false;
            } else
                PlotLines("##GPU", history.data(), 120, head % 120, nullptr, 0,
                          1.15f * std::max(.01f, *std::max_element(history.begin(), history.end())), {-1, 49});
            End();
        }
        auto& io = GetIO();
        bool moving = manipulate(r, {left, 59, mid, height, 0, 1});
        if (!moving && !io.WantCaptureMouse && io.MousePos.x > left && io.MousePos.x < w - right &&
            io.MousePos.y > 59 && io.MousePos.y < 59 + height) {
            if (IsMouseReleased(0) && io.MouseDragMaxDistanceSqr[0] < 16) {
                int hit = r.pick((io.MousePos.x - left) * 2 / mid - 1, 1 - (io.MousePos.y - 59) * 2 / height);
                if (hit >= 0 && hit != selected) {
                    selected = hit;
                    original = parts[hit];
                    filter.Clear();
                }
            }
            if (IsMouseDragging(0)) {
                yaw -= io.MouseDelta.x * .009f;
                pitch = std::clamp(pitch + io.MouseDelta.y * .009f, -1.5f, 1.5f);
            }
            zoom = std::clamp(zoom * expf(-io.MouseWheel * .11f), .25f, 16.f);
        }
        record(r.model);
        GetBackgroundDrawList()->AddText({left + 18, 59 + height - 32}, IM_COL32(178, 199, 210, 255),
                                         "Click to select     Drag to orbit     Scroll to zoom");
        return {left, 59, mid, height, 0, 1};
    }
};
} // namespace
void verifyStudio(Renderer& r, Workspace& ui, const fs::path& input) {
    auto require = [](bool ok, const char* why) {
        if (!ok)
            throw std::runtime_error(why);
    };
    auto dir = fs::temp_directory_path() / ("ArcglassVerify" + std::to_string(GetCurrentProcessId()));
    require(fs::create_directory(dir), "Cannot create verification folder");
    auto scene = dir / "roundtrip.agscene", material = dir / "surface.agmat", hdr = dir / "environment.hdr";
    r.load(input);
    ui.selected = int(r.model.parts.size()) - 1;
    auto& p = r.model.parts.back();
    p.surface.rough = .237f;
    p.tiling = 3;
    p.emissionGain = 7;
    p.normalStrength = .25f;
    preset(material, p, true);
    p.tiling = 1;
    p.emissionGain = 1;
    p.normalStrength = 1;
    p.surface.rough = .9f;
    ui.open(r, material);
    require(p.surface.rough == .237f && p.tiling == 3 && p.emissionGain == 7 && p.normalStrength == .25f,
            "Preset mismatch");
    std::ofstream(material) << "AGMAT1 1 0";
    ui.open(r, material);
    require(p.surface.rough == .237f && ui.message != "Material applied", "Truncated preset accepted");
    std::ofstream(hdr, std::ios::binary) << "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 1 +X 2\nABCDEFGH";
    r.load(hdr);
    p.visible = false;
    p.offset.x = 2.125f;
    p.rotation.y = 36;
    p.scale.z = 1.5f;
    r.model.sparks = 420;
    auto frames = r.model.frames.size();
    if (frames) {
        r.model.playing = false;
        r.model.time = 0;
        r.pose();
        auto first = r.posed;
        bool moved = false;
        for (int i = 1; i < 10 && !moved; i++) {
            r.model.time = r.model.duration * i / 10;
            r.pose();
            for (size_t k = 0; k < first.size(); k++)
                if (XMVectorGetX(XMVector3Length(XMLoadFloat3(&r.posed[k].position) -
                                                 XMLoadFloat3(&first[k].position))) > 1e-5f) {
                    moved = true;
                    break;
                }
        }
        require(moved, "No animated displacement");
    }
    ui.yaw = 1.3f;
    auto n = r.model.vertices.size(), a = r.model.atlas.size();
    auto group = p.group;
    auto map = p.maps.x;
    ui.save(r, scene);
    require(ui.message == "Scene saved", "Scene write failed");
    ui.yaw = 0;
    ui.selected = 0;
    p.visible = true;
    p.surface.rough = .8f;
    ui.open(r, scene);
    auto& q = r.model.parts.back();
    require(ui.yaw == 1.3f && size_t(ui.selected) + 1 == r.model.parts.size() && !q.visible && q.offset.x == 2.125f &&
                q.rotation.y == 36 && q.scale.z == 1.5f && r.model.sparks == 420 && q.tiling == 3 &&
                r.model.frames.size() == frames && q.surface.rough == .237f && q.group == group &&
                r.model.vertices.size() == n && r.model.atlas.size() == a && r.model.environment && q.maps.x == map,
            "Scene mismatch");
    fs::resize_file(scene, 12);
    ui.open(r, scene);
    require(!ui.message.empty() && r.model.vertices.size() == n && !r.model.parts.back().visible,
            "Bad scene replaced active model");
    fs::remove(scene);
    fs::remove(material);
    fs::remove(hdr);
    fs::remove(dir);
}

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
    workspace.original = renderer.model.parts.front();
    if (argc == 3 && std::string(argv[1]) == "--verify-studio") {
        verifyStudio(renderer, workspace, fs::absolute(argv[2]));
        return 0;
    }
    bool capture = argc == 2 && std::string(argv[1]) == "--gpu-capture";
    bool checkUI = argc == 2 && std::string(argv[1]) == "--verify-ui";
    int step = 0;
    bool tour = argc == 2 && std::string(argv[1]) == "--tour";
    if (tour) {
        workspace.showGizmo = false;
        renderer.model.dust = true;
        renderer.model.sparks = 320;
    }
    if (argc == 3 && std::string(argv[1]) == "--environment")
        renderer.load(fs::absolute(argv[2]));
    if (argc == 2 && !capture && !tour && !checkUI)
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
        if (checkUI) {
            // Exercise the default 1440 x 900 layout without moving the system cursor.
            auto& io = GetIO();
            io.ConfigInputTrickleEventQueue = false;
            io.AddFocusEvent(true);
            if (step < 21 && step % 7 == 0) {
                workspace.mode = step / 7;
                if (step)
                    workspace.historyStep(renderer.model, false);
            }
            if (step < 21)
                io.AddMousePosEvent(step % 7 < 4 ? 763.f : 802.f, 606.f);
            else
                io.AddMousePosEvent(step < 27 ? 85.f : 1160.f, step < 27 ? 256.f : 564.f);
            io.AddMouseButtonEvent(0, (step < 21 && (step % 7 == 3 || step % 7 == 4)) || step == 24 || step == 29);
        }
        NewFrame();
        if (tour)
            workspace.yaw = .77f + float(GetTime()) * .42f;
        auto vp = workspace.ui(hwnd, renderer, float(desc.width), float(desc.height));
        if (checkUI && step == 6 && renderer.model.parts.front().offset.x <= 0)
            throw std::runtime_error("X handle missed");
        if (checkUI && step == 13 && renderer.model.parts.front().rotation.x <= 0)
            throw std::runtime_error("Rotate missed");
        if (checkUI && ++step == 33) {
            if (renderer.model.parts.front().scale.x <= 1)
                throw std::runtime_error("X handle missed");
            if (workspace.selected == 0)
                throw std::runtime_error("Hierarchy click missed");
            if (renderer.model.parts[workspace.selected].surface.rough != .24f)
                throw std::runtime_error("Copper click missed");
            workspace.historyStep(renderer.model, false);
            if (renderer.model.parts[workspace.selected].surface.rough == .24f)
                throw std::runtime_error("Undo missed");
            workspace.historyStep(renderer.model, true);
            if (renderer.model.parts[workspace.selected].surface.rough != .24f)
                throw std::runtime_error("Redo missed");
            EndFrame();
            break;
        }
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
