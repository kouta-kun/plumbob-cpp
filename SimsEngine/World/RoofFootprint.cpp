#include "SimsEngine/World/RoofFootprint.hpp"

#include <algorithm>
#include <limits>
#include <set>
#include <tuple>

#include "SimsEngine/World/LotRoofCoverage.hpp"
#include "SimsEngine/World/LotRoofGrid.hpp"
#include "SimsEngine/World/LotWalls.hpp"

namespace SimsEngine::World {
namespace {

struct Area {
    int X = 0;
    int Y = 0;
    int Width = 0;
    int Depth = 0;
};

bool RowHas(const std::vector<bool>& mask, int size, int x, int y, int width) {
    for (int cx = x; cx < x + width; cx++)
        if (mask[y * size + cx]) return true;
    return false;
}

bool ColHas(const std::vector<bool>& mask, int size, int x, int y, int depth) {
    for (int cy = y; cy < y + depth; cy++)
        if (mask[cy * size + x]) return true;
    return false;
}

struct Extent {
    int MinX, MinY, MaxX, MaxY;
};

std::optional<Extent> Bounds(const std::vector<bool>& mask, int size) {
    int minX = size, minY = size, maxX = -1, maxY = -1;
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++) {
            if (!mask[y * size + x]) continue;
            minX = std::min(minX, x);
            maxX = std::max(maxX, x);
            minY = std::min(minY, y);
            maxY = std::max(maxY, y);
        }
    if (maxX < 0) return std::nullopt;
    return Extent{minX, minY, maxX, maxY};
}

// In the order first found, which is the order a .NET HashSet with no removals enumerates.
std::vector<Area> MaximalRectangles(const std::vector<bool>& mask, int size, const Extent& e) {
    std::vector<int> right(size * size);
    std::vector<int> down(size * size);
    for (int y = e.MaxY; y >= e.MinY; y--)
        for (int x = e.MaxX; x >= e.MinX; x--) {
            if (!mask[y * size + x]) continue;
            right[y * size + x] = 1 + (x < e.MaxX ? right[y * size + x + 1] : 0);
            down[y * size + x] = 1 + (y < e.MaxY ? down[(y + 1) * size + x] : 0);
        }
    const auto rowFilled = [&](int x, int y, int width) { return right[y * size + x] >= width; };
    const auto columnFilled = [&](int x, int y, int depth) { return down[y * size + x] >= depth; };
    std::vector<Area> found;
    std::set<std::tuple<int, int, int, int>> seen;
    for (int y0 = e.MinY; y0 <= e.MaxY; y0++)
        for (int x0 = e.MinX; x0 <= e.MaxX; x0++) {
            const int width = right[y0 * size + x0];
            for (int w = width; w >= 1; w--) {
                int depth = 1;
                while (y0 + depth <= e.MaxY && rowFilled(x0, y0 + depth, w)) depth++;
                const bool extendsLeft = x0 > e.MinX && columnFilled(x0 - 1, y0, depth);
                const bool extendsUp = y0 > e.MinY && rowFilled(x0, y0 - 1, w);
                const bool extendsRight = x0 + w <= e.MaxX && columnFilled(x0 + w, y0, depth);
                if (!extendsLeft && !extendsUp && !extendsRight && seen.emplace(x0, y0, w, depth).second)
                    found.push_back({x0, y0, w, depth});
            }
        }
    return found;
}

}  // namespace

std::vector<DrawnRoof> RoofFootprint::AutoRoofs(const Formats::IffFile& lot, int level,
                                                const std::vector<Simulation::XObject*>& objects, AutoRoofStyle style,
                                                const std::optional<std::vector<bool>>& upperFloors) {
    if (style != AutoRoofStyle::Gable) return {};
    const auto seeded = LotRoofGrid::Seed(lot, level, objects);
    const int size = LotWalls::Size;
    std::vector<bool> mask(size * size);
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++)
            mask[y * size + x] = seeded.Has(y * 2, x * 2) || seeded.Has(y * 2, x * 2 + 1) ||
                                 seeded.Has(y * 2 + 1, x * 2) || seeded.Has(y * 2 + 1, x * 2 + 1);
    const auto diagonals = LotRoofCoverage::Diagonals(lot, level);
    const auto blocked = upperFloors ? upperFloors : LotRoofCoverage::UpperFloors(lot, level + 1);
    std::vector<Piece> pieces;
    const auto cover = Cover(mask, size, blocked);
    for (std::size_t index = 0; index < cover.size(); index++) {
        const auto& rect = cover[index];
        const bool hip = index > 0 && std::ranges::any_of(diagonals, [&](const RoofDiagonal& corner) {
            return corner.X == (corner.Left ? rect.X : rect.X + rect.Width - 1) &&
                   corner.Y == (corner.Low ? rect.Y + rect.Depth - 1 : rect.Y);
        });
        pieces.push_back({rect.X, rect.Y, rect.Width, rect.Depth, rect.Facing, hip});
    }
    WrapBays(pieces);
    std::vector<DrawnRoof> roofs;
    for (const auto& piece : pieces)
        roofs.push_back({level, piece.X, piece.Y, piece.Width, piece.Depth,
                         piece.Hip ? RoofShape::Hip : RoofShape::Gable, piece.Hip ? 0 : piece.Facing});
    return roofs;
}

