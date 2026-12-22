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
    bool shadows = true, dust = false;
};
Model importScene(const std::filesystem::path& path);

void saveProject(const std::filesystem::path&, Model&);
Model readProject(const std::filesystem::path&);
void setEnvironment(Model&, const std::filesystem::path&);
