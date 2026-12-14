#include "SimsEngine/World/RoofShade.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>

#include "SimsEngine/World/RoofMath.hpp"
#include "SimsEngine/World/RoofShapeMesh.hpp"

namespace SimsEngine::World {

const std::array<std::pair<float, float>, 8>& RoofShade::Directions() {
    static const auto directions = [] {
        std::array<std::pair<float, float>, 8> result;
        for (int i = 0; i < 8; i++) {
            const float angle = i * std::numbers::pi_v<float> / 4;
            result[static_cast<std::size_t>(i)] = {std::cos(angle), std::sin(angle)};
        }
        return result;
    }();
    return directions;
}

RoofShade::RoofShade(int tiles) : size(tiles * PerTile) {
    top.assign(static_cast<std::size_t>(size * size), -std::numeric_limits<float>::infinity());
}

void RoofShade::AddSurface(std::span<const RoofMeshVertex> triangles) {
    for (std::size_t i = 0; i + 2 < triangles.size(); i += 3) {
        const auto a = triangles[i], b = triangles[i + 1], c = triangles[i + 2];
        const float denom = (b.Y - c.Y) * (a.X - c.X) + (c.X - b.X) * (a.Y - c.Y);
        if (std::abs(denom) < 1e-8f) continue;
        const int x0 = std::max(0, RoofMath::ToInt32(std::floor(RoofMath::Min(a.X, RoofMath::Min(b.X, c.X)) * PerTile)));
        const int x1 = std::min(size - 1, RoofMath::ToInt32(std::ceil(RoofMath::Max(a.X, RoofMath::Max(b.X, c.X)) * PerTile)));
        const int y0 = std::max(0, RoofMath::ToInt32(std::floor(RoofMath::Min(a.Y, RoofMath::Min(b.Y, c.Y)) * PerTile)));
        const int y1 = std::min(size - 1, RoofMath::ToInt32(std::ceil(RoofMath::Max(a.Y, RoofMath::Max(b.Y, c.Y)) * PerTile)));
        for (int cy = y0; cy <= y1; cy++)
            for (int cx = x0; cx <= x1; cx++) {
                const float x = (cx + 0.5f) / PerTile, y = (cy + 0.5f) / PerTile;
                const float wa = ((b.Y - c.Y) * (x - c.X) + (c.X - b.X) * (y - c.Y)) / denom;
                const float wb = ((c.Y - a.Y) * (x - c.X) + (a.X - c.X) * (y - c.Y)) / denom;
                const float wc = 1.0f - wa - wb;
                if (wa < -1e-3f || wb < -1e-3f || wc < -1e-3f) continue;
                float& cell = top[static_cast<std::size_t>(cy * size + cx)];
                cell = RoofMath::Max(cell, wa * a.Height + wb * b.Height + wc * c.Height);
            }
    }
}

void RoofShade::AddBlock(int x, int y, float height) {
    for (int cy = y * PerTile; cy < (y + 1) * PerTile; cy++)
        for (int cx = x * PerTile; cx < (x + 1) * PerTile; cx++)
            if (static_cast<std::uint32_t>(cx) < static_cast<std::uint32_t>(size) &&
                static_cast<std::uint32_t>(cy) < static_cast<std::uint32_t>(size)) {
                float& cell = top[static_cast<std::size_t>(cy * size + cx)];
                cell = RoofMath::Max(cell, height);
            }
}

float RoofShade::Top(float x, float y) const {
    const int cx = RoofMath::ToInt32(std::floor(x * PerTile)), cy = RoofMath::ToInt32(std::floor(y * PerTile));
    return static_cast<std::uint32_t>(cx) < static_cast<std::uint32_t>(size) &&
                   static_cast<std::uint32_t>(cy) < static_cast<std::uint32_t>(size)
               ? top[static_cast<std::size_t>(cy * size + cx)]
               : -std::numeric_limits<float>::infinity();
}

std::vector<RoofMeshVertex> RoofShade::Film(std::span<const RoofMeshVertex> triangles) const {
    std::vector<RoofMeshVertex> output;
    for (std::size_t i = 0; i + 2 < triangles.size(); i += 3) {
        const std::array<RoofMeshVertex, 3> corners = {triangles[i], triangles[i + 1], triangles[i + 2]};
        const auto p = corners[0], q = corners[1], r = corners[2];
        const float denom = (q.X - p.X) * (r.Y - p.Y) - (q.Y - p.Y) * (r.X - p.X);
        if (std::abs(denom) < 1e-6f) continue;
        const float slopeX = ((q.Height - p.Height) * (r.Y - p.Y) - (r.Height - p.Height) * (q.Y - p.Y)) / denom;
        const float slopeY = ((r.Height - p.Height) * (q.X - p.X) - (q.Height - p.Height) * (r.X - p.X)) / denom;
        const auto alongX = [](const RoofMeshVertex& v) { return v.X; };
        const auto alongY = [](const RoofMeshVertex& v) { return v.Y; };
        const int x0 = RoofMath::ToInt32(std::floor(RoofMath::LinqMin(corners, alongX) / Cell));
        const int x1 = RoofMath::ToInt32(std::ceil(RoofMath::LinqMax(corners, alongX) / Cell));
        const int y0 = RoofMath::ToInt32(std::floor(RoofMath::LinqMin(corners, alongY) / Cell));
        const int y1 = RoofMath::ToInt32(std::ceil(RoofMath::LinqMax(corners, alongY) / Cell));
        for (int cy = y0; cy < y1; cy++)
            for (int cx = x0; cx < x1; cx++) {
                auto piece = RoofShapeMesh::ClipAxis(corners, true, cx * Cell, true);
                piece = RoofShapeMesh::ClipAxis(piece, true, (cx + 1) * Cell, false);
                piece = RoofShapeMesh::ClipAxis(piece, false, cy * Cell, true);
                piece = RoofShapeMesh::ClipAxis(piece, false, (cy + 1) * Cell, false);
                if (piece.size() < 3) continue;
                auto shaded = piece;
                for (auto& v : shaded) {
                    v.U = 0.5f;
                    v.V = Occlusion(v.X, v.Y, v.Height, slopeX, slopeY);
                }
                if (std::all_of(shaded.begin(), shaded.end(), [](const RoofMeshVertex& v) { return v.V < 0.01f; }))
                    continue;
                for (std::size_t k = 1; k + 1 < shaded.size(); k++) {
                    output.push_back(shaded[0]);
                    output.push_back(shaded[k]);
                    output.push_back(shaded[k + 1]);
                }
            }
    }
    return output;
}

float RoofShade::Occlusion(float x, float y, float height, float slopeX, float slopeY) const {
    float sum = 0.0f;
    for (const auto& [dx, dy] : Directions()) {
        float best = 0.0f;
        for (const float radius : Radii) {
            const float rise = Top(x + dx * radius, y + dy * radius) - (height + (slopeX * dx + slopeY * dy) * radius);
            if (rise <= 0.03f) continue;
            best = RoofMath::Max(best, rise / std::sqrt(rise * rise + radius * radius) * (1.0f - radius * 0.55f));
        }
        sum += best;
    }
    return std::clamp(sum / static_cast<int>(Directions().size()) * 1.6f, 0.0f, 1.0f);
}

}  // namespace SimsEngine::World
