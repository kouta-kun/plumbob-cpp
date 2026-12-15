#include "SimsEngine/World/LotRoofCoverage.hpp"

#include <algorithm>
#include <cmath>
#include <span>

#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/World/LotFloors.hpp"
#include "SimsEngine/World/LotRoofGrid.hpp"
#include "SimsEngine/World/LotWalls.hpp"
#include "SimsEngine/World/RoofCellMesh.hpp"
#include "SimsEngine/World/RoofFootprint.hpp"
#include "SimsEngine/World/RoomMap.hpp"

namespace SimsEngine::World {

using Simulation::LotGeometry;

namespace {

std::optional<float> Sample(std::span<const RoofMeshVertex> triangles, float x, float y) {
    std::optional<float> best;
    for (std::size_t i = 0; i + 2 < triangles.size(); i += 3) {
        const auto& a = triangles[i];
        const auto& b = triangles[i + 1];
        const auto& c = triangles[i + 2];
        const float denom = (b.Y - c.Y) * (a.X - c.X) + (c.X - b.X) * (a.Y - c.Y);
        if (std::abs(denom) < 1e-8f) continue;
        const float wa = ((b.Y - c.Y) * (x - c.X) + (c.X - b.X) * (y - c.Y)) / denom;
        const float wb = ((c.Y - a.Y) * (x - c.X) + (a.X - c.X) * (y - c.Y)) / denom;
        const float wc = 1.0f - wa - wb;
        if (wa < -1e-4f || wb < -1e-4f || wc < -1e-4f) continue;
        const float height = wa * a.Height + wb * b.Height + wc * c.Height;
        best = best ? std::max(*best, height) : height;
    }
    return best;
}

template <typename T>
void Append(std::vector<T>& to, const std::vector<T>& from) {
    to.insert(to.end(), from.begin(), from.end());
}

}  // namespace

const std::vector<RoofMeshVertex>& LotRoofCoverage::RawSurface(const DrawnRoof& roof, float lotPitch,
                                                               bool footprintOnly) {
    const RawKey key{roof, lotPitch, footprintOnly};
    for (const auto& [cached, surface] : rawSurfaces_)
        if (cached == key) return surface;
    auto surface = RoofShapeMesh::Build(roof, lotPitch, 0, 0, {}, Cuts(roof)).Surface;
    if (footprintOnly) surface = RoofShapeMesh::Clip(surface, [&](int x, int y) { return !roof.Covers(x, y); });
    return rawSurfaces_.emplace_back(key, std::move(surface)).second;
}

LotRoofCoverage::Neighbouring LotRoofCoverage::Neighbours(const DrawnRoof& roof, float lotPitch, bool footprintOnly) {
    Neighbouring result;
    bool seenSelf = false;
    for (const auto& other : roofs_) {
        if (other == roof) {
            seenSelf = true;
            continue;
        }
        if (other.Shape == RoofShape::Dormer || (ghost_ && other.SamePlace(*ghost_))) continue;
        if (other.X - 1 >= roof.Right() + 1 || roof.X - 1 >= other.Right() + 1 || other.Y - 1 >= roof.Bottom() + 1 ||
            roof.Y - 1 >= other.Bottom() + 1)
            continue;
        Append(seenSelf ? result.Later : result.Earlier, RawSurface(other, lotPitch, footprintOnly));
    }
    return result;
}

std::vector<RoofCut> LotRoofCoverage::Cuts(const DrawnRoof& roof) const {
    std::vector<RoofCut> cuts;
    if (roof.Shape == RoofShape::Dormer) return cuts;
    for (const auto& corner : diagonals_)
        if (corner.X == (corner.Left ? roof.X : roof.Right() - 1) &&
            corner.Y == (corner.Low ? roof.Bottom() - 1 : roof.Y))
            cuts.push_back(corner.Cut);
    return cuts;
}

const RoofShapeGeometry& LotRoofCoverage::Shape(const DrawnRoof& roof, float lotPitch, float dormerBase,
                                                float trimDepth) {
    const ShapeKey key{roof, lotPitch, dormerBase, trimDepth};
    for (const auto& [cached, geometry] : shapes_)
        if (cached == key) return geometry;
    RoofShapeGeometry geometry;
    // trimHidden reads these after the branch that fills them.
    std::vector<RoofMeshVertex> walls;
    std::vector<RoofMeshVertex> whole;
    std::vector<RoofMeshVertex> ownRaw;
    const auto buriedOverhangAt = [&](float x, float y) {
        if (walls.empty() || roof.Covers(static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y))))
            return false;
        const float cx = std::clamp(x, roof.X + 0.05f, roof.Right() - 0.05f);
        const float cy = std::clamp(y, roof.Y + 0.05f, roof.Bottom() - 0.05f);
        const auto neighbourTop = RoofShapeMesh::HeightAt(walls, cx, cy);
        if (!neighbourTop) return false;
        const auto ownTop = RoofShapeMesh::HeightAt(ownRaw, cx, cy);
        return ownTop && *neighbourTop > *ownTop + 1e-3f;
    };
    RoofShapeMesh::PointHidden trimHidden;
    if (roof.Shape == RoofShape::Dormer) {
        geometry = RoofShapeMesh::Build(roof, lotPitch, dormerBase, trimDepth);
    } else {
        const bool placing = ghost_ && roof.SamePlace(*ghost_);
        const auto nearWalls = placing ? Neighbouring{} : Neighbours(roof, lotPitch, true);
        const auto nearWhole = placing ? Neighbouring{} : Neighbours(roof, lotPitch, false);
        walls = nearWalls.Earlier;
        Append(walls, nearWalls.Later);
        whole = nearWhole.Earlier;
        Append(whole, nearWhole.Later);
        if (!walls.empty()) ownRaw = RawSurface(roof, lotPitch, true);
        if (!whole.empty())
            trimHidden = [&](float x, float y, float height) {
                const auto top = RoofShapeMesh::HeightAt(whole, x, y);
                return (top && *top > height + 1e-3f) || buriedOverhangAt(x, y);
            };
        geometry = RoofShapeMesh::Build(roof, lotPitch, dormerBase, trimDepth, trimHidden, Cuts(roof));
        if (!whole.empty()) {
            auto inside = RoofShapeMesh::Clip(geometry.Surface, [&](int x, int y) { return !roof.Covers(x, y); });
            auto overhang = RoofShapeMesh::Clip(geometry.Surface, [&](int x, int y) {
                return roof.Covers(x, y) || buriedOverhangAt(x + 0.5f, y + 0.5f);
            });
            inside = RoofShapeMesh::Above(RoofShapeMesh::Above(inside, nearWalls.Earlier, true), nearWalls.Later, false);
            overhang =
                RoofShapeMesh::Above(RoofShapeMesh::Above(overhang, nearWhole.Earlier, true), nearWhole.Later, false);
            Append(inside, overhang);
            geometry.Surface = std::move(inside);
        }
    }
    const auto wallFaceHidden = [&](const RoofWallFace& face, int tx, int ty) {
        if (face.OutwardX != 0) {
            const int insideX = face.OutwardX > 0 ? face.Line - 1 : face.Line;
            const int outsideX = insideX + face.OutwardX;
            const int cy = std::clamp(ty, face.From, face.To - 1);
            if (UnderUpperFloor(insideX, cy) || TileFlag(upperIndoor_, outsideX, cy)) return true;
            return (ty < face.From || ty >= face.To) &&
                   (TileFlag(indoor_, insideX, ty) || TileFlag(indoor_, outsideX, ty) ||
                    TileFlag(indoor_, outsideX, cy) || UnderUpperFloor(insideX, ty) || UnderUpperFloor(outsideX, ty));
        }
        if (face.OutwardY != 0) {
            const int insideY = face.OutwardY > 0 ? face.Line - 1 : face.Line;
            const int outsideY = insideY + face.OutwardY;
            const int cx = std::clamp(tx, face.From, face.To - 1);
            if (UnderUpperFloor(cx, insideY) || TileFlag(upperIndoor_, cx, outsideY)) return true;
            return (tx < face.From || tx >= face.To) &&
                   (TileFlag(indoor_, tx, insideY) || TileFlag(indoor_, tx, outsideY) ||
                    TileFlag(indoor_, cx, outsideY) || UnderUpperFloor(tx, insideY) || UnderUpperFloor(tx, outsideY));
        }
        return UnderUpperFloor(tx, ty);
    };
    const RoofShapeMesh::TileHidden underUpper = [&](int x, int y) { return UnderUpperFloor(x, y); };
    if (upperFloors_) {
        const RoofShapeMesh::TileHidden hiddenUnderUpper = [&](int x, int y) {
            if (UnderUpperFloor(x, y)) return true;
            if (roof.Covers(x, y)) return false;
            const int cx = std::clamp(x, roof.X, roof.Right() - 1);
            const int cy = std::clamp(y, roof.Y, roof.Bottom() - 1);
            return UnderUpperFloor(cx, cy);
        };
        geometry = RoofShapeMesh::Without(geometry, hiddenUnderUpper, underUpper, wallFaceHidden);
        if (trimDepth > 0 && roof.Shape != RoofShape::Dormer)
            Append(geometry.Trim, RoofShapeMesh::ExposedCutTrim(geometry.Surface, hiddenUnderUpper, underUpper,
                                                                trimDepth, trimHidden));
        if (roof.Shape != RoofShape::Dormer)
            Append(geometry.Trim, RoofShapeMesh::CutCaps(geometry.Surface, [&](int x, int y) {
                       return UnderUpperFloor(x, y) && std::ranges::any_of(diagonals_, [&](const RoofDiagonal& corner) {
                                  return corner.X == x && corner.Y == y;
                              });
                   }));
    } else if (indoor_ && !geometry.Walls.empty()) {
        const RoofShapeMesh::TileHidden nothing = [](int, int) { return false; };
        geometry = RoofShapeMesh::Without(geometry, nothing, nothing, wallFaceHidden);
    }
    return shapes_.emplace_back(key, std::move(geometry)).second;
}

