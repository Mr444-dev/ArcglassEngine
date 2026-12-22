#include "Scene.h"
#define CGLTF_IMPLEMENTATION
#include <algorithm>
#include <fstream>
#include <memory>
#include <stdexcept>

#include "third_party/cgltf/cgltf.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_HDR
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_MAX_DIMENSIONS 8192
#include <unordered_map>

#include "third_party/stb/stb_image.h"
using namespace DirectX;
namespace {
void require(bool ok, const char* message) {
    if (!ok)
        throw std::runtime_error(message);
}
std::vector<unsigned char> readImage(const std::filesystem::path& file) {
    auto n = std::filesystem::file_size(file);
    require(n > 0 && n <= 64 * 1024 * 1024, "Invalid image size.");
    std::vector<unsigned char> bytes(n);
    require(bool(std::ifstream(file, std::ios::binary).read((char*)bytes.data(), n)), "Cannot read image.");
    return bytes;
}
unsigned decode(Model& model, const unsigned char* data, int n, bool hdr) {
    int w, h, c;
    require(stbi_info_from_memory(data, n, &w, &h, &c) && w > 0 && h > 0 && w <= 8192 && h <= 8192 &&
                size_t(w) * h + model.atlas.size() + 1 <= 25165824,
            "Image invalid or exceeds texture budget.");
    auto start = unsigned(model.atlas.size());
    size_t count = size_t(w) * h;
    std::unique_ptr<void, decltype(&stbi_image_free)> pixels(hdr ? (void*)stbi_loadf_from_memory(data, n, &w, &h, &c, 4)
                                                                 : (void*)stbi_load_from_memory(data, n, &w, &h, &c, 4),
                                                             stbi_image_free);
    require(bool(pixels), "Unsupported image format.");
    model.atlas.resize(start + count + 1);
    model.atlas[start] = {float(w), float(h), 0, 0};
    for (size_t i = 0; i < count; i++) {
        auto a = static_cast<unsigned char*>(pixels.get()) + 4 * i;
        model.atlas[start + i + 1] = hdr ? XMFLOAT4(static_cast<float*>(pixels.get()) + 4 * i)
                                         : XMFLOAT4(a[0] / 255.f, a[1] / 255.f, a[2] / 255.f, a[3] / 255.f);
    }
    return start;
}
struct Images {
    std::filesystem::path dir;
    std::unordered_map<const cgltf_image*, unsigned> cache;
    unsigned get(Model& m, const cgltf_texture_view& v) {
        if (!v.texture)
            return 0;
        auto im = v.texture->image;
        if (!im || v.texcoord != 0 || v.has_transform) {
            m.unsupportedMaps++;
            return 0;
        }
        if (cache.contains(im))
            return cache.at(im);
        if (auto b = im->buffer_view) {
            auto data = cgltf_buffer_view_data(b);
            require(data && b->size <= 64000000, "Invalid image view.");
            return cache[im] = decode(m, data, int(b->size), false);
        }
        std::string uri = im->uri ? im->uri : "";
        if (uri.empty() || uri.find_first_of("/\\:%") != std::string::npos) {
            m.unsupportedMaps++;
            return 0;
        }
        auto path = dir / uri;
        require(std::filesystem::canonical(path).parent_path() == std::filesystem::canonical(dir),
                "Image outside model directory.");
        auto bytes = readImage(path);
        return cache[im] = decode(m, bytes.data(), int(bytes.size()), false);
    }
};
void append(Images& images, Model& model, const cgltf_node& node, const cgltf_primitive& mesh) {
    require(mesh.type == cgltf_primitive_type_triangles && !node.skin && !mesh.targets_count &&
                !mesh.has_draco_mesh_compression,
            "Only static uncompressed triangles are supported.");
    auto pos = cgltf_find_accessor(&mesh, cgltf_attribute_type_position, 0);
    auto normal = cgltf_find_accessor(&mesh, cgltf_attribute_type_normal, 0);
    require(pos && pos->type == cgltf_type_vec3 && (!normal || normal->type == cgltf_type_vec3),
            "Expected three component positions and normals.");
    const auto count = mesh.indices ? mesh.indices->count : pos->count;
    require(count && count % 3 == 0 && count <= 6000000 - model.vertices.size(), "Invalid or oversized mesh.");
    XMFLOAT4X4 matrix;
    cgltf_node_transform_world(&node, &matrix.m[0][0]);
    auto world = XMLoadFloat4x4(&matrix);
    float det = XMVectorGetX(XMMatrixDeterminant(world));
    require(std::isfinite(det) && std::abs(det) > 1e-14f, "Singular node transform.");
    auto normals = XMMatrixTranspose(XMMatrixInverse(nullptr, world));
    auto uv = cgltf_find_accessor(&mesh, cgltf_attribute_type_texcoord, 0);
    Part part;
    for (auto parent = node.parent; parent; parent = parent->parent) {
        if (parent->name)
            require(strnlen(parent->name, 4097) <= 4096, "Group name too long.");
        if (parent->name)
            part.group = std::string(parent->name) + (part.group.empty() ? "" : " / " + part.group);
        require(part.group.size() < 4096, "Node hierarchy too deep.");
    }
    require(model.parts.size() < 100000, "Scene exceeds 100,000 parts.");
    const char* label = node.name ? node.name : node.mesh->name ? node.mesh->name : "Mesh";
    require(strnlen(label, 8193) <= 8192, "Mesh name too long.");
    part.name = label;
    part.first = static_cast<unsigned>(model.vertices.size());
    part.count = static_cast<unsigned>(count);
    if (auto mat = mesh.material) {
        auto& p = mat->pbr_metallic_roughness;
        std::copy_n(p.base_color_factor, 4, part.surface.color);
        std::copy_n(mat->emissive_factor, 3, part.surface.glow);
        part.surface.metal = p.metallic_factor;
        part.surface.rough = p.roughness_factor;
        if (uv)
            part.emissive = images.get(model, mat->emissive_texture);
        if (uv)
            part.maps = {images.get(model, p.base_color_texture), images.get(model, p.metallic_roughness_texture),
                         images.get(model, mat->normal_texture), images.get(model, mat->occlusion_texture)};
    }
    for (size_t j = 0; j < count; ++j) {
        size_t i = mesh.indices ? cgltf_accessor_read_index(mesh.indices, j) : j;
        Vertex v{};
        if (uv)
            require(i < uv->count && uv->type == cgltf_type_vec2 && cgltf_accessor_read_float(uv, i, &v.uv.x, 2) &&
                        std::isfinite(v.uv.x) && std::isfinite(v.uv.y),
                    "Invalid texture coordinates.");
        require(i < pos->count && cgltf_accessor_read_float(pos, i, &v.position.x, 3), "Invalid position.");
        auto p = XMVector3TransformCoord(XMLoadFloat3(&v.position), world);
        require(!XMVector3IsNaN(p) && !XMVector3IsInfinite(p), "Invalid vertex.");
        XMStoreFloat3(&v.position, p);
        if (normal) {
            require(i < normal->count && cgltf_accessor_read_float(normal, i, &v.normal.x, 3), "Invalid normal.");
            XMStoreFloat3(&v.normal, XMVector3Normalize(XMVector3TransformNormal(XMLoadFloat3(&v.normal), normals)));
        }
        model.vertices.push_back(v);
        if (!normal && j % 3 == 2) {
            auto* tri = model.vertices.data() + model.vertices.size() - 3;
            auto origin = XMLoadFloat3(&tri[0].position);
            auto n = XMVector3Cross(XMLoadFloat3(&tri[1].position) - origin, XMLoadFloat3(&tri[2].position) - origin);
            XMStoreFloat3(&tri[0].normal, XMVector3Normalize(det < 0 ? -n : n));
            tri[1].normal = tri[2].normal = tri[0].normal;
        }
    }
    model.parts.push_back(std::move(part));
}
} // namespace
Model importScene(const std::filesystem::path& path) {
    auto size = std::filesystem::file_size(path);
    require(size && size <= 128 * 1024 * 1024, "Expected a file up to 128 MiB.");
    std::vector<char> bytes(size);
    require(bool(std::ifstream(path, std::ios::binary).read(bytes.data(), size)), "Read failed.");
    cgltf_options opt{};
    cgltf_data* raw = nullptr;
    require(cgltf_parse(&opt, bytes.data(), size, &raw) == cgltf_result_success, "Invalid glTF 2.0.");
    std::unique_ptr<cgltf_data, decltype(&cgltf_free)> data(raw, cgltf_free);
    size_t budget = 128 * 1024 * 1024;
    for (size_t i = 0; i < data->buffers_count; ++i) {
        const auto& buf = data->buffers[i];
        require(buf.size <= budget, "Buffer budget exceeded.");
        budget -= buf.size;
        if (buf.uri) {
            std::string uri(buf.uri);
            if (uri.starts_with("data:")) {
                auto split = uri.find(";base64,");
                require(split != std::string::npos && (uri.size() - split - 8) * 3 / 4 >= buf.size,
                        "Invalid embedded data.");
            } else {
                require(uri.find_first_of("/\\:%") == std::string::npos && uri.ends_with(".bin"),
                        "Use a GLB or a sibling .bin file.");
                auto file = path.parent_path() / uri;
                require(std::filesystem::canonical(file).parent_path() ==
                            std::filesystem::canonical(path.parent_path()),
                        "Buffer outside model directory.");
                auto* mem = std::malloc(buf.size);
                require(mem != nullptr, "Buffer allocation failed.");
                data->buffers[i].data = mem;
                data->buffers[i].data_free_method = cgltf_data_free_method_memory_free;
                require(bool(std::ifstream(file, std::ios::binary).read((char*)mem, buf.size)), "Missing buffer.");
            }
        }
    }
    require(cgltf_load_buffers(&opt, raw, nullptr) == cgltf_result_success &&
                cgltf_validate(raw) == cgltf_result_success,
            "Invalid geometry buffers.");
    Model model;
    Images images{path.parent_path()};
    auto scene = data->scene ? data->scene : data->scenes_count ? data->scenes : nullptr;
    for (size_t i = 0; i < data->nodes_count; ++i) {
        auto& n = data->nodes[i];
        if (!n.mesh)
            continue;
        auto root = &n;
        while (root->parent)
            root = root->parent;
        if (scene &&
            std::find(scene->nodes, scene->nodes + scene->nodes_count, root) == scene->nodes + scene->nodes_count)
            continue;
        for (size_t j = 0; j < n.mesh->primitives_count; ++j)
            append(images, model, n, n.mesh->primitives[j]);
    }
    require(!model.parts.empty(), "No visible mesh nodes.");
    return model;
}

void setEnvironment(Model& m, const std::filesystem::path& file) {
    auto bytes = readImage(file);
    require(stbi_is_hdr_from_memory(bytes.data(), int(bytes.size())), "Expected Radiance HDR.");
    if (m.environment)
        m.atlas.resize(m.environment);
    m.environment = decode(m, bytes.data(), int(bytes.size()), true);
}
