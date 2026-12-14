#pragma once

#include <vector>

#include "SimsEngine/World/RoofGrid.hpp"

namespace SimsEngine::World {

struct RoofMeshVertex {
    float X = 0;
    float Height = 0;
    float Y = 0;
    float U = 0;
    float V = 0;
    friend bool operator==(const RoofMeshVertex&, const RoofMeshVertex&) = default;
};

class RoofCellMesh {
public:
    static std::vector<RoofMeshVertex> Build(const RoofGrid& grid, int row, int column, float pitch);

    static std::vector<RoofMeshVertex> Build(int resource, float pitch);
};

}  // namespace SimsEngine::World