float LotRoofCoverage::DormerBase(const DrawnRoof& dormer, float lotPitch) {
    const auto [near, far] = DormerEnds(dormer, lotPitch);
    return std::min(near, far);
}

int LotRoofCoverage::DormerFrontWall(const DrawnRoof& dormer, float lotPitch) {
    const auto [near, far] = DormerEnds(dormer, lotPitch);
    return near <= far ? 0 : 1;
}

std::optional<float> LotRoofCoverage::DormerRiseForWindow(const DrawnRoof& dormer, float lotPitch, int windowWidth,
                                                          int windowHeight) {
    const float pitch = dormer.Pitch.value_or(lotPitch);
    const auto rise = RoofShapeMesh::DormerRiseForWindow(windowWidth, windowHeight, pitch);
    if (!rise) return std::nullopt;
    if (*rise <= RoofShapeMesh::DormerRise) return rise;
    const auto [near, far] = DormerEnds(dormer, lotPitch);
    const float hostTop = std::max(near, far) + pitch * 0.05f;
    DrawnRoof raised = dormer;
    raised.Rise = rise;
    if (RoofShapeMesh::DormerRidge(raised, pitch, std::min(near, far)) <= hostTop) return rise;
    return std::nullopt;
}

std::pair<float, float> LotRoofCoverage::DormerEnds(const DrawnRoof& dormer, float lotPitch) {
    const bool facing = dormer.Facing == 1;
    const float x0 = facing ? dormer.X + dormer.Width / 2.0f : dormer.X + 0.05f;
    const float y0 = facing ? dormer.Y + 0.05f : dormer.Y + dormer.Depth / 2.0f;
    const float x1 = facing ? dormer.X + dormer.Width / 2.0f : dormer.Right() - 0.05f;
    const float y1 = facing ? dormer.Bottom() - 0.05f : dormer.Y + dormer.Depth / 2.0f;
    const float near = HostHeight(x0, y0, lotPitch);
    const float far = HostHeight(x1, y1, lotPitch);
    return {near, far};
}

