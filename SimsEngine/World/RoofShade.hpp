#pragma once

#include <array>
#include <span>
#include <utility>
#include <vector>

#include "SimsEngine/World/RoofCellMesh.hpp"

namespace SimsEngine::World {

class RoofShade {
private:
    static constexpr int PerTile = 8;
    static constexpr float Cell = 0.25f;
    static constexpr float Radii[] = {0.12f, 0.3f, 0.55f, 0.85f};
    static const std::array<std::pair<float, float>, 8>& Directions();
    std::vector<float> top;
    int size;

public:
    explicit RoofShade(int tiles);

    void AddSurface(std::span<const RoofMeshVertex> triangles);

    void AddBlock(int x, int y, float height);

private:
    float Top(float x, float y) const;

public:
    std::vector<RoofMeshVertex> Film(std::span<const RoofMeshVertex> triangles) const;

private:
    float Occlusion(float x, float y, float height, float slopeX, float slopeY) const;
};

}  // namespace SimsEngine::World
