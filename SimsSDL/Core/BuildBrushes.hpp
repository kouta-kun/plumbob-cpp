#pragma once

// BuildBrushes.cs: ground tiles and lot vertices, the pickers, and the floor, foundation and wall brushes. Nothing here
// draws; the geometry is what the overlays draw. The pickers keep a pointer to the scene they were made from.
#include <compare>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "Base/Json.hpp"
#include "Base/Numerics.hpp"
#include "SimsSDL/Core/CatalogAndPlacementModels.hpp"
#include "SimsSDL/Core/LotScene.hpp"

namespace SimsSDL {

struct LotVertex {
    int X = 0, Y = 0;
    friend bool operator==(const LotVertex&, const LotVertex&) = default;
};

struct GroundTile {
    int X = 0, Y = 0;

    GroundTile() = default;
    GroundTile(int x, int y) : X(x), Y(y) {}
    explicit GroundTile(LotVertex vertex) : X(vertex.X), Y(vertex.Y) {}

    int PlacementX() const { return X * 16 + 8; }
    int PlacementY() const { return Y * 16 + 8; }

    friend bool operator==(const GroundTile&, const GroundTile&) = default;
    friend auto operator<=>(const GroundTile&, const GroundTile&) = default;
};

// GameplayPanel.cs: GroundTileExtensions.ToGroundTile.
inline GroundTile ToGroundTile(LotVertex vertex) { return GroundTile(vertex.X, vertex.Y); }

struct FloorTileHit {
    GroundTile Tile;
    int Half = 0;

    std::uint16_t Style() const { return Half == 1 ? 1 : Half == 4 ? 2 : 0; }
    friend bool operator==(const FloorTileHit&, const FloorTileHit&) = default;
};

class GroundTilePicker {
public:
    static std::optional<GroundTilePicker> Create(const LotScene& scene);

    std::optional<GroundTile> Tile(Base::Vector2 point) const;
    std::optional<FloorTileHit> Hit(Base::Vector2 point) const;

private:
    GroundTilePicker(const LotScene& scene, int width, const std::vector<LotScene::TerrainVertex>& vertices,
                     std::vector<std::uint8_t> diagonals)
        : scene_(&scene), width_(width), vertices_(&vertices), diagonals_(std::move(diagonals)) {}

    std::optional<FloorTileHit> TileHit(int index, GroundTile tile, Base::Vector2 point) const;
    bool InHalf(int start, int half, Base::Vector2 p) const;
    static std::optional<Base::Vector2> Coordinates(const LotScene::TerrainVertex& a, const LotScene::TerrainVertex& b,
                                                    const LotScene::TerrainVertex& c, Base::Vector2 p);

    const LotScene* scene_;
    int width_;
    const std::vector<LotScene::TerrainVertex>* vertices_;
    std::vector<std::uint8_t> diagonals_;
};

class BuildableArea {
public:
    static std::optional<BuildableArea> Create(int width, int height, std::vector<std::uint8_t> tiles);
    // From a state's "width", "height" and the array named; nothing if one is missing or mistyped.
    static std::optional<BuildableArea> Create(const Base::Json& state, std::string_view key = "buildable");

    int Width() const { return width_; }
    int Height() const { return height_; }
    bool Contains(int x, int y) const {
        return x >= 0 && y >= 0 && x < width_ && y < height_ && tiles_[static_cast<std::size_t>(y * width_ + x)] != 0;
    }
    bool Contains(GroundTile tile) const { return Contains(tile.X, tile.Y); }
    bool Contains(LotVertex vertex) const {
        return Contains(vertex.X, vertex.Y) && Contains(vertex.X - 1, vertex.Y) && Contains(vertex.X, vertex.Y - 1) &&
               Contains(vertex.X - 1, vertex.Y - 1);
    }

    friend bool operator==(const BuildableArea&, const BuildableArea&) = default;

private:
    int width_ = 0, height_ = 0;
    std::vector<std::uint8_t> tiles_;
};

struct TexturedTerrainVertex {
    LotScene::TerrainVertex Vertex;
    Base::Vector2 UV;
};

class FloorBrushRectangle {
public:
    int X() const { return x_; }
    int Y() const { return y_; }
    int Width() const { return width_; }
    int Height() const { return height_; }
    int TileCount() const { return (width_ + 1) * (height_ + 1); }

    static std::optional<FloorBrushRectangle> Create(GroundTile start, GroundTile end);
    static std::optional<FloorBrushRectangle> Create(int startX, int startY, int endX, int endY);

    static std::vector<int> HalfCorners(int half);
    static Base::Vector2 CornerUV(int corner, int orientation);

    // Throws ContentError where the rectangle or the scene's grids do not fit.
    std::vector<LotScene::TerrainVertex> Geometry(const LotScene& scene, int half = 0, bool water = false) const;
    std::vector<TexturedTerrainVertex> TexturedGeometry(const LotScene& scene, int half = 0, bool water = false) const;

    friend bool operator==(const FloorBrushRectangle&, const FloorBrushRectangle&) = default;

private:
    FloorBrushRectangle(int x, int y, int width, int height) : x_(x), y_(y), width_(width), height_(height) {}
    int x_, y_, width_, height_;
};

class FloorBrushSelection {
public:
    const FloorBrushRectangle& Rectangle() const { return rectangle_; }
    int Half() const { return half_; }
    bool Water() const { return water_; }
    bool RoomFill() const { return roomFill_; }

