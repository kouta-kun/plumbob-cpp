// SceneExporter.Foundations.cs
#include <algorithm>
#include <cmath>
#include <deque>

#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/World/LotFloors.hpp"
#include "SimsEngine/World/LotTiles.hpp"
#include "SimsEngine/World/LotWalls.hpp"
#include "SimsEngine/World/RoomMap.hpp"
#include "SimsSimulation/SceneDepth.hpp"
#include "SimsSimulation/SceneExporter.hpp"

namespace SimsSimulation {

using namespace SimsEngine;
using SimsEngine::World::LotFoundation;
using Vertex = SceneExporter::Vertex;

namespace {

constexpr float FoundationSideDepthBias = 0.0001f;
constexpr float FoundationTopDepthBias = SceneDepth::FloorBias + 0.0001f;
constexpr float WallCornerReachLeft = 5.0f / 32.0f;
constexpr float WallCornerReachRight = 9.0f / 64.0f;
constexpr float WallDiagonalEndReach = 1.0f / 8.0f;
constexpr float UnderWallSideDepthBias = -0.0001f;
constexpr int StairwellSoilSize = 32;

using VertexLists = Base::Dictionary<int, std::vector<Vertex>>;

int DirectionIndex(int dx, int dy) {
    for (std::size_t i = 0; i < LotFoundation::Directions.size(); i++)
        if (LotFoundation::Directions[i] == std::pair<int, int>{dx, dy}) return static_cast<int>(i);
    return -1;
}

bool SameFoundation(const LotFoundation& a, const LotFoundation& b) {
    for (int x = 0; x < World::LotWalls::Size; x++)
        for (int y = 0; y < World::LotWalls::Size; y++)
            if (a.IsFoundation(x, y) != b.IsFoundation(x, y) || a.RaisedHalf(x, y) != b.RaisedHalf(x, y) || a.Units(x, y) != b.Units(x, y) ||
                a.Pattern(x, y) != b.Pattern(x, y) || a.IsSteps(x, y) != b.IsSteps(x, y) || a.StepsDirection(x, y) != b.StepsDirection(x, y))
                return false;
    return true;
}

}  // namespace

float SceneExporter::FoundationAreaLift(const LotFoundation* foundation, int left, int top, int right, int bottom) {
    if (!foundation) return 0.0f;
    float lift = 0.0f;
    for (int x = left; x < right; x++)
        for (int y = top; y < bottom; y++) lift = std::max(lift, foundation->TileTopLift(x, y));
    return lift;
}

std::vector<std::uint8_t> SceneExporter::StairwellSoil(float shade) {
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(StairwellSoilSize * StairwellSoilSize * 4));
    const auto clampByte = [](float value) {
        const float clamped = std::min(std::max(value, 0.0f), 255.0f);
        return static_cast<std::uint8_t>(clamped);
    };
    for (int py = 0; py < StairwellSoilSize; py++)
        for (int px = 0; px < StairwellSoilSize; px++) {
            std::uint32_t hash = static_cast<std::uint32_t>(px * 73856093) ^ static_cast<std::uint32_t>(py * 19349663);
            hash ^= hash >> 13;
            hash = hash * 0x5bd1e995u;
            hash ^= hash >> 15;
            const float grain = shade * (0.86f + static_cast<float>(hash & 0xff) / 255.0f * 0.28f) *
                                (1.0f - static_cast<float>(py) / static_cast<float>(StairwellSoilSize) * 0.12f);
            const auto i = static_cast<std::size_t>((py * StairwellSoilSize + px) * 4);
            pixels[i] = clampByte(92.0f * grain);
            pixels[i + 1] = clampByte(68.0f * grain);
            pixels[i + 2] = clampByte(46.0f * grain);
            pixels[i + 3] = 255;
        }
    return pixels;
}

int SceneExporter::Stories(const Formats::IffFile& lot, const Simulation::SimulationWorld* world) {
    return World::LotTiles::BuiltStories(lot, world ? &world->WalkOrder : nullptr);
}