std::optional<DrawnRoof> LotRoofCoverage::PlaceDormer(int level, int x, int y, float lotPitch) {
    constexpr float Step = 1e-3f;
    const int tiles = size_ / 2;
    const auto height = [&](int tx, int ty) {
        return tx >= 1 && ty >= 1 && tx < tiles - 1 && ty < tiles - 1 && Has(ty * 2 + 1, tx * 2 + 1)
                   ? HostHeight(tx + 0.5f, ty + 0.5f, lotPitch)
                   : -1.0f;
    };
    const float here = height(x, y);
    if (here <= Step) return std::nullopt;
    static constexpr std::pair<int, int> Directions[] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
    // The lowest neighbour downhill, or failing that the highest one uphill; the first of equals.
    std::optional<std::pair<int, int>> down;
    float chosen = 0;
    for (const auto& d : Directions) {
        const float h = height(x + d.first, y + d.second);
        if (h >= 0 && h < here - Step && (!down || h < chosen)) {
            down = d;
            chosen = h;
        }
    }
    if (!down) {
        for (const auto& d : Directions) {
            const float h = height(x - d.first, y - d.second);
            if (h > here + Step && (!down || h > chosen)) {
                down = d;
                chosen = h;
            }
        }
    }
    if (!down) return std::nullopt;
    const auto [dx, dy] = *down;
    int fx = x, fy = y;
    while (true) {
        const float next = height(fx + dx, fy + dy);
        if (!(next >= 0 && next < height(fx, fy) - Step)) break;
        fx += dx;
        fy += dy;
    }
    int rx = x, ry = y;
    while (height(rx - dx, ry - dy) > height(rx, ry) + Step) {
        rx -= dx;
        ry -= dy;
    }
    if (fx == rx && fy == ry && height(rx - dx, ry - dy) >= 0) {
        rx -= dx;
        ry -= dy;
    }
    const int x0 = std::min(fx, rx), y0 = std::min(fy, ry);
    const bool alongX = dx != 0;
    return DrawnRoof{level, x0,
                     y0,    alongX ? std::abs(fx - rx) + 1 : 1,
                     alongX ? 1 : std::abs(fy - ry) + 1,
                     RoofShape::Dormer,
                     alongX ? 0 : 1};
}

