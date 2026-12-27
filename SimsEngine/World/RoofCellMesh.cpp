#include "Base/FloatClass.hpp"
#include "SimsEngine/World/RoofCellMesh.hpp"

#include <cmath>
#include <utility>

#include "Base/Exceptions.hpp"
#include "SimsEngine/World/LotRoof.hpp"

namespace SimsEngine::World {

std::vector<RoofMeshVertex> RoofCellMesh::Build(const RoofGrid& grid, int row, int column, float pitch) {
    if (!grid.Has(row, column)) return {};
    const auto [resource, turns] = grid.MeshResource(row, column);
    auto vertices = Build(resource, pitch);
    for (auto& vertex : vertices) {
        float x = vertex.X;
        float y = vertex.Y;
        switch (turns & 3) {
            case 1: x = vertex.Y; y = 0.5f - vertex.X; break;
            case 2: x = 0.5f - vertex.X; y = 0.5f - vertex.Y; break;
            case 3: x = 0.5f - vertex.Y; y = vertex.X; break;
            default: break;
        }
        vertex.X = column * 0.5f + y;
        vertex.Y = row * 0.5f + x;
        vertex.Height = vertex.Height + grid.Height(row, column) * pitch * 0.5f;
    }
    // Preserves upward-facing triangle winding order after the axis swap.
    for (std::size_t i = 0; i < vertices.size(); i += 3) std::swap(vertices[i + 1], vertices[i + 2]);
    return vertices;
}

std::vector<RoofMeshVertex> RoofCellMesh::Build(int resource, float pitch) {
    if (!Base::IsFinite(pitch) || pitch < 0 || pitch > LotRoof::MaxPitch)
        throw Base::ArgumentOutOfRangeException("pitch");
    if (resource == 255) return {};
    std::vector<RoofMeshVertex> vertices;
    switch (resource) {
        case 256:
            vertices = {
                {0, 0, 0, 1, 1}, {0, 0, 0.5f, 1, 0}, {0.25f, 0.25f, 0.25f, 0.5f, 0.5f},
                {0, 0, 0, 0, 1}, {0.25f, 0.25f, 0.25f, 0.5f, 0.5f}, {0.5f, 0, 0, 1, 1},
                {0.5f, 0, 0, 0, 1}, {0.25f, 0.25f, 0.25f, 0.5f, 0.5f}, {0.5f, 0, 0.5f, 1, 1},
                {0, 0, 0.5f, 1, 1}, {0.5f, 0, 0.5f, 0, 1}, {0.25f, 0.25f, 0.25f, 0.5f, 0.5f},
            };
            break;
        case 264:
            vertices = {
                {0, 0, 0, 0, 1}, {0, 0.25f, 0.25f, 0, 0.5f}, {0.25f, 0.25f, 0.25f, 0.5f, 0.5f},
                {0, 0, 0, 0, 1}, {0.25f, 0.25f, 0.25f, 0.5f, 0.5f}, {0.5f, 0, 0, 1, 1},
                {0.5f, 0, 0, 0, 1}, {0.25f, 0.25f, 0.25f, 0.5f, 0.5f}, {0.5f, 0, 0.5f, 1, 1},
                {0, 0, 0.5f, 1, 1}, {0.25f, 0.25f, 0.25f, 0.5f, 0.5f}, {0, 0.25f, 0.25f, 1, 0.5f},
                {0, 0, 0.5f, 1, 1}, {0.5f, 0, 0.5f, 0, 1}, {0.25f, 0.25f, 0.25f, 0.5f, 0.5f},
            };
            break;
        case 265:
            vertices = {
                {0, 0, 0, 0, 1}, {0, 0.25f, 0.25f, 0, 0.5f}, {0.5f, 0.25f, 0.25f, 1, 0.5f},
                {0, 0, 0, 0, 1}, {0.5f, 0.25f, 0.25f, 1, 0.5f}, {0.5f, 0, 0, 1, 1},
                {0, 0.25f, 0.25f, 1, 0.5f}, {0, 0, 0.5f, 1, 1}, {0.5f, 0.25f, 0.25f, 0, 0.5f},
                {0, 0, 0.5f, 1, 1}, {0.5f, 0, 0.5f, 0, 1}, {0.5f, 0.25f, 0.25f, 0, 0.5f},
            };
            break;
        case 266:
            vertices = {
                {0, 0, 0, 0, 1}, {0, 0.25f, 0.25f, 0, 0.5f}, {0.5f, 0, 0, 1, 1},
                {0.5f, 0, 0, 1, 1}, {0, 0.25f, 0.25f, 0, 0.5f}, {0.25f, 0.25f, 0.25f, 0.5f, 0.5f},
                {0.5f, 0, 0, 0, 1}, {0.25f, 0.25f, 0.25f, 0.5f, 0.5f}, {0.5f, 0, 0.5f, 1, 1},
                {0.25f, 0.25f, 0.25f, 0.5f, 0.5f}, {0, 0.25f, 0.25f, 1, 0.5f}, {0, 0, 0.5f, 1, 1},
                {0.25f, 0.25f, 0.25f, 0.5f, 0.5f}, {0, 0, 0.5f, 0, 1}, {0.25f, 0.25f, 0.5f, 0, 0.5f},
                {0.25f, 0.25f, 0.25f, 0.5f, 0.5f}, {0.25f, 0.25f, 0.5f, 1, 0.5f}, {0.5f, 0, 0.5f, 1, 1},
            };
            break;
        case 270:
            vertices = {
                {0, 0, 0, 1, 1}, {0.25f, 0.25f, 0.25f, 0.5f, 0.5f}, {0.25f, 0.25f, 0, 1, 0.5f},
                {0, 0, 0, 0, 1}, {0, 0.25f, 0.25f, 0, 0.5f}, {0.25f, 0.25f, 0.25f, 0.5f, 0.5f},
                {0, 0.25f, 0.25f, 1, 0.5f}, {0, 0, 0.5f, 1, 1}, {0.25f, 0.25f, 0.25f, 0.5f, 0.5f},
                {0, 0, 0.5f, 0, 1}, {0.25f, 0.25f, 0.5f, 0, 0.5f}, {0.25f, 0.25f, 0.25f, 0.5f, 0.5f},
                {0.25f, 0.25f, 0, 0, 0.5f}, {0.25f, 0.25f, 0.5f, 1, 0.5f}, {0.5f, 0, 0.5f, 1, 1},
                {0.25f, 0.25f, 0, 0, 0.5f}, {0.5f, 0, 0.5f, 1, 1}, {0.5f, 0, 0, 0, 1},
            };
            break;
        case 271:
            vertices = {
                {0, 0, 0, 0, 1}, {0, 0.25f, 0.25f, 0, 0.5f}, {0.25f, 0.25f, 0.25f, 0.5f, 0.5f},
                {0, 0.25f, 0.25f, 1, 0.5f}, {0, 0, 0.5f, 1, 1}, {0.25f, 0.25f, 0.25f, 0.5f, 0.5f},
                {0.25f, 0.25f, 0.25f, 0.5f, 0.5f}, {0, 0, 0.5f, 0, 1}, {0.25f, 0.25f, 0.5f, 0, 0.5f},
                {0.25f, 0.25f, 0.25f, 0.5f, 0.5f}, {0.25f, 0.25f, 0.5f, 1, 0.5f}, {0.5f, 0, 0.5f, 1, 1},
                {0.25f, 0.25f, 0.25f, 0.5f, 0.5f}, {0.5f, 0, 0.5f, 0, 1}, {0.5f, 0.25f, 0.25f, 0, 0.5f},
                {0.25f, 0.25f, 0.25f, 0.5f, 0.5f}, {0.5f, 0.25f, 0.25f, 1, 0.5f}, {0.5f, 0, 0, 1, 1},
                {0.25f, 0.25f, 0, 0, 0.5f}, {0.25f, 0.25f, 0.25f, 0.5f, 0.5f}, {0.5f, 0, 0, 0, 1},
                {0, 0, 0, 1, 1}, {0.25f, 0.25f, 0.25f, 0.5f, 0.5f}, {0.25f, 0.25f, 0, 1, 0.5f},
            };
            break;
        case 3:
            vertices = {
                {0, 0, 0, 1, 1}, {0.5f, 0.5f, 0.5f, 0, 0}, {0.5f, 0.5f, 0, 1, 0},
                {0, 0, 0, 1, 1}, {0, 0, 0.5f, 0, 1}, {0.5f, 0.5f, 0.5f, 0, 0},
            };
            break;
        case 4:
            vertices = {
                {0, 0, 0, 0, 1}, {0, 0.5f, 0.5f, 0, 0}, {0.5f, 0, 0, 1, 1},
                {0.5f, 0, 0, 0, 1}, {0, 0.5f, 0.5f, 1, 0}, {0.5f, 0, 0.5f, 1, 1},
            };
            break;
        case 9:
            vertices = {
                {0, 0.5f, 0, 0, 1}, {0, 0, 0.5f, 1, 0.5f}, {0.5f, 0.5f, 0.5f, 0, 0},
                {0, 0.5f, 0, 0, 0}, {0.5f, 0.5f, 0.5f, 0, 1}, {0.5f, 0, 0, 1, 0.5f},
            };
            break;
        case 13:
            vertices = {
                {0, 0.5f, 0, 0, 0}, {0, 0.5f, 0.5f, 1, 0}, {0.5f, 0, 0, 0, 1},
                {0, 0.5f, 0.5f, 0, 0}, {0.5f, 0.5f, 0.5f, 1, 0}, {0.5f, 0, 0, 1, 1},
            };
            break;
        default: throw Base::ArgumentOutOfRangeException("Unknown roof mesh resource");
    }
    for (auto& vertex : vertices) vertex.Height = vertex.Height * pitch;
    return vertices;
}

}  // namespace SimsEngine::World