void RoofFootprint::WrapBays(std::vector<Piece>& pieces) {
    for (int b = 0; b < static_cast<int>(pieces.size()); b++) {
        Piece bay = pieces[b];
        if (!bay.Hip) continue;
        for (int g = 0; g < static_cast<int>(pieces.size()); g++) {
            const Piece gable = pieces[g];
            if (gable.Hip) continue;
            const bool alongY = gable.Facing == 1 && (bay.X == gable.X + gable.Width || bay.X + bay.Width == gable.X) &&
                                bay.Y >= gable.Y && bay.Y + bay.Depth <= gable.Y + gable.Depth;
            const bool alongX = gable.Facing == 0 && (bay.Y == gable.Y + gable.Depth || bay.Y + bay.Depth == gable.Y) &&
                                bay.X >= gable.X && bay.X + bay.Width <= gable.X + gable.Width;
            if (!alongY && !alongX) continue;
            const bool before = alongY ? bay.Y > gable.Y : bay.X > gable.X;
            const bool after = alongY ? bay.Y + bay.Depth < gable.Y + gable.Depth
                                      : bay.X + bay.Width < gable.X + gable.Width;
            if (before && after) continue;
            std::vector<Piece> rest;
            if (alongY) {
                const int into = bay.Depth / 2;
                if (bay.Y > gable.Y) {
                    Piece low = gable;
                    low.Depth = bay.Y - gable.Y + into;
                    rest.push_back(low);
                }
                if (bay.Y + bay.Depth < gable.Y + gable.Depth) {
                    Piece high = gable;
                    high.Y = bay.Y + bay.Depth - into;
                    high.Depth = gable.Y + gable.Depth - bay.Y - bay.Depth + into;
                    rest.push_back(high);
                }
                bay.X = std::min(bay.X, gable.X);
                bay.Width = bay.Width + gable.Width;
            } else {
                const int into = bay.Width / 2;
                if (bay.X > gable.X) {
                    Piece low = gable;
                    low.Width = bay.X - gable.X + into;
                    rest.push_back(low);
                }
                if (bay.X + bay.Width < gable.X + gable.Width) {
                    Piece high = gable;
                    high.X = bay.X + bay.Width - into;
                    high.Width = gable.X + gable.Width - bay.X - bay.Width + into;
                    rest.push_back(high);
                }
                bay.Y = std::min(bay.Y, gable.Y);
                bay.Depth = bay.Depth + gable.Depth;
            }
            pieces[b] = bay;
            pieces.erase(pieces.begin() + g);
            pieces.insert(pieces.begin() + g, rest.begin(), rest.end());
            if (g < b) b += static_cast<int>(rest.size()) - 1;
            break;
        }
    }
}

