#pragma once
#include <filesystem>
#include <string>
#include <vector>

#include <DirectXMath.h>

struct Vertex {
    DirectX::XMFLOAT3 position, normal;
    DirectX::XMFLOAT2 uv{};
};
struct Material {
    float color[4]{1, 1, 1, 1};
    float glow[3]{};
    float metal = 1, rough = 1;
};
struct Part {
    std::string name, group;
    DirectX::XMUINT4 maps{};
    DirectX::XMFLOAT3 center{}, extent{};
    unsigned emissive{};
    unsigned first{}, count{};
    Material surface;
    DirectX::XMFLOAT3 offset{};
    DirectX::XMFLOAT3 rotation{}, scale{1, 1, 1};
    float tiling = 1, normalStrength = 1, emissionGain = 2;
    int parent = -1;
    unsigned inputs = 7;
    bool visible = true;
};
struct Influence {
    DirectX::XMFLOAT3 bind{};
    unsigned part{};
    DirectX::XMUINT4 ids{};
    DirectX::XMFLOAT4 weight{};
};
struct Model {
    bool captureRig = false;
    std::vector<Influence> influences;
    std::vector<DirectX::XMFLOAT4X4> bones, second;
    float blend = 0;

    std::vector<Vertex> vertices;
    std::vector<Part> parts;
    std::vector<DirectX::XMFLOAT4> atlas{{0, 0, 0, 0}};
    unsigned environment{};
    unsigned unsupportedMaps{};
    float view[4]{.77f, .32f, 2.22f, .65f};
    unsigned active{};
    std::vector<Vertex> frames;
    float duration{}, time{};
    bool playing = true;
    unsigned sparks = 0;
    float speed = 1;
    bool alpine = false;
    bool shadows = true, dust = false;
};
Model importScene(const std::filesystem::path& path);

void saveProject(const std::filesystem::path&, Model&);
Model readProject(const std::filesystem::path&);
void setEnvironment(Model&, const std::filesystem::path&);

// A bounded forest keeps malformed files and drag operations out of recursive UI code.
inline bool validForest(const Model& m) {
    for (auto& p : m.parts) {
        int depth = 0;
        for (int i = p.parent; i != -1; i = m.parts[i].parent)
            if (i < 0 || size_t(i) >= m.parts.size() || ++depth > 32)
                return false;
    }
    return true;
}
inline bool setParent(Model& m, int child, int parent) {
    if (child < 0 || size_t(child) >= m.parts.size())
        return false;
    auto& p = m.parts[child];
    int previous = p.parent;
    p.parent = parent;
    if (validForest(m))
        return true;
    p.parent = previous;
    return false;
}