SceneExporter::UpperFoundationResult SceneExporter::UpperFoundation(const LotFoundation* foundation, const Formats::IffFile& lot,
                                                                    Simulation::SimulationWorld& world) {
    if (!foundation) return {};
    const int stories = Stories(lot, &world);
    std::vector<World::LotFloors> floors;
    std::vector<World::LotWalls> walls;
    for (int level = 2; level < 2 + std::max(0, stories - 1); level++) floors.push_back(World::LotFloors::Read(lot, level));
    for (int level = 2; level < 2 + std::max(0, stories - 1); level++) walls.push_back(World::LotWalls::Read(lot, level));
    const auto groundRooms = world.LotRoomMaps.GetValueOrDefault(1);
    auto upper = foundation->WithOverhangs(groundRooms.get(), [&](int x, int y) {
        for (const auto& level : floors)
            if (level.At(x, y) != 0) return true;
        for (auto& level : walls)
            if (level.At(x, y)[0] != 0) return true;
        return false;
    });
    UpperFoundationResult result;
    result.SameAsGround = SameFoundation(*foundation, upper);
    result.Value = std::move(upper);
    return result;
}

std::optional<std::vector<float>> SceneExporter::OverhangLift(const LotFoundation* ground, const UpperFoundationResult& upper,
                                                              int viewLevel, int lotSize) {
    if (viewLevel < 2 || Simulation::LotGeometry::IsBasement(viewLevel) || !ground || !upper.Value || upper.SameAsGround)
        return std::nullopt;
    std::vector<float> lift(static_cast<std::size_t>(lotSize * lotSize));
    for (int y = 0; y < lotSize; y++)
        for (int x = 0; x < lotSize; x++)
            lift[static_cast<std::size_t>(y * lotSize + x)] =
                upper.Value->TileTopLift(x, y) - (ground->IsWholeFoundation(x, y) ? ground->TileTopLift(x, y) : 0.0f);
    return lift;
}

std::optional<std::vector<float>> SceneExporter::FoundationRoofCellLift(const LotFoundation* foundation, const World::RoofGrid& grid) {
    if (!foundation || !foundation->Any()) return std::nullopt;
    const int size = grid.Size();
    std::vector<float> lift(static_cast<std::size_t>(size * size));
    std::vector<int> component(static_cast<std::size_t>(size * size));
    int next = 0;
    std::deque<int> queue;
    std::vector<int> members;
    for (int start = 0; start < size * size; start++) {
        if (component[static_cast<std::size_t>(start)] != 0 || !grid.Has(start / size, start % size)) continue;
        component[static_cast<std::size_t>(start)] = ++next;
        queue.push_back(start);
        members.clear();
        float highest = 0.0f;
        while (!queue.empty()) {
            const int cell = queue.front();
            queue.pop_front();
            members.push_back(cell);
            const int row = cell / size, column = cell % size;
            highest = std::max(highest, foundation->TileTopLift(column / 2, row / 2));
            for (const auto& [dr, dc] : {std::pair<int, int>{-1, 0}, {1, 0}, {0, -1}, {0, 1}}) {
                const int r = row + dr, c = column + dc;
                if (r < 0 || c < 0 || r >= size || c >= size) continue;
                const int neighbour = r * size + c;
                if (component[static_cast<std::size_t>(neighbour)] != 0 || !grid.Has(r, c)) continue;
                component[static_cast<std::size_t>(neighbour)] = next;
                queue.push_back(neighbour);
            }
        }
        for (const int cell : members) lift[static_cast<std::size_t>(cell)] = highest;
    }
    return lift;
}