std::vector<RoofFootprint::Rect> RoofFootprint::Cover(const std::vector<bool>& mask, int size,
                                                      const std::optional<std::vector<bool>>& blocked) {
    std::vector<Rect> result;
    std::vector<bool> uncovered = mask;
    std::vector<bool> allowed(size * size);
    std::vector<int> owner(size * size, -1);
    while (const auto bounds = Bounds(uncovered, size)) {
        for (std::size_t i = 0; i < allowed.size(); i++) allowed[i] = uncovered.at(i) || (blocked && blocked->at(i));
        const auto candidates = MaximalRectangles(allowed, size, *bounds);
        if (candidates.empty()) break;
        struct Candidate {
            int X, Y, Width, Depth, Uncovered, Blocked;
        };
        std::optional<Candidate> best;
        for (const auto& rect : candidates) {
            int rx = rect.X, ry = rect.Y, rw = rect.Width, rd = rect.Depth;
            while (rd > 0 && !RowHas(uncovered, size, rx, ry, rw)) {
                ry++;
                rd--;
            }
            while (rd > 0 && !RowHas(uncovered, size, rx, ry + rd - 1, rw)) rd--;
            while (rw > 0 && !ColHas(uncovered, size, rx, ry, rd)) {
                rx++;
                rw--;
            }
            while (rw > 0 && !ColHas(uncovered, size, rx + rw - 1, ry, rd)) rw--;
            if (rw <= 0 || rd <= 0) continue;
            int uCount = 0;
            for (int cy = ry; cy < ry + rd; cy++)
                for (int cx = rx; cx < rx + rw; cx++)
                    if (uncovered[cy * size + cx]) uCount++;
            const int bCount = rw * rd - uCount;
            if (uCount == 0 || uCount * 2 < rw * rd) continue;
            const Candidate item{rx, ry, rw, rd, uCount, bCount};
            const auto better = [&](const Candidate& cur) {
                if (item.Uncovered != cur.Uncovered) return item.Uncovered > cur.Uncovered;
                if (item.Blocked != cur.Blocked) return item.Blocked < cur.Blocked;
                const int narrow = std::min(item.Width, item.Depth);
                const int curNarrow = std::min(cur.Width, cur.Depth);
                if (narrow != curNarrow) return narrow > curNarrow;
                return item.Y < cur.Y || (item.Y == cur.Y && item.X < cur.X);
            };
            if (!best || better(*best)) best = item;
        }
        if (!best) break;
        int x = best->X, y = best->Y, width = best->Width, depth = best->Depth;
        const auto span = [&](int cx, int cy) {
            if (cx < 0 || cy < 0 || cx >= size || cy >= size || owner[cy * size + cx] < 0) return 0;
            const auto& neighbour = result[owner[cy * size + cx]];
            return neighbour.Facing == 0 ? neighbour.Depth : neighbour.Width;
        };
        // The tile beside one side of the picked rectangle, for each place along it.
        const auto beside = [&](int side, int i) {
            return side == 0   ? std::pair{x - 1, y + i}
                   : side == 1 ? std::pair{x + width, y + i}
                   : side == 2 ? std::pair{x + i, y - 1}
                               : std::pair{x + i, y + depth};
        };
        const auto length = [&](int side) { return side < 2 ? depth : width; };
        const auto sideSpan = [&](int side) {
            int most = 0;
            for (int i = 0; i < length(side); i++) {
                const auto [cx, cy] = beside(side, i);
                most = std::max(most, span(cx, cy));
            }
            return most;
        };
        const auto sideContact = [&](int side) {
            int count = 0;
            for (int i = 0; i < length(side); i++) {
                const auto [cx, cy] = beside(side, i);
                if (span(cx, cy) > 0) count++;
            }
            return count;
        };
        const auto sideOwner = [&](int side) {
            int least = std::numeric_limits<int>::max();
            for (int i = 0; i < length(side); i++) {
                const auto [cx, cy] = beside(side, i);
                if (cx < 0 || cy < 0 || cx >= size || cy >= size) continue;
                const int o = owner[cy * size + cx];
                if (o >= 0) least = std::min(least, o);
            }
            return least;
        };
        const auto sideJoins = [&](int side) { return sideSpan(side) > 0; };
        const int joinedX = std::max(sideSpan(0), sideSpan(1));
        const int joinedY = std::max(sideSpan(2), sideSpan(3));
        const int contactX = std::max(sideContact(0), sideContact(1));
        const int contactY = std::max(sideContact(2), sideContact(3));
        const int ownerX = std::min(sideOwner(0), sideOwner(1));
        const int ownerY = std::min(sideOwner(2), sideOwner(3));
        const bool canCrossX = joinedX > 0 && depth <= joinedX;
        const bool canCrossY = joinedY > 0 && width <= joinedY;
        const int facing = canCrossX && canCrossY
                               ? (contactX != contactY ? (contactX > contactY ? 0 : 1)
                                  : joinedX != joinedY ? (joinedX > joinedY ? 0 : 1)
                                  : ownerX <= ownerY   ? 0
                                                       : 1)
                           : canCrossX                      ? 0
                           : canCrossY                      ? 1
                           : (joinedX > 0) == (joinedY > 0) ? DrawnRoof::DefaultFacing(RoofShape::Gable, width, depth)
                           : joinedX > 0                    ? 1
                                                            : 0;
        const bool crosses = facing == 0 ? canCrossX : canCrossY;
        for (int cy = y; cy < y + depth; cy++)
            for (int cx = x; cx < x + width; cx++) {
                uncovered[cy * size + cx] = false;
                owner[cy * size + cx] = static_cast<int>(result.size());
            }
        const int reach = ((facing == 0 ? depth : width) + 1) / 2;
        const auto filled = [&](int cx, int cy) {
            return cx >= 0 && cy >= 0 && cx < size && cy < size && mask[cy * size + cx];
        };
        const auto columnFilled = [&](int cx) {
            for (int cy = y; cy < y + depth; cy++)
                if (!filled(cx, cy)) return false;
            return true;
        };
        const auto rowFilled = [&](int cy) {
            for (int cx = x; cx < x + width; cx++)
                if (!filled(cx, cy)) return false;
            return true;
        };
        if (crosses && facing == 0) {
            int left = 0;
            while (left < reach && sideJoins(0) && columnFilled(x - left - 1)) left++;
            int right = 0;
            while (right < reach && sideJoins(1) && columnFilled(x + width + right)) right++;
            x -= left;
            width += left + right;
        } else if (crosses) {
            int top = 0;
            while (top < reach && sideJoins(2) && rowFilled(y - top - 1)) top++;
            int bottom = 0;
            while (bottom < reach && sideJoins(3) && rowFilled(y + depth + bottom)) bottom++;
            y -= top;
            depth += top + bottom;
        }
        result.push_back({x, y, width, depth, facing});
    }
    return result;
}

}  // namespace SimsEngine::World
