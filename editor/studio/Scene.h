#pragma once
#include <filesystem>
#include <string>
#include <vector>

#include <DirectXMath.h>

struct Vertex {
    DirectX::XMFLOAT3 position, normal;
};
struct Material {
    float color[4]{1, 1, 1, 1};
    float glow[3]{};
    float metal = 1, rough = 1;
};
struct Part {
    std::string name;
    unsigned first{}, count{};
    Material surface;
    DirectX::XMFLOAT3 offset{};
    bool visible = true;
};
struct Model {
    std::vector<Vertex> vertices;
    std::vector<Part> parts;
    unsigned unsupportedMaps{};
};
Model importScene(const std::filesystem::path& path);