std::optional<float> LotRoofCoverage::SurfaceHeight(const DrawnRoof& roof, float x, float y, float lotPitch) {
    if (!(roof.X - 1 <= x && x <= roof.Right() + 1 && roof.Y - 1 <= y && y <= roof.Bottom() + 1)) return std::nullopt;
    const float base = roof.Shape == RoofShape::Dormer ? DormerBase(roof, lotPitch) : 0;
    return Sample(Shape(roof, lotPitch, base).Surface, x, y);
}

float LotRoofCoverage::HostHeight(float x, float y, float lotPitch) {
    float best = 0;
    for (const auto& roof : roofs_) {
        if (roof.Shape == RoofShape::Dormer) continue;
        if (const auto height = Sample(Shape(roof, lotPitch).Surface, x, y)) best = std::max(best, *height);
    }
    const int row = static_cast<int>(std::floor(y * 2)), column = static_cast<int>(std::floor(x * 2));
    if (classic_ && row >= 0 && row < classic_->Size() && column >= 0 && column < classic_->Size() &&
        classic_->Has(row, column)) {
        const auto cell = RoofCellMesh::Build(*classic_, row, column, lotPitch);
        if (const auto classicHeight = Sample(cell, x, y)) best = std::max(best, *classicHeight);
    }
    return best;
}

LotRoofCoverage::Levels LotRoofCoverage::Build(const Formats::IffFile& lot, int stories,
                                               const std::vector<Simulation::XObject*>& objects,
                                               const Base::Dictionary<int, RoofGrid>* classicGrids) {
    const auto plan = LotRoofPlan::Read(lot);
    const int size = LotWalls::Size * 2;
    Levels result;
    std::optional<RoofGrid> upper;
    for (int level = stories; level >= 1; level--) {
        std::shared_ptr<LotRoofCoverage> coverage(new LotRoofCoverage());
        if (plan.Auto() == AutoRoofStyle::Classic) {
            const RoofGrid* given = nullptr;
            if (classicGrids) given = classicGrids->Find(level);
            coverage->classic_.emplace(given ? *given
                                             : LotRoofGrid::Build(lot, level, objects, upper ? &*upper : nullptr));
            upper = coverage->classic_;
        }
        coverage->size_ = size;
        coverage->indoor_ = IndoorRooms(lot, level);
        if (level < stories) coverage->upperFloors_ = UpperFloors(lot, level + 1);
        if (level < stories) coverage->upperIndoor_ = IndoorRooms(lot, level + 1);
        coverage->shaped_.assign(size * size, false);
        coverage->roofs_ = plan.OnLevel(level);
        Append(coverage->roofs_,
               RoofFootprint::AutoRoofs(lot, level, objects, plan.Auto(), coverage->upperFloors_));
        for (const auto& roof : coverage->roofs_) {
            for (int row = std::max(0, roof.Y * 2 - 1); row <= std::min(size - 1, roof.Bottom() * 2); row++)
                for (int column = std::max(0, roof.X * 2 - 1); column <= std::min(size - 1, roof.Right() * 2);
                     column++)
                    if (!(coverage->upperFloors_ &&
                          coverage->upperFloors_->at(row / 2 * LotWalls::Size + column / 2)))
                        coverage->shaped_[row * size + column] = true;
        }
        coverage->diagonals_ = Diagonals(lot, level);
        coverage->ghost_ = LotRoofPlan::Ghost(lot);
        result.Set(level, std::move(coverage));
    }
    return result;
}