    std::uint16_t Style() const { return half_ == 1 ? 1 : half_ == 4 ? 2 : 0; }

    static std::optional<FloorBrushSelection> Create(const FloorBrushRectangle& rectangle, int half, bool water = false,
                                                     bool roomFill = false);

    std::vector<LotScene::TerrainVertex> Geometry(const LotScene& scene) const;
    std::vector<TexturedTerrainVertex> TexturedGeometry(const LotScene& scene) const;

    friend bool operator==(const FloorBrushSelection&, const FloorBrushSelection&) = default;

private:
    FloorBrushSelection(const FloorBrushRectangle& rectangle, int half, bool water, bool roomFill)
        : rectangle_(rectangle), half_(half), water_(water), roomFill_(roomFill) {}
    static std::vector<TexturedTerrainVertex> RoomGeometry(const LotScene& scene, int startX, int startY,
                                                           int startHalf);

    FloorBrushRectangle rectangle_;
    int half_;
    bool water_, roomFill_;
};

namespace FoundationBrush {

enum class Face { Top, Left, Right };

struct BlockPoint {
    Base::Vector2 Point;
    FoundationBrush::Face Face;
};

std::optional<std::vector<float>> Lifts(const LotScene& scene);
std::vector<BlockPoint> Block(const LotScene& scene, const FloorBrushRectangle& rectangle, float lift);

}  // namespace FoundationBrush

class WallBrushLine {
public:
    LotVertex Start() const { return start_; }
    LotVertex End() const { return end_; }
    int Length() const { return length_; }
    int Direction() const { return direction_; }

    static std::optional<WallBrushLine> Create(LotVertex start, LotVertex end);

    static std::optional<Base::Vector2> Point(LotVertex vertex, const LotScene& scene);
    // The highest and the lowest of the copies of a vertex that the tiles around it hold.
    static std::optional<std::pair<Base::Vector2, Base::Vector2>> Copies(LotVertex vertex, const LotScene& scene);
    static std::optional<std::pair<Base::Vector2, Base::Vector2>> Edge(LotVertex a, LotVertex b, const LotScene& scene);

    // Throws ContentError where the line leaves the terrain grid.
    std::vector<LotScene::TerrainVertex> Geometry(const LotScene& scene) const;

    friend bool operator==(const WallBrushLine&, const WallBrushLine&) = default;

private:
    WallBrushLine(LotVertex start, LotVertex end, int length, int direction)
        : start_(start), end_(end), length_(length), direction_(direction) {}
    LotVertex start_, end_;
    int length_, direction_;
};

class LotVertexPicker {
public:
    static std::optional<LotVertexPicker> Create(const LotScene& scene);
    std::optional<LotVertex> Vertex(Base::Vector2 point) const;

private:
    LotVertexPicker(const LotScene& scene, GroundTilePicker tiles) : scene_(&scene), tiles_(std::move(tiles)) {}
    const LotScene* scene_;
    GroundTilePicker tiles_;
};

class WallBrushRectangle {
public:
    int X() const { return x_; }
    int Y() const { return y_; }
    int Width() const { return width_; }
    int Height() const { return height_; }
    int SegmentCount() const { return 2 * (width_ + height_); }

    static std::optional<WallBrushRectangle> Create(LotVertex start, LotVertex end);

    std::vector<WallBrushLine> Lines() const;
    std::vector<LotScene::TerrainVertex> Geometry(const LotScene& scene) const;

    friend bool operator==(const WallBrushRectangle&, const WallBrushRectangle&) = default;

private:
    WallBrushRectangle(int x, int y, int width, int height) : x_(x), y_(y), width_(width), height_(height) {}
    int x_, y_, width_, height_;
};

class WallBrushSelection {
public:
    const std::optional<WallBrushLine>& Line() const { return line_; }
    const std::optional<WallBrushRectangle>& Rectangle() const { return rectangle_; }
    bool Deleting() const { return deleting_; }
    bool IsRectangle() const { return rectangle_.has_value(); }

    static std::optional<WallBrushSelection> Create(LotVertex start, LotVertex end, bool rectangle, bool deleting);

    std::string Command() const;
    // Throws Base::InvalidOperationException for a selection with neither.
    std::tuple<int, int, int, int> Arguments() const;
    std::vector<LotScene::TerrainVertex> Geometry(const LotScene& scene) const;

    friend bool operator==(const WallBrushSelection&, const WallBrushSelection&) = default;

private:
    WallBrushSelection(std::optional<WallBrushLine> line, std::optional<WallBrushRectangle> rectangle, bool deleting)
        : line_(line), rectangle_(rectangle), deleting_(deleting) {}
    std::optional<WallBrushLine> line_;
    std::optional<WallBrushRectangle> rectangle_;
    bool deleting_;
};

struct BuildRoomFill {
    std::string Command;
    int X = 0, Y = 0, Level = 0;
    std::uint16_t Pattern = 0;
    // 0 = full tile center; 1-4 = diagonal half-tile quadrant (or wall side for PATTERN_FILL).
    int Half = 0;

    static std::optional<BuildRoomFill> Create(BuildCatalogPage::CatalogKind kind, std::uint16_t pattern,
                                               std::optional<GroundTile> tile,
                                               const std::optional<LotScene::WallSide>& wall, int half = 0,
                                               bool removing = false, int selectedLevel = 1);
};

}  // namespace SimsSDL
