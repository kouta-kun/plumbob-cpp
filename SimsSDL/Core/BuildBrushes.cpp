#include "Base/FloatClass.hpp"
#include "SimsSDL/Core/BuildBrushes.hpp"

#include <algorithm>
#include <cmath>
#include <deque>
#include <set>
#include <string>

#include "Base/Exceptions.hpp"

namespace SimsSDL {

namespace {

using Vector2 = Base::Vector2;
using TerrainVertex = LotScene::TerrainVertex;

bool Outside(int value, int last) { return value < 0 || value > last; }

}  // namespace

std::optional<GroundTilePicker> GroundTilePicker::Create(const LotScene& scene) {
    if (!scene.LotWidth || !scene.LotHeight) return std::nullopt;
    const int width = *scene.LotWidth, height = *scene.LotHeight;
    if (width < 1 || width > 128 || height < 1 || height > 128) return std::nullopt;

    const auto* vertices = scene.ConstructionVertices();
    if (!vertices || vertices->size() != static_cast<std::size_t>(width * height * 6)) return std::nullopt;

    std::vector<std::uint8_t> diagonals =
        scene.FloorDiagonals ? *scene.FloorDiagonals : std::vector<std::uint8_t>(static_cast<std::size_t>(width * height));
    if (diagonals.size() != static_cast<std::size_t>(width * height)) return std::nullopt;

    for (const auto d : diagonals)
        if (d != 0 && d != 16 && d != 32) return std::nullopt;

    return GroundTilePicker(scene, width, *vertices, std::move(diagonals));
}

std::optional<GroundTile> GroundTilePicker::Tile(Vector2 point) const {
    const auto hit = Hit(point);
    return hit ? std::optional<GroundTile>(hit->Tile) : std::nullopt;
}

std::optional<FloorTileHit> GroundTilePicker::Hit(Vector2 point) const {
    if (!Base::IsFinite(point.X) || !Base::IsFinite(point.Y)) return std::nullopt;

    const LotCamera camera = scene_->Camera();
    const int tiles = static_cast<int>(vertices_->size()) / 6;
    const Vector2 lotSize{static_cast<float>(width_), static_cast<float>(tiles / width_)};
    std::optional<FloorTileHit> best;
    float bestDepth = -std::numeric_limits<float>::infinity();
    for (int index = tiles - 1; index >= 0; index--) {
        const GroundTile tile(index % width_, index / width_);
        const Vector2 centre = CameraPoint(camera, Vector2{static_cast<float>(tile.X) + 0.5f, static_cast<float>(tile.Y) + 0.5f}, lotSize);
        const float depth = centre.X + centre.Y;
        if (depth <= bestDepth) continue;
        const auto hit = TileHit(index, tile, point);
        if (!hit) continue;
        best = hit;
        bestDepth = depth;
    }
    return best;
}

std::optional<FloorTileHit> GroundTilePicker::TileHit(int index, GroundTile tile, Vector2 point) const {
    const auto& v = *vertices_;
    const int start = index * 6;
    const auto split = diagonals_[static_cast<std::size_t>(index)];
    if (split != 0) {
        const int first = split == 32 ? 1 : 3;
        const float firstLift = scene_->FloorLift(tile.X, tile.Y, first);
        const float secondLift = scene_->FloorLift(tile.X, tile.Y, first + 1);
        if (firstLift != secondLift) {
            const int raised = firstLift > secondLift ? first : first + 1;
            const int lowered = raised == first ? first + 1 : first;
            if (InHalf(start, raised, point + Vector2{0.0f, std::max(firstLift, secondLift)}))
                return FloorTileHit{tile, raised};
            return InHalf(start, lowered, point + Vector2{0.0f, std::min(firstLift, secondLift)})
                       ? std::optional<FloorTileHit>(FloorTileHit{tile, lowered})
                       : std::nullopt;
        }
    }

    const auto at = [&](int i) -> const TerrainVertex& { return v[static_cast<std::size_t>(start + i)]; };
    Vector2 local;
    if (const auto w1 = Coordinates(at(0), at(1), at(2), point)) {
        local = Vector2{w1->X + w1->Y, w1->Y};
    } else if (const auto w2 = Coordinates(at(3), at(4), at(5), point)) {
        local = Vector2{1.0f - w2->X - w2->Y, 1.0f - w2->Y};
    } else {
        return std::nullopt;
    }

    const auto diag = diagonals_[static_cast<std::size_t>(index)];
    const int half = diag == 32 ? (local.X >= local.Y ? 1 : 2) : diag == 16 ? (local.X + local.Y <= 1.0f ? 3 : 4) : 0;
    return FloorTileHit{tile, half};
}

bool GroundTilePicker::InHalf(int start, int half, Vector2 p) const {
    const auto corners = FloorBrushRectangle::HalfCorners(half);
    const auto& v = *vertices_;
    const auto at = [&](int i) -> const TerrainVertex& { return v[static_cast<std::size_t>(start + corners[static_cast<std::size_t>(i)])]; };
    return Coordinates(at(0), at(1), at(2), p).has_value();
}

std::optional<Vector2> GroundTilePicker::Coordinates(const TerrainVertex& a, const TerrainVertex& b,
                                                     const TerrainVertex& c, Vector2 p) {
    const Vector2 ab{b.X - a.X, b.Y - a.Y};
    const Vector2 ac{c.X - a.X, c.Y - a.Y};
    const Vector2 ap = p - Vector2{a.X, a.Y};
    const float determinant = ab.X * ac.Y - ab.Y * ac.X;
    if (!Base::IsFinite(determinant) || std::fabs(determinant) <= 0.000001f) return std::nullopt;

    const float u = (ap.X * ac.Y - ap.Y * ac.X) / determinant;
    const float v = (ab.X * ap.Y - ab.Y * ap.X) / determinant;
    if (u >= -0.00001f && v >= -0.00001f && u + v <= 1.00001f) return Vector2{u, v};
    return std::nullopt;
}

std::optional<BuildableArea> BuildableArea::Create(int width, int height, std::vector<std::uint8_t> tiles) {
    if (width <= 0 || height <= 0 ||
        static_cast<long long>(tiles.size()) != static_cast<long long>(width) * height)
        return std::nullopt;
    BuildableArea area;
    area.width_ = width;
    area.height_ = height;
    area.tiles_ = std::move(tiles);
    return area;
}

std::optional<BuildableArea> BuildableArea::Create(const Base::Json& state, std::string_view key) {
    const auto whole = [&](std::string_view name) -> std::optional<int> {
        const auto* value = state.Find(name);
        return value && value->kind() == Base::Json::Kind::Number ? value->TryInt32() : std::nullopt;
    };
    const auto width = whole("width"), height = whole("height");
    const auto* array = state.Find(key);
    if (!width || !height || !array || !array->IsArray()) return std::nullopt;
    std::vector<std::uint8_t> tiles;
    for (const auto& item : array->Items()) {
        if (item.kind() == Base::Json::Kind::True) tiles.push_back(1);
        else if (item.kind() == Base::Json::Kind::False) tiles.push_back(0);
        else return std::nullopt;
    }
    return Create(*width, *height, std::move(tiles));
}

std::optional<FloorBrushRectangle> FloorBrushRectangle::Create(GroundTile start, GroundTile end) {
    return Create(start.X, start.Y, end.X, end.Y);
}

std::optional<FloorBrushRectangle> FloorBrushRectangle::Create(int startX, int startY, int endX, int endY) {
    if (Outside(startX, 127) || Outside(startY, 127) || Outside(endX, 127) || Outside(endY, 127)) return std::nullopt;
    return FloorBrushRectangle(std::min(startX, endX), std::min(startY, endY), std::abs(endX - startX),
                               std::abs(endY - startY));
}

std::vector<int> FloorBrushRectangle::HalfCorners(int half) {
    switch (half) {
        case 1: return {0, 1, 2};
        case 2: return {3, 4, 5};
        case 3: return {0, 1, 4};
        case 4: return {1, 2, 4};
        default: return {0, 1, 2, 3, 4, 5};
    }
}

Vector2 FloorBrushRectangle::CornerUV(int corner, int orientation) {
    Vector2 baseUv;
    switch (corner) {
        case 0:
        case 5: baseUv = Vector2{0.5f, 0.0f}; break;
        case 1: baseUv = Vector2{1.0f, 0.5f}; break;
        case 2:
        case 3: baseUv = Vector2{0.5f, 1.0f}; break;
        default: baseUv = Vector2{0.0f, 0.5f}; break;
    }

    switch (((orientation % 4) + 4) % 4) {
        case 0: return baseUv;
        case 1: return Vector2{baseUv.Y, 1.0f - baseUv.X};
        case 2: return Vector2{1.0f - baseUv.X, 1.0f - baseUv.Y};
        default: return Vector2{1.0f - baseUv.Y, baseUv.X};
    }
}

std::vector<TerrainVertex> FloorBrushRectangle::Geometry(const LotScene& scene, int half, bool water) const {
    const auto textured = TexturedGeometry(scene, half, water);
    std::vector<TerrainVertex> result;
    result.reserve(textured.size());
    for (const auto& item : textured) result.push_back(item.Vertex);
    return result;
}

std::vector<TexturedTerrainVertex> FloorBrushRectangle::TexturedGeometry(const LotScene& scene, int half,
                                                                         bool water) const {
    const auto* vertices = scene.ConstructionVertices();
    if (!scene.LotWidth || !scene.LotHeight || *scene.LotWidth < 1 || *scene.LotWidth > 128 || *scene.LotHeight < 1 ||
        *scene.LotHeight > 128 || X() + Width() >= *scene.LotWidth || Y() + Height() >= *scene.LotHeight || !vertices ||
        vertices->size() != static_cast<std::size_t>(*scene.LotWidth * *scene.LotHeight * 6))
        throw ContentError("Floor brush exceeds the terrain grid");
    const int columns = *scene.LotWidth, rows = *scene.LotHeight;

    const auto* diagonals = scene.FloorDiagonals ? &*scene.FloorDiagonals : nullptr;
    if (diagonals) {
        if (diagonals->size() != static_cast<std::size_t>(columns * rows)) throw ContentError("Invalid diagonal floor grid");
        for (const auto d : *diagonals)
            if (d != 0 && d != 16 && d != 32) throw ContentError("Invalid diagonal floor grid");
    }

    if (half < 0 || half > 4) throw ContentError("Invalid floor brush half");

    const int orientation = scene.CameraOrientation.value_or(0);
    std::vector<TexturedTerrainVertex> result;
    result.reserve(static_cast<std::size_t>(TileCount()) * 6);
    for (int row = Y(); row <= Y() + Height(); row++) {
        for (int column = X(); column <= X() + Width(); column++) {
            const int start = (row * columns + column) * 6;
            const std::uint8_t diagonal = diagonals ? (*diagonals)[static_cast<std::size_t>(row * columns + column)] : 0;
            if (diagonal != 0 && (water ? TileCount() == 1 : TileCount() > 1)) continue;

            std::vector<int> corners;
            float lift = 0.0f;
            if (TileCount() == 1 && diagonal != 0 && !water) {
                if (!((diagonal == 32 && (half == 1 || half == 2)) || (diagonal == 16 && (half == 3 || half == 4))))
                    throw ContentError("Floor brush half does not match diagonal");
                corners = HalfCorners(half);
                lift = scene.FloorLift(column, row, half);
            } else {
                corners = HalfCorners(0);
            }

            for (const int corner : corners) {
                auto vertex = (*vertices)[static_cast<std::size_t>(start + corner)];
                vertex.Y = vertex.Y - lift;
                result.push_back({vertex, CornerUV(corner, orientation)});
            }
        }
    }
    return result;
}

std::optional<FloorBrushSelection> FloorBrushSelection::Create(const FloorBrushRectangle& rectangle, int half,
                                                               bool water, bool roomFill) {
    if (half < 0 || half > 4) return std::nullopt;
    const bool resolvedRoomFill = roomFill && rectangle.TileCount() == 1 && !water;
    const int resolvedHalf = rectangle.TileCount() == 1 && !water ? half : 0;
    return FloorBrushSelection(rectangle, resolvedHalf, water, resolvedRoomFill);
}

std::vector<TerrainVertex> FloorBrushSelection::Geometry(const LotScene& scene) const {
    const auto textured = TexturedGeometry(scene);
    std::vector<TerrainVertex> result;
    result.reserve(textured.size());
    for (const auto& item : textured) result.push_back(item.Vertex);
    return result;
}

std::vector<TexturedTerrainVertex> FloorBrushSelection::TexturedGeometry(const LotScene& scene) const {
    if (RoomFill()) return RoomGeometry(scene, Rectangle().X(), Rectangle().Y(), Half());
    return Rectangle().TexturedGeometry(scene, Half(), Water());
}

std::vector<TexturedTerrainVertex> FloorBrushSelection::RoomGeometry(const LotScene& scene, int startX, int startY,
                                                                     int startHalf) {
    const auto* vertices = scene.ConstructionVertices();
    if (!scene.LotWidth || !scene.LotHeight || *scene.LotWidth < 1 || *scene.LotWidth > 128 || *scene.LotHeight < 1 ||
        *scene.LotHeight > 128 || startX < 1 || startY < 1 || startX >= *scene.LotWidth - 1 ||
        startY >= *scene.LotHeight - 1 || !vertices ||
        vertices->size() != static_cast<std::size_t>(*scene.LotWidth * *scene.LotHeight * 6))
        return {};
    const int columns = *scene.LotWidth, rows = *scene.LotHeight;

    const int level = scene.SelectedLevel();
    const auto* floorDiagonals = scene.FloorDiagonals ? &*scene.FloorDiagonals : nullptr;

    const auto Diagonal = [&](int x, int y) -> std::uint8_t {
        if (!floorDiagonals) return 0;
        const int idx = y * columns + x;
        return idx >= 0 && static_cast<std::size_t>(idx) < floorDiagonals->size()
                   ? (*floorDiagonals)[static_cast<std::size_t>(idx)]
                   : 0;
    };

    const auto startDiag = Diagonal(startX, startY);
    const int resolvedStartHalf = startDiag == 32 ? (startHalf == 1 || startHalf == 2 ? startHalf : 2)
                                  : startDiag == 16 ? (startHalf == 3 || startHalf == 4 ? startHalf : 3)
                                                    : 0;

    std::set<std::pair<int, int>> water;
    if (scene.Meshes) {
        for (const auto& mesh : *scene.Meshes) {
            if (mesh.Floor && mesh.Floor->Level.value_or(mesh.Level.value_or(1)) == level &&
                (mesh.Floor->Water || mesh.Floor->Pattern == 65534 || mesh.Floor->Pattern == 65535))
                water.insert({mesh.Floor->X, mesh.Floor->Y});
        }
    }

    const auto room = scene.FloorRoom(startX, startY, resolvedStartHalf);
    if (water.contains({startX, startY}) || !room) return {};

    const int orientation = scene.CameraOrientation.value_or(0);
    std::vector<TexturedTerrainVertex> result;
    for (int y = 1; y < rows - 1; y++) {
        for (int x = 1; x < columns - 1; x++) {
            if (water.contains({x, y})) continue;

            std::vector<int> halves;
            switch (Diagonal(x, y)) {
                case 32: halves = {1, 2}; break;
                case 16: halves = {3, 4}; break;
                default: halves = {0}; break;
            }
            const int start = (y * columns + x) * 6;
            for (const int half : halves) {
                if (scene.FloorRoom(x, y, half) != room || !scene.TakesFloor(x, y, half)) continue;

                const float lift = scene.FloorLift(x, y, half);
                for (const int corner : FloorBrushRectangle::HalfCorners(half)) {
                    auto vertex = (*vertices)[static_cast<std::size_t>(start + corner)];
                    vertex.Y = vertex.Y - lift;
                    result.push_back({vertex, FloorBrushRectangle::CornerUV(corner, orientation)});
                }
            }
        }
    }
    return result;
}

namespace FoundationBrush {

std::optional<std::vector<float>> Lifts(const LotScene& scene) {
    const auto* vertices = scene.ConstructionVertices();
    if (!scene.LotWidth || !scene.LotHeight || *scene.LotWidth < 1 || *scene.LotHeight < 1 || !vertices ||
        vertices->size() != static_cast<std::size_t>(*scene.LotWidth * *scene.LotHeight * 6))
        return std::nullopt;
    const int width = *scene.LotWidth, height = *scene.LotHeight;

    std::vector<float> lifts(static_cast<std::size_t>(width * height));
    std::vector<std::uint8_t> seen(static_cast<std::size_t>(width * height));
    std::deque<std::pair<int, int>> queue;
    queue.push_back({0, 0});
    seen[0] = 1;
    static constexpr int Beside[4][4] = {{1, 0, 1, 0}, {-1, 0, 0, 1}, {0, 1, 4, 0}, {0, -1, 0, 4}};
    while (!queue.empty()) {
        const auto tile = queue.front();
        queue.pop_front();
        const int index = tile.second * width + tile.first;
        for (const auto& step : Beside) {
            const int dx = step[0], dy = step[1], own = step[2], theirs = step[3];
            const int x = tile.first + dx;
            const int y = tile.second + dy;
            if (x < 0 || y < 0 || x >= width || y >= height || seen[static_cast<std::size_t>(y * width + x)]) continue;

            const int next = y * width + x;
            seen[static_cast<std::size_t>(next)] = 1;
            lifts[static_cast<std::size_t>(next)] = lifts[static_cast<std::size_t>(index)] +
                                                    (*vertices)[static_cast<std::size_t>(index * 6 + own)].Y -
                                                    (*vertices)[static_cast<std::size_t>(next * 6 + theirs)].Y;
            queue.push_back({x, y});
        }
    }
    return lifts;
}

std::vector<BlockPoint> Block(const LotScene& scene, const FloorBrushRectangle& rectangle, float lift) {
    std::vector<BlockPoint> result;
    const auto lifts = Lifts(scene);
    const auto* vertices = scene.ConstructionVertices();
    if (!lifts || !scene.LotWidth || !scene.LotHeight || !vertices) return result;
    const int width = *scene.LotWidth, height = *scene.LotHeight;

    const int right = std::min(width - 1, rectangle.X() + rectangle.Width());
    const int bottom = std::min(height - 1, rectangle.Y() + rectangle.Height());
    const Vector2 raise{0.0f, lift};
    static constexpr int Edges[4][4] = {{0, 1, 0, -1}, {1, 2, 1, 0}, {2, 4, 0, 1}, {4, 0, -1, 0}};
    for (int y = rectangle.Y(); y <= bottom; y++) {
        for (int x = rectangle.X(); x <= right; x++) {
            const int start = (y * width + x) * 6;
            const Vector2 ground{0.0f, (*lifts)[static_cast<std::size_t>(y * width + x)]};
            const auto Corner = [&](int corner) {
                const auto& v = (*vertices)[static_cast<std::size_t>(start + corner)];
                return Vector2{v.X, v.Y} + ground;
            };
            const Vector2 centre = (Corner(0) + Corner(2)) * 0.5f;
            for (const auto& edge : Edges) {
                const int from = edge[0], to = edge[1], dx = edge[2], dy = edge[3];
                const int nx = x + dx;
                const int ny = y + dy;
                if (nx >= rectangle.X() && nx <= right && ny >= rectangle.Y() && ny <= bottom) continue;

                const Vector2 a = Corner(from);
                const Vector2 b = Corner(to);
                const Vector2 middle = (a + b) * 0.5f;
                if (middle.Y <= centre.Y) continue;

                const Face face = middle.X < centre.X ? Face::Left : Face::Right;
                result.push_back({a, face});
                result.push_back({b, face});
                result.push_back({b - raise, face});
                result.push_back({b - raise, face});
                result.push_back({a - raise, face});
                result.push_back({a, face});
            }
        }
    }

    for (int y = rectangle.Y(); y <= bottom; y++) {
        for (int x = rectangle.X(); x <= right; x++) {
            const int start = (y * width + x) * 6;
            const Vector2 offset{0.0f, (*lifts)[static_cast<std::size_t>(y * width + x)] - lift};
            for (int corner = 0; corner < 6; corner++) {
                const auto& v = (*vertices)[static_cast<std::size_t>(start + corner)];
                result.push_back({Vector2{v.X, v.Y} + offset, Face::Top});
            }
        }
    }
    return result;
}

}  // namespace FoundationBrush

namespace {

constexpr int Steps[8][2] = {{1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}};

}  // namespace

std::optional<WallBrushLine> WallBrushLine::Create(LotVertex start, LotVertex end) {
    if (Outside(start.X, 128) || Outside(start.Y, 128) || Outside(end.X, 128) || Outside(end.Y, 128))
        return std::nullopt;

    const int dx = end.X - start.X;
    const int dy = end.Y - start.Y;
    if (dx == 0 && dy == 0) return std::nullopt;

    // MidpointRounding.AwayFromZero is std::round.
    const int direction =
        (static_cast<int>(std::round(std::atan2(static_cast<double>(dy), static_cast<double>(dx)) / (M_PI / 4.0))) + 8) % 8;
    const int length = std::max(std::abs(dx), std::abs(dy));
    const int stepX = Steps[direction][0], stepY = Steps[direction][1];
    const LotVertex snappedEnd{start.X + stepX * length, start.Y + stepY * length};
    if (Outside(snappedEnd.X, 128) || Outside(snappedEnd.Y, 128)) return std::nullopt;

    return WallBrushLine(start, snappedEnd, length, direction);
}

std::optional<Vector2> WallBrushLine::Point(LotVertex vertex, const LotScene& scene) {
    const auto copies = Copies(vertex, scene);
    return copies ? std::optional<Vector2>(copies->first) : std::nullopt;
}

std::optional<std::pair<Vector2, Vector2>> WallBrushLine::Copies(LotVertex vertex, const LotScene& scene) {
    const auto* vertices = scene.ConstructionVertices();
    if (!scene.LotWidth || !scene.LotHeight || *scene.LotWidth < 1 || *scene.LotWidth > 128 || *scene.LotHeight < 1 ||
        *scene.LotHeight > 128 || vertex.X < 0 || vertex.X > *scene.LotWidth || vertex.Y < 0 ||
        vertex.Y > *scene.LotHeight || !vertices ||
        vertices->size() != static_cast<std::size_t>(*scene.LotWidth * *scene.LotHeight * 6))
        return std::nullopt;
    const int width = *scene.LotWidth, height = *scene.LotHeight;

    static constexpr int Sharing[4][3] = {{0, 0, 0}, {-1, 0, 1}, {-1, -1, 2}, {0, -1, 4}};
    std::optional<std::pair<Vector2, Vector2>> found;
    for (const auto& share : Sharing) {
        const int x = vertex.X + share[0];
        const int y = vertex.Y + share[1];
        if (x < 0 || y < 0 || x >= width || y >= height) continue;

        const auto& value = (*vertices)[static_cast<std::size_t>((y * width + x) * 6 + share[2])];
        const Vector2 shown{value.X, value.Y};
        if (found) {
            const auto known = *found;
            found = std::pair{shown.Y < known.first.Y ? shown : known.first,
                              shown.Y > known.second.Y ? shown : known.second};
        } else {
            found = std::pair{shown, shown};
        }
    }
    return found;
}

std::optional<std::pair<Vector2, Vector2>> WallBrushLine::Edge(LotVertex a, LotVertex b, const LotScene& scene) {
    const auto* vertices = scene.ConstructionVertices();
    if (!scene.LotWidth || !scene.LotHeight || !vertices ||
        vertices->size() != static_cast<std::size_t>(*scene.LotWidth * *scene.LotHeight * 6))
        return std::nullopt;
    const int width = *scene.LotWidth, height = *scene.LotHeight;

    const int tileX = std::min(a.X, b.X);
    const int tileY = std::min(a.Y, b.Y);
    const std::pair<int, int> beside[2] = {
        {tileX, tileY},
        a.Y == b.Y ? std::pair{tileX, tileY - 1} : a.X == b.X ? std::pair{tileX - 1, tileY} : std::pair{tileX, tileY}};

    const auto Corner = [](LotVertex vertex, int x, int y) -> std::optional<int> {
        const int dx = vertex.X - x, dy = vertex.Y - y;
        if (dx == 0 && dy == 0) return 0;
        if (dx == 1 && dy == 0) return 1;
        if (dx == 1 && dy == 1) return 2;
        if (dx == 0 && dy == 1) return 4;
        return std::nullopt;
    };

    std::optional<std::pair<Vector2, Vector2>> highest;
    for (const auto& [x, y] : beside) {
        if (x < 0 || y < 0 || x >= width || y >= height) continue;
        const auto first = Corner(a, x, y);
        if (!first) continue;
        const auto last = Corner(b, x, y);
        if (!last) continue;

        const int start = (y * width + x) * 6;
        const auto& vf = (*vertices)[static_cast<std::size_t>(start + *first)];
        const auto& vl = (*vertices)[static_cast<std::size_t>(start + *last)];
        const Vector2 shownFirst{vf.X, vf.Y};
        const Vector2 shownLast{vl.X, vl.Y};
        if (!highest || shownFirst.Y < highest->first.Y) highest = std::pair{shownFirst, shownLast};
    }
    return highest;
}

std::vector<TerrainVertex> WallBrushLine::Geometry(const LotScene& scene) const {
    const int stepX = Steps[Direction()][0], stepY = Steps[Direction()][1];
    std::vector<TerrainVertex> result;
    result.reserve(static_cast<std::size_t>(Length()) * 6);
    const Vector2 lift{0.0f, 112.0f};

    for (int offset = 0; offset < Length(); offset++) {
        const LotVertex a{Start().X + stepX * offset, Start().Y + stepY * offset};
        const LotVertex b{a.X + stepX, a.Y + stepY};
        const auto edge = Edge(a, b, scene);
        if (!edge) throw ContentError("Wall brush exceeds terrain grid");
        const Vector2 first = edge->first, last = edge->second;

        const Vector2 liftedLast = last - lift;
        const Vector2 liftedFirst = first - lift;
        const auto vertex = [](Vector2 p) { TerrainVertex v; v.X = p.X; v.Y = p.Y; return v; };
        result.push_back(vertex(first));
        result.push_back(vertex(last));
        result.push_back(vertex(liftedLast));
        result.push_back(vertex(liftedLast));
        result.push_back(vertex(liftedFirst));
        result.push_back(vertex(first));
    }
    return result;
}

std::optional<LotVertexPicker> LotVertexPicker::Create(const LotScene& scene) {
    auto tiles = GroundTilePicker::Create(scene);
    if (!tiles) return std::nullopt;
    return LotVertexPicker(scene, std::move(*tiles));
}

std::optional<LotVertex> LotVertexPicker::Vertex(Vector2 point) const {
    const auto tile = tiles_.Tile(point);
    const auto* vertices = scene_->ConstructionVertices();
    if (!tile || !scene_->LotWidth || !vertices) return std::nullopt;
    const int width = *scene_->LotWidth;

    const int start = (tile->Y * width + tile->X) * 6;
    const std::pair<LotVertex, int> candidates[4] = {
        {LotVertex{tile->X, tile->Y}, 0},
        {LotVertex{tile->X + 1, tile->Y}, 1},
        {LotVertex{tile->X + 1, tile->Y + 1}, 2},
        {LotVertex{tile->X, tile->Y + 1}, 4},
    };

    std::optional<LotVertex> best;
    float bestDistSq = std::numeric_limits<float>::infinity();
    for (const auto& [candidate, corner] : candidates) {
        const auto& shown = (*vertices)[static_cast<std::size_t>(start + corner)];
        const float distSq = Base::DistanceSquared(Vector2{shown.X, shown.Y}, point);
        if (!best || distSq < bestDistSq) {
            best = candidate;
            bestDistSq = distSq;
        }
    }

    constexpr float SlabCornerReach = 5.0f;
    float raisedDistSq = SlabCornerReach * SlabCornerReach;
    for (int y = tile->Y - 3; y <= tile->Y + 4; y++) {
        for (int x = tile->X - 3; x <= tile->X + 4; x++) {
            const LotVertex candidate{x, y};
            const auto copies = WallBrushLine::Copies(candidate, *scene_);
            if (!copies || copies->second.Y - copies->first.Y < 1.0f) continue;

            const float distSq = Base::DistanceSquared(copies->first, point);
            if (distSq < raisedDistSq) {
                best = candidate;
                raisedDistSq = distSq;
            }
        }
    }
    return best;
}

std::optional<WallBrushRectangle> WallBrushRectangle::Create(LotVertex start, LotVertex end) {
    if (Outside(start.X, 128) || Outside(start.Y, 128) || Outside(end.X, 128) || Outside(end.Y, 128) ||
        start.X == end.X || start.Y == end.Y)
        return std::nullopt;
    return WallBrushRectangle(std::min(start.X, end.X), std::min(start.Y, end.Y), std::abs(end.X - start.X),
                              std::abs(end.Y - start.Y));
}

std::vector<WallBrushLine> WallBrushRectangle::Lines() const {
    const std::pair<LotVertex, LotVertex> pairs[4] = {
        {LotVertex{X(), Y()}, LotVertex{X() + Width(), Y()}},
        {LotVertex{X(), Y()}, LotVertex{X(), Y() + Height()}},
        {LotVertex{X(), Y() + Height()}, LotVertex{X() + Width(), Y() + Height()}},
        {LotVertex{X() + Width(), Y()}, LotVertex{X() + Width(), Y() + Height()}},
    };

    std::vector<WallBrushLine> lines;
    lines.reserve(4);
    for (const auto& [a, b] : pairs)
        if (auto line = WallBrushLine::Create(a, b)) lines.push_back(*line);
    return lines;
}

std::vector<TerrainVertex> WallBrushRectangle::Geometry(const LotScene& scene) const {
    std::vector<TerrainVertex> result;
    for (const auto& line : Lines()) {
        const auto part = line.Geometry(scene);
        result.insert(result.end(), part.begin(), part.end());
    }
    return result;
}

std::optional<WallBrushSelection> WallBrushSelection::Create(LotVertex start, LotVertex end, bool rectangle,
                                                             bool deleting) {
    if (rectangle && !deleting) {
        const auto area = WallBrushRectangle::Create(start, end);
        if (!area) return std::nullopt;
        return WallBrushSelection(std::nullopt, area, false);
    }

    const auto line = WallBrushLine::Create(start, end);
    if (!line) return std::nullopt;
    return WallBrushSelection(line, std::nullopt, deleting);
}

std::string WallBrushSelection::Command() const {
    return Rectangle() ? "WALL_RECT" : (Deleting() ? "WALL_ERASE" : "WALL_LINE");
}

std::tuple<int, int, int, int> WallBrushSelection::Arguments() const {
    if (line_) return {line_->Start().X, line_->Start().Y, line_->End().X, line_->End().Y};
    if (rectangle_) return {rectangle_->X(), rectangle_->Y(), rectangle_->Width(), rectangle_->Height()};
    throw Base::InvalidOperationException("The selection is empty");
}

std::vector<TerrainVertex> WallBrushSelection::Geometry(const LotScene& scene) const {
    if (line_) return line_->Geometry(scene);
    if (rectangle_) return rectangle_->Geometry(scene);
    throw Base::InvalidOperationException("The selection is empty");
}

std::optional<BuildRoomFill> BuildRoomFill::Create(BuildCatalogPage::CatalogKind kind, std::uint16_t pattern,
                                                   std::optional<GroundTile> tile,
                                                   const std::optional<LotScene::WallSide>& wall, int half,
                                                   bool removing, int selectedLevel) {
    if ((kind != BuildCatalogPage::CatalogKind::Floor && kind != BuildCatalogPage::CatalogKind::Wall) ||
        (!removing && pattern == 0) || pattern >= 65534)
        return std::nullopt;

    int x, y, level;
    if (kind == BuildCatalogPage::CatalogKind::Wall && wall) {
        x = wall->X;
        y = wall->Y;
        level = wall->Level;
    } else if (tile) {
        x = tile->X;
        y = tile->Y;
        level = selectedLevel;
    } else {
        return std::nullopt;
    }

    if (Outside(x, 127) || Outside(y, 127) || level < 1 || level > 5) return std::nullopt;

    BuildRoomFill fill;
    fill.Pattern = removing ? std::uint16_t{0} : pattern;
    fill.Half = kind == BuildCatalogPage::CatalogKind::Floor ? half : (wall ? wall->Side.value_or(0) : 0);
    fill.Command = kind == BuildCatalogPage::CatalogKind::Floor ? (removing ? "FLOOR_FILL_ERASE" : "FLOOR_FILL")
                                                                : (removing ? "PATTERN_FILL_ERASE" : "PATTERN_FILL");
    fill.X = x;
    fill.Y = y;
    fill.Level = level;
    return fill;
}

}  // namespace SimsSDL