std::vector<RoofDiagonal> LotRoofCoverage::Diagonals(const Formats::IffFile& lot, int level) {
    std::vector<RoofDiagonal> result;
    if (!LotWalls::HasStoredArray(lot, level)) return result;
    const auto rooms = RoomMap::Build(lot, level, LotWalls::Size, LotWalls::Size);
    const auto open = [&](std::uint16_t room) { return room == RoomMap::NoRoom || rooms.IsOutside(room); };
    const float root = std::sqrt(0.5f);
    for (int y = 0; y < LotWalls::Size; y++)
        for (int x = 0; x < LotWalls::Size; x++) {
            const auto kind = rooms.DiagonalKind(x, y);
            if ((kind & 0x30) == 0) continue;
            const auto pair = rooms.AdjacentRoomsAtTile(x, y);
            if (!pair || open(pair->first) == open(pair->second)) continue;
            const bool firstOpen = open(pair->first);
            if ((kind & 0x10) != 0) {
                const int sum = x + y + 1;
                result.push_back(firstOpen ? RoofDiagonal{x, y, {root, root, -sum * root}, false, true}
                                           : RoofDiagonal{x, y, {-root, -root, sum * root}, true, false});
            } else {
                const int difference = x - y;
                result.push_back(firstOpen ? RoofDiagonal{x, y, {-root, root, difference * root}, false, false}
                                           : RoofDiagonal{x, y, {root, -root, -difference * root}, true, true});
            }
        }
    return result;
}

LotRoofCoverage::Mask LotRoofCoverage::UpperFloors(const Formats::IffFile& lot, int level) {
    if (level > LotGeometry::MaxSupportedStories) return std::nullopt;
    std::optional<LotFloors> floors;
    if (LotFloors::HasStoredArray(lot, level)) floors.emplace(LotFloors::Read(lot, level));
    const auto rooms = RoomMap::Build(lot, level, LotWalls::Size, LotWalls::Size);
    std::vector<bool> covered(LotWalls::Size * LotWalls::Size);
    bool any = false;
    for (int y = 0; y < LotWalls::Size; y++)
        for (int x = 0; x < LotWalls::Size; x++) {
            const auto room = rooms.RoomAt(x, y);
            if ((!floors || floors->At(x, y) == 0) && (room == RoomMap::NoRoom || rooms.IsOutside(room))) continue;
            covered[y * LotWalls::Size + x] = any = true;
        }
    if (!any) return std::nullopt;
    return covered;
}

LotRoofCoverage::Mask LotRoofCoverage::IndoorRooms(const Formats::IffFile& lot, int level) {
    if (level > LotGeometry::MaxSupportedStories || !LotWalls::HasStoredArray(lot, level)) return std::nullopt;
    const auto rooms = RoomMap::Build(lot, level, LotWalls::Size, LotWalls::Size);
    std::vector<bool> covered(LotWalls::Size * LotWalls::Size);
    bool any = false;
    for (int y = 0; y < LotWalls::Size; y++)
        for (int x = 0; x < LotWalls::Size; x++) {
            const auto room = rooms.RoomAt(x, y);
            if (room == RoomMap::NoRoom || rooms.IsOutside(room)) continue;
            covered[y * LotWalls::Size + x] = any = true;
        }
    if (!any) return std::nullopt;
    return covered;
}

}  // namespace SimsEngine::World