void SceneExporter::EmitFoundations(const LotFoundation& foundation, const LotCamera& camera, int lotSize,
                                    const std::function<float(float, float)>& ground, const FoundationTop& top,
                                    const std::function<std::optional<FoundationSide>(std::uint16_t, bool)>& side,
                                    const std::function<std::optional<int>(int, int)>& room,
                                    const std::function<std::optional<int>(int, int)>& roomAtPosition,
                                    const std::function<bool(int, int)>& include, const std::function<bool(int, int, int)>& walled,
                                    std::vector<Mesh>& meshes, std::vector<MeshVertex>& meshVertices) {
    using Base::Vector2;
    using Base::Vector3;
    const auto point = [&](float x, float y, float lift) { return Vector3(x, y, ground(x, y) + lift); };

    const auto project = [&](Vector3 p, float u, float v, float bias, std::optional<Vector3> normal = std::nullopt) {
        const auto screen = camera.Project(p.X, p.Y, p.Z);
        const float depth = std::min(std::max(camera.Depth(p.X, p.Y, p.Z / 40.0f) + bias, 0.001f), 0.999f);
        const Vector3 n = normal ? *normal : Vector3(0.0f, 1.0f, 0.0f);
        return Vertex{screen.X, screen.Y, depth, u, v, n.X, n.Y, n.Z};
    };

    const auto facesCamera = [&](int dx, int dy) {
        const auto outward = camera.CameraPoint(static_cast<float>(dx), static_cast<float>(dy)) - camera.CameraPoint(0.0f, 0.0f);
        return outward.X + outward.Y > 0.0f;
    };

    const auto facingRoom = [&](int tileX, int tileY, int direction) -> std::optional<int> {
        const int half = foundation.RaisedHalf(tileX, tileY);
        const auto [dx, dy] = LotFoundation::Directions[static_cast<std::size_t>(direction)];
        int inTileX, inTileY;
        if (LotFoundation::HalfTouches(half, direction)) {
            inTileX = 8 + dx * 9;
            inTileY = 8 + dy * 9;
        } else {
            switch (half) {
                case 1: inTileX = 1; inTileY = 14; break;
                case 2: inTileX = 14; inTileY = 1; break;
                case 3: inTileX = 14; inTileY = 14; break;
                default: inTileX = 1; inTileY = 1; break;
            }
        }
        return roomAtPosition(tileX * 16 + inTileX, tileY * 16 + inTileY);
    };

    const auto addMesh = [&](int texture, const std::vector<Vertex>& vertices, int tileX, int tileY, float order,
                             const FoundationTop* zoomed = nullptr, std::optional<int> sideOf = std::nullopt,
                             std::optional<int> topHalf = std::nullopt) {
        if (vertices.empty() || texture < 0) return;
        std::optional<int> lightRoom;
        if (sideOf && *sideOf < LotFoundation::StepsSide)
            lightRoom = facingRoom(tileX, tileY, *sideOf);
        else
            lightRoom = room(tileX, tileY);
        Mesh mesh;
        mesh.Texture = texture;
        mesh.ObjectID = 0;
        mesh.Depth = order;
        mesh.Vertices = vertices;
        mesh.Level = 1;
        mesh.Room = lightRoom;
        mesh.Unlit = true;
        if (zoomed) {
            mesh.NearTexture = zoomed->Near;
            mesh.FarTexture = zoomed->Far;
        }
        mesh.Layer = 0;
        mesh.Raised = true;
        if (sideOf) mesh.FoundationSide = std::vector<int>{tileX, tileY, *sideOf};
        if (topHalf) mesh.FoundationTop = std::vector<int>{tileX, tileY, *topHalf};
        meshes.push_back(std::move(mesh));
        for (const auto& vertex : vertices) meshVertices.push_back({vertex, tileX, tileY});
    };

    const auto tileUv = [&](float a, float b) { return camera.TexturePoint(0.5f + (a - b) * 0.5f, (a + b) * 0.5f); };

    const auto horizontal = [&](std::vector<Vertex>& output, int tileX, int tileY, float a0, float b0, float a1, float b1, float lift,
                                float bias) {
        const std::pair<float, float> corners[4] = {{a0, b0}, {a1, b0}, {a1, b1}, {a0, b1}};
        Vertex projected[4];
        for (int i = 0; i < 4; i++) {
            const auto uv = tileUv(corners[i].first, corners[i].second);
            projected[i] = project(point(static_cast<float>(tileX) + corners[i].first, static_cast<float>(tileY) + corners[i].second, lift),
                                   uv.X, uv.Y, bias);
        }
        for (const int i : {0, 1, 2, 2, 3, 0}) output.push_back(projected[i]);
    };

    const auto triangle = [&](std::vector<Vertex>& output, int tileX, int tileY, int half, float lift, float bias) {
        std::pair<float, float> corners[3];
        switch (half) {
            case 1: corners[0] = {0, 0}; corners[1] = {1, 0}; corners[2] = {1, 1}; break;
            case 2: corners[0] = {1, 1}; corners[1] = {0, 1}; corners[2] = {0, 0}; break;
            case 3: corners[0] = {0, 0}; corners[1] = {1, 0}; corners[2] = {0, 1}; break;
            default: corners[0] = {1, 0}; corners[1] = {1, 1}; corners[2] = {0, 1}; break;
        }
        for (const auto& [a, b] : corners) {
            const auto uv = tileUv(a, b);
            output.push_back(project(point(static_cast<float>(tileX) + a, static_cast<float>(tileY) + b, lift), uv.X, uv.Y, bias));
        }
    };

    const auto vertical = [&](VertexLists& output, std::uint16_t pattern, std::pair<int, int> facing, Vector2 start, Vector2 finish,
                              float bottom, float topLift, std::optional<float> span = std::nullopt, float before = 0.0f,
                              float after = 0.0f, float bias = FoundationSideDepthBias) {
        const auto normal = camera.CameraNormal(Base::Normalize(Vector3(static_cast<float>(facing.first), 0.0f, static_cast<float>(facing.second))));
        const auto screenStart = camera.Project(start.X, start.Y, 0);
        const auto screenFinish = camera.Project(finish.X, finish.Y, 0);
        const bool descending = (screenFinish.X - screenStart.X) * (screenFinish.Y - screenStart.Y) > 0;
        const auto art = side(pattern, descending);
        if (!art || art->Texture < 0) return;
        const bool flip = screenFinish.X < screenStart.X;
        const float length = span ? *span : Base::Distance(start, finish);
        const auto v = [&](float lift) { return 1.0f - lift / 40.0f / art->HeightMeters; };
        if (!output.ContainsKey(art->Texture)) output.Set(art->Texture, {});
        auto* list = output.Find(art->Texture);
        const auto quad = [&](Vector2 from, Vector2 to, float uFrom, float uTo) {
            const auto a = project(point(from.X, from.Y, bottom), uFrom, v(bottom), bias, normal);
            const auto b = project(point(to.X, to.Y, bottom), uTo, v(bottom), bias, normal);
            const auto c = project(point(to.X, to.Y, topLift), uTo, v(topLift), bias, normal);
            const auto d = project(point(from.X, from.Y, topLift), uFrom, v(topLift), bias, normal);
            for (const auto& vertex : {a, b, c, c, d, a}) list->push_back(vertex);
        };
        const auto along = Base::Normalize(finish - start);
        quad(start, finish, flip ? length : 0.0f, flip ? 0.0f : length);
        if (before > 0.0f) quad(start - along * before, start, flip ? before : 1.0f - before, flip ? 0.0f : 1.0f);
        if (after > 0.0f) quad(finish, finish + along * after, flip ? 1.0f : 0.0f, flip ? 1.0f - after : after);
    };

    const auto edge = [&](int x, int y, int direction) -> std::pair<Vector2, Vector2> {
        const auto fx = static_cast<float>(x), fy = static_cast<float>(y);
        switch (direction) {
            case 0: return {Vector2(fx, fy + 1), Vector2(fx, fy)};
            case 1: return {Vector2(fx, fy), Vector2(fx + 1, fy)};
            case 2: return {Vector2(fx + 1, fy), Vector2(fx + 1, fy + 1)};
            default: return {Vector2(fx + 1, fy + 1), Vector2(fx, fy + 1)};
        }
    };

    for (int x = 0; x < lotSize; x++)
        for (int y = 0; y < lotSize; y++) {
            if (!include(x, y)) continue;
            const float order = camera.DepthOrder(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);
            if (foundation.IsFoundation(x, y)) {
                const int half = foundation.RaisedHalf(x, y);
                const float height = foundation.TileHeight(x, y);
                std::vector<Vertex> surface;
                surface.reserve(6);
                if (half == 0)
                    horizontal(surface, x, y, 0, 0, 1, 1, height, FoundationTopDepthBias);
                else
                    triangle(surface, x, y, half, height, FoundationTopDepthBias);
                addMesh(top.Texture, surface, x, y, order - 0.001f, &top, std::nullopt, half);

                for (int direction = 0; direction < 4; direction++) {
                    if (!LotFoundation::HalfTouches(half, direction)) continue;
                    const auto [dx, dy] = LotFoundation::Directions[static_cast<std::size_t>(direction)];
                    if (!facesCamera(dx, dy)) continue;
                    const float bottom =
                        foundation.RaisedAtEdge(x + dx, y + dy, (direction + 2) & 3) ? foundation.TileHeight(x + dx, y + dy) : 0.0f;
                    if (bottom >= height) continue;
                    const auto [start, finish] = edge(x, y, direction);
                    VertexLists face;
                    const bool underWall = walled(x, y, direction);
                    const auto reach = [&](Vector2 end, Vector2 beyond) -> float {
                        if (!underWall) return 0.0f;
                        const auto step = Base::Normalize(beyond - end);
                        const int stepX = static_cast<int>(std::nearbyint(step.X));
                        const int stepY = static_cast<int>(std::nearbyint(step.Y));
                        const int bx = x + stepX, by = y + stepY;
                        const int turn = DirectionIndex(stepX, stepY);
                        if (turn < 0 || walled(bx, by, direction)) return 0.0f;
                        if (walled(bx, by, -1)) {
                            int nx = 0, ny = 0;
                            switch (foundation.RaisedHalf(bx, by)) {
                                case 1: case 2: nx = 1; ny = -1; break;
                                case 3: case 4: nx = 1; ny = 1; break;
                                default: break;
                            }
                            const auto across = camera.CameraPoint(static_cast<float>(nx), static_cast<float>(ny)) - camera.CameraPoint(0.0f, 0.0f);
                            return (nx != 0 || ny != 0) && std::fabs(across.X + across.Y) < 0.5f ? WallDiagonalEndReach : 0.0f;
                        }
                        if (foundation.RaisedAtEdge(bx, by, direction) && !foundation.RaisedAtEdge(bx + dx, by + dy, (direction + 2) & 3)) return 0.0f;
                        const auto turned = LotFoundation::Directions[static_cast<std::size_t>(turn)];
                        if (facesCamera(turned.first, turned.second) && walled(x, y, turn)) return 0.0f;
                        return camera.Project(beyond.X, beyond.Y).X < camera.Project(end.X, end.Y).X ? WallCornerReachLeft : WallCornerReachRight;
                    };
                    const float before = reach(start, 2.0f * start - finish);
                    const float after = reach(finish, 2.0f * finish - start);
                    vertical(face, foundation.SidePattern(x, y, direction), {dx, dy}, start, finish, bottom, height, std::nullopt, before, after,
                             underWall ? UnderWallSideDepthBias : FoundationSideDepthBias);
                    for (const auto& [texture, list] : face) addMesh(texture, list, x, y, order + 0.25f, nullptr, direction);
                }
                if (half != 0) {
                    std::pair<int, int> normal;
                    Vector2 start, finish;
                    const auto fx = static_cast<float>(x), fy = static_cast<float>(y);
                    switch (half) {
                        case 1: normal = {-1, 1}; start = Vector2(fx, fy); finish = Vector2(fx + 1, fy + 1); break;
                        case 2: normal = {1, -1}; start = Vector2(fx + 1, fy + 1); finish = Vector2(fx, fy); break;
                        case 3: normal = {1, 1}; start = Vector2(fx + 1, fy); finish = Vector2(fx, fy + 1); break;
                        default: normal = {-1, -1}; start = Vector2(fx, fy + 1); finish = Vector2(fx + 1, fy); break;
                    }
                    if (facesCamera(normal.first, normal.second)) {
                        const int diagonalSide = LotFoundation::DiagonalSide(half);
                        VertexLists face;
                        vertical(face, foundation.SidePattern(x, y, diagonalSide), normal, start, finish, 0, height, 1.0f, 0.0f, 0.0f,
                                 walled(x, y, -1) ? UnderWallSideDepthBias : FoundationSideDepthBias);
                        for (const auto& [texture, list] : face) addMesh(texture, list, x, y, order + 0.25f, nullptr, diagonalSide);
                    }
                }
                continue;
            }

            const int facing = foundation.StepsDirection(x, y);
            if (facing < 0) continue;
            const auto [fx, fy] = LotFoundation::Directions[static_cast<std::size_t>(facing)];
            const float stepsHeight = foundation.TileHeight(x, y);
            const std::uint16_t stepsPattern = foundation.Pattern(x, y);
            const int count = LotFoundation::StepCount(foundation.Units(x, y));
            std::vector<Vertex> treads;
            std::array<std::optional<VertexLists>, 4> stone;
            const auto stoneFor = [&](std::pair<int, int> normal) -> VertexLists& {
                auto& slot = stone[static_cast<std::size_t>(DirectionIndex(normal.first, normal.second))];
                if (!slot) slot = VertexLists();
                return *slot;
            };
            const std::pair<int, int> front{-fx, -fy};
            const std::pair<int, int> acrossLeft = (facing == 0 || facing == 2) ? std::pair<int, int>{0, -1} : std::pair<int, int>{-1, 0};
            const std::pair<int, int> acrossRight{-acrossLeft.first, -acrossLeft.second};
            const auto local = [&](float rise, float across) {
                const float r = fx != 0 ? (fx > 0 ? rise : 1.0f - rise) : 0.0f;
                const float s = fy != 0 ? (fy > 0 ? rise : 1.0f - rise) : 0.0f;
                return fx != 0 ? Vector2(static_cast<float>(x) + r, static_cast<float>(y) + across)
                               : Vector2(static_cast<float>(x) + across, static_cast<float>(y) + s);
            };
            for (int step = 0; step < count; step++) {
                const float r0 = static_cast<float>(step) / static_cast<float>(count);
                const float r1 = static_cast<float>(step + 1) / static_cast<float>(count);
                const float lift = stepsHeight * static_cast<float>(step + 1) / static_cast<float>(count);
                const float below = stepsHeight * static_cast<float>(step) / static_cast<float>(count);
                const auto p0 = local(r0, 0) - Vector2(static_cast<float>(x), static_cast<float>(y));
                const auto p1 = local(r1, 1) - Vector2(static_cast<float>(x), static_cast<float>(y));
                horizontal(treads, x, y, std::min(p0.X, p1.X), std::min(p0.Y, p1.Y), std::max(p0.X, p1.X), std::max(p0.Y, p1.Y), lift,
                           FoundationSideDepthBias * 0.5f);
                if (facesCamera(front.first, front.second)) {
                    const auto riserStart = local(r0, 0);
                    const auto riserFinish = local(r0, 1);
                    vertical(stoneFor(front), stepsPattern, front, riserStart, riserFinish, below, lift);
                }
                for (const auto& [across, normal] : {std::pair<float, std::pair<int, int>>{0.0f, acrossLeft}, {1.0f, acrossRight}}) {
                    if (!facesCamera(normal.first, normal.second)) continue;
                    if (foundation.StepsDirection(x + normal.first, y + normal.second) == facing &&
                        foundation.Units(x + normal.first, y + normal.second) == foundation.Units(x, y))
                        continue;
                    vertical(stoneFor(normal), stepsPattern, normal, local(r0, across), local(r1, across), 0, lift);
                }
            }
            addMesh(top.Texture, treads, x, y, order - 0.001f, &top);
            for (int face = 0; face < 4; face++)
                if (stone[static_cast<std::size_t>(face)])
                    for (const auto& [texture, list] : *stone[static_cast<std::size_t>(face)])
                        addMesh(texture, list, x, y, order + 0.25f, nullptr, LotFoundation::StepsSide + face);
        }
}

}  // namespace SimsSimulation
