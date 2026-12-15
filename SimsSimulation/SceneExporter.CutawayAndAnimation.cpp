// SceneExporter.CutawayAndAnimation.cs
#include <algorithm>
#include <cmath>

#include "SimsSimulation/SceneExporter.hpp"

namespace SimsSimulation {

using SimsEngine::Formats::LotArray;
using SimsEngine::World::LotFoundation;
using SimsEngine::World::RoomMap;

SceneExporter::Mask SceneExporter::CutawayMatrix(const RoomMap& rooms, const LotCamera& camera, int lotSize,
                                                 const std::set<std::uint16_t>& selected,
                                                 const std::set<std::pair<int, int>>& extraTiles, int zoom,
                                                 const std::function<float(int, int)>& altitudePixels) {
    zoom = std::clamp(zoom, 1, 3);
    Mask mask(static_cast<std::size_t>(lotSize) * lotSize, 0);
    for (const auto& [x, y] : extraTiles)
        if (x >= 0 && y >= 0 && x < lotSize && y < lotSize) mask[y * lotSize + x] = 1;
    if (selected.empty()) return mask;
    const int unit = 8 << zoom, half = unit / 2, story = CutawayStoryPixels(zoom), boxX = unit - 2;
    const float altitudeScale = std::pow(2.0f, static_cast<float>(zoom - 2));
    auto Altitude = [&](int sx, int sy) -> float { return !altitudePixels ? 0.0f : altitudePixels(sx, sy) * altitudeScale; };
    auto InLot = [&](int cameraX, int cameraY) {
        return cameraX >= 1 && cameraY >= 1 && cameraX <= lotSize - 2 && cameraY <= lotSize - 2;
    };
    auto Walk = [&](int x, int y, int raiseMin, int cutMax) {
        mask[y * lotSize + x] = 1;
        const auto origin = camera.CameraPoint(x + 0.5f, y + 0.5f);
        const int originX = static_cast<int>(std::floor(origin.X)), originY = static_cast<int>(std::floor(origin.Y));
        const float originAltitude = Altitude(x, y);
        const int minDelta = 3 - 2 * unit + raiseMin * unit, maxDelta = 2 * unit - 2 - cutMax * unit;
        int walkX = originX, walkY = originY + 1;
        for (int guard = 0; guard < 4 * lotSize; guard++) {
            int outside = 0;
            for (int check = 0; check < 3; check++) {
                if (!InLot(walkX, walkY)) {
                    outside++;
                } else {
                    const auto [sx, sy] = camera.SourceTile(walkX, walkY);
                    if (sx >= 0 && sy >= 0 && sx < lotSize && sy < lotSize && !mask[sy * lotSize + sx]) {
                        const int dx = walkX - originX, dy = walkY - originY;
                        const int screenX = unit * (dx - dy);
                        const float screenY = static_cast<float>(half * (dx + dy)) - (Altitude(sx, sy) - originAltitude);
                        if (screenX <= maxDelta && screenX >= minDelta && screenY <= static_cast<float>(story + boxX - 1) &&
                            screenY >= static_cast<float>(2 - unit))
                            mask[sy * lotSize + sx] = 1;
                    }
                }
                if (check == 0) {
                    walkX++;
                    walkY--;
                } else if (check == 1) {
                    walkY++;
                }
            }
            if (outside >= 3) break;
            walkY++;
        }
    };
    for (int y = 0; y < lotSize && y < rooms.Height; y++)
        for (int x = 0; x < lotSize && x < rooms.Width; x++) {
            const std::uint16_t room = rooms.RoomAt(x, y);
            if (selected.contains(room) && !rooms.IsOutside(room)) {
                Walk(x, y, 0, 0);
            } else if (room == RoomMap::NoRoom) {
                const auto pair = rooms.AdjacentRoomsAtTile(x, y);
                if (!pair) continue;
                const bool diagonal = rooms.HasRoomDividingDiagonal(x, y);
                if (!diagonal) continue;
                const bool vertical = (rooms.DiagonalKind(x, y) & 0x20) != 0;
                const std::pair<int, int> points[2] = {vertical ? std::pair<int, int>{14, 1} : std::pair<int, int>{1, 1},
                                                       vertical ? std::pair<int, int>{1, 14} : std::pair<int, int>{14, 14}};
                const std::uint16_t rooms2[2] = {pair->first, pair->second};
                const auto centre = camera.CameraPoint(x + 0.5f, y + 0.5f);
                for (int i = 0; i < 2; i++) {
                    if (!selected.contains(rooms2[i]) || rooms.IsOutside(rooms2[i])) continue;
                    const auto p = camera.CameraPoint(x + points[i].first / 16.0f, y + points[i].second / 16.0f);
                    const bool left = (p.X - p.Y) < (centre.X - centre.Y);
                    Walk(x, y, left ? 0 : 1, left ? 1 : 0);
                }
            }
        }
    return mask;
}

std::uint16_t SceneExporter::CutawayProbeRoom(const RoomMap& rooms, const LotCamera& camera, int lotSize, int tileX,
                                              int tileY, int zoom) {
    zoom = std::clamp(zoom, 1, 3);
    const std::uint16_t first = rooms.RoomAt(tileX, tileY);
    std::uint16_t probe = first;
    const int unit = 8 << zoom, half = unit / 2;
    const auto origin = camera.CameraPoint(tileX + 0.5f, tileY + 0.5f);
    const float screenX = static_cast<float>(unit) * (origin.X - origin.Y);
    const float screenY = static_cast<float>(half) * (origin.X + origin.Y);
    for (int step = unit / 2; step < CutawayStoryPixels(zoom) / 2; step += unit / 2) {
        const float x = (screenX + static_cast<float>(step)) / static_cast<float>(unit);
        const float y = screenY / static_cast<float>(half);
        const int cameraX = static_cast<int>(std::floor((y + x) / 2)), cameraY = static_cast<int>(std::floor((y - x) / 2));
        if (cameraX >= 1 && cameraY >= 1 && cameraX <= lotSize - 2 && cameraY <= lotSize - 2) {
            const auto [sx, sy] = camera.SourceTile(cameraX, cameraY);
            if (sx >= 0 && sy >= 0 && sx < rooms.Width && sy < rooms.Height) probe = rooms.RoomAt(sx, sy);
        }
        if (probe != first) break;
    }
    return probe;
}

SceneExporter::EdgeOwnerResult SceneExporter::EdgeOwner(int x, int y, int neighbourX, int neighbourY) {
    const int dx = neighbourX - x;
    const int dy = neighbourY - y;
    if (dx < 0) return {x, y, 0};
    if (dx > 0) return {neighbourX, neighbourY, 0};
    if (dy < 0) return {x, y, 1};
    if (dy > 0) return {neighbourX, neighbourY, 1};
    return {-1, -1, 0};
}

bool SceneExporter::DynamicSpriteVisible(int spriteId, int dynamicBase, int dynamicCount,
                                         const std::vector<std::int16_t>* flags) {
    const int index = spriteId - dynamicBase;
    if (index < 0 || index >= dynamicCount) return true;
    return flags != nullptr && index < static_cast<int>(flags->size()) && (*flags)[index] != 0;
}

int SceneExporter::TerrainType(std::int16_t house) {
    switch (house) {
        case 28: case 29: case 46: case 47: case 48: return 1;
        case 40: case 41: case 42: return 3;
        case 95: case 96: return 6;
        case 99: return 7;
        default: return house >= 90 && house <= 94 ? 5 : 0;
    }
}

float SceneExporter::HeightAtArray(const std::vector<float>& heights, int x, int y) {
    x = std::clamp(x, 0, Size - 1);
    y = std::clamp(y, 0, Size - 1);
    return heights[x * Size + y];
}

float SceneExporter::ElevationAt(const std::vector<float>& heights, float baseHeight, float x, float y) {
    const int left = std::clamp(static_cast<int>(x), 0, Size - 1);
    const int top = std::clamp(static_cast<int>(y), 0, Size - 1);
    const int right = std::min(left + 1, Size - 1);
    const int bottom = std::min(top + 1, Size - 1);
    const float fx = std::clamp(x - static_cast<float>(left), 0.0f, 1.0f);
    const float fy = std::clamp(y - static_cast<float>(top), 0.0f, 1.0f);
    const float upper = HeightAtArray(heights, left, top) * (1 - fx) + HeightAtArray(heights, right, top) * fx;
    const float lower = HeightAtArray(heights, left, bottom) * (1 - fx) + HeightAtArray(heights, right, bottom) * fx;
    return (upper * (1 - fy) + lower * fy - baseHeight) * 0.75f;
}

std::optional<SceneExporter::Mask> SceneExporter::ComputeCutawayMask(
    const RoomMap* rooms, const LotCamera& camera, int lotSize, const std::string& wallMode,
    std::optional<std::pair<int, int>> cutawayTile, const std::vector<std::uint16_t>* cutawayRooms,
    std::optional<std::pair<int, int>> cutawaySim, int cutawayZoom, const std::vector<float>& heights, float baseHeight,
    bool raiseHoveredWalls, const LotArray* viewLevelWalls, const LotFoundation* foundation) {
    if (wallMode != "cutaway" || rooms == nullptr) return std::nullopt;
    std::set<std::uint16_t> selectedCutawayRooms;
    std::set<std::pair<int, int>> cutawayRectangleTiles;
    std::set<std::uint16_t> touchedRooms;
    if (cutawayRooms != nullptr) touchedRooms.insert(cutawayRooms->begin(), cutawayRooms->end());
    if (cutawayTile && cutawayTile->first >= 0 && cutawayTile->second >= 0 && cutawayTile->first < rooms->Width &&
        cutawayTile->second < rooms->Height) {
        const auto hoveredRoom = rooms->RoomAt(cutawayTile->first, cutawayTile->second);
        if (hoveredRoom != RoomMap::NoRoom) touchedRooms.insert(hoveredRoom);
    }
    bool simOutside = false;
    if (cutawaySim && cutawaySim->first >= 0 && cutawaySim->second >= 0 && cutawaySim->first < rooms->Width &&
        cutawaySim->second < rooms->Height) {
        const auto simRoom = rooms->RoomAt(cutawaySim->first, cutawaySim->second);
        if (simRoom != RoomMap::NoRoom) {
            touchedRooms.insert(simRoom);
            if (rooms->IsOutside(simRoom)) {
                simOutside = true;
                for (const auto& tile : CutawayRectangle(camera, cutawaySim->first, cutawaySim->second, lotSize))
                    cutawayRectangleTiles.insert(tile);
            }
        }
    }
    bool anyOutside = simOutside;
    for (const auto room : touchedRooms) {
        if (rooms->IsOutside(room))
            anyOutside = true;
        else
            selectedCutawayRooms.insert(room);
    }
    if (anyOutside && !raiseHoveredWalls && cutawayTile && cutawayTile->first >= 0 && cutawayTile->second >= 0 &&
        cutawayTile->first < lotSize && cutawayTile->second < lotSize) {
        for (const auto& tile : CutawayRectangle(camera, cutawayTile->first, cutawayTile->second, lotSize))
            cutawayRectangleTiles.insert(tile);
    }
    Mask mask = CutawayMatrix(*rooms, camera, lotSize, selectedCutawayRooms, cutawayRectangleTiles, cutawayZoom,
                              [&](int x, int y) {
                                  return ElevationAt(heights, baseHeight, x + 0.5f, y + 0.5f) +
                                         (foundation != nullptr ? foundation->TileTopLift(x, y) : 0.0f);
                              });
    if (raiseHoveredWalls && cutawayTile && viewLevelWalls != nullptr)
        ApplyWallpaperCutawayRaise(mask, *viewLevelWalls, *rooms, camera, lotSize, cutawayTile->first, cutawayTile->second);
    return mask;
}

void SceneExporter::ApplyWallpaperCutawayRaise(Mask& mask, const LotArray& viewLevelWalls, const RoomMap& rooms,
                                               const LotCamera& camera, int lotSize, int wtX, int wtY) {
    if (static_cast<std::uint32_t>(wtX) >= static_cast<std::uint32_t>(lotSize) ||
        static_cast<std::uint32_t>(wtY) >= static_cast<std::uint32_t>(lotSize) ||
        static_cast<int>(mask.size()) < lotSize * lotSize)
        return;
    const auto U = [](int v) { return static_cast<std::uint32_t>(v); };
    const auto cp = camera.CameraPoint(wtX + 0.5f, wtY + 0.5f);
    const int u = static_cast<int>(std::floor(cp.X));
    const int v = static_cast<int>(std::floor(cp.Y));

    auto HasCardinalFace = [&](int cu, int cv, int face, int& sx, int& sy, int& nx, int& ny) {
        std::tie(sx, sy) = camera.SourceTile(cu, cv);
        std::tie(nx, ny) = face == 0 ? camera.SourceTile(cu - 1, cv) : camera.SourceTile(cu, cv - 1);
        if (U(sx) >= U(lotSize) || U(sy) >= U(lotSize) || U(nx) >= U(lotSize) || U(ny) >= U(lotSize)) return false;
        const auto owner = EdgeOwner(sx, sy, nx, ny);
        if (U(owner.X) >= U(viewLevelWalls.Rows()) || U(owner.Y) >= U(viewLevelWalls.Width())) return false;
        const auto cell = viewLevelWalls.Element(owner.X, owner.Y);
        if ((cell[0] & (owner.Side == 0 ? 1 : 2)) == 0) return false;
        const std::uint16_t storedStyle = owner.Side == 0 ? WallStyle0(cell) : WallStyle1(cell);
        return NormalizedWallStyle(storedStyle) == 1;
    };
    auto RaiseCardinalRun = [&](int face) {
        int baseX, baseY, ignoredA, ignoredB;
        if (!HasCardinalFace(u, v, face, baseX, baseY, ignoredA, ignoredB)) return;
        const std::uint16_t facingRoom = baseX < rooms.Width && baseY < rooms.Height ? rooms.RoomAt(baseX, baseY) : RoomMap::NoRoom;
        const int du = face == 1 ? 1 : 0;
        const int dv = face == 0 ? 1 : 0;
        for (int dir = -1; dir <= 1; dir += 2) {
            const int startStep = dir < 0 ? 0 : 1;
            for (int step = startStep; step < lotSize; step++) {
                const int cu = u + du * dir * step;
                const int cv = v + dv * dir * step;
                int sx, sy, nx, ny;
                if (!HasCardinalFace(cu, cv, face, sx, sy, nx, ny)) break;
                if (step > 0 && facingRoom != RoomMap::NoRoom &&
                    (sx >= rooms.Width || sy >= rooms.Height || rooms.RoomAt(sx, sy) != facingRoom))
                    break;
                mask[ny * lotSize + nx] = 0;
            }
        }
    };
    RaiseCardinalRun(0);
    RaiseCardinalRun(1);

    if (wtX < viewLevelWalls.Rows() && wtY < viewLevelWalls.Width()) {
        const auto diagCell = viewLevelWalls.Element(wtX, wtY);
        const int sourceDiag = diagCell[0] & 0x30;
        if ((sourceDiag == 0x10 || sourceDiag == 0x20) && NormalizedWallStyle(WallStyle1(diagCell)) == 1) {
            const int cameraDiag = camera.Orientation() % 2 == 0 ? sourceDiag : sourceDiag ^ 0x30;
            const int du = 1;
            const int dv = cameraDiag == 0x10 ? -1 : 1;
            for (int dir = -1; dir <= 1; dir += 2) {
                const int startStep = dir < 0 ? 0 : 1;
                for (int step = startStep; step < lotSize; step++) {
                    const int cu = u + du * dir * step;
                    const int cv = v + dv * dir * step;
                    const auto [sx, sy] = camera.SourceTile(cu, cv);
                    if (U(sx) >= U(lotSize) || U(sy) >= U(lotSize) || sx >= viewLevelWalls.Rows() || sy >= viewLevelWalls.Width())
                        break;
                    const auto cell = viewLevelWalls.Element(sx, sy);
                    if ((cell[0] & 0x30) != sourceDiag || NormalizedWallStyle(WallStyle1(cell)) != 1) break;
                    mask[sy * lotSize + sx] = 0;
                }
            }
        }
    }
}

}  // namespace SimsSimulation
