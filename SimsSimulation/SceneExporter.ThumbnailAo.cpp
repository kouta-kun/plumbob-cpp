// SceneExporter.ThumbnailAo.cs
#include <algorithm>
#include <cmath>

#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/World/LotRoofCoverage.hpp"
#include "SimsSimulation/EntityTransform.hpp"
#include "SimsSimulation/SceneExporter.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Formats;
using namespace SimsEngine::Simulation;
using SimsEngine::World::LotRoofCoverage;

namespace {

struct ThumbnailWallSeg {
    float Ax, Ay, Bx, By;
    bool FullWall;
};
struct ThumbnailObjFootprint {
    float MinX, MinY, MaxX, MaxY, Reach, Weight;
};

float PointToSegmentDist(float px, float py, float ax, float ay, float bx, float by) {
    const float vx = bx - ax;
    const float vy = by - ay;
    const float lenSq = vx * vx + vy * vy;
    const float t = lenSq > 1e-6f ? std::clamp(((px - ax) * vx + (py - ay) * vy) / lenSq, 0.0f, 1.0f) : 0.0f;
    const float dx = px - (ax + t * vx);
    const float dy = py - (ay + t * vy);
    return std::sqrt(dx * dx + dy * dy);
}

float PointToBoxDist(float px, float py, float minX, float minY, float maxX, float maxY) {
    const float dx = std::max(0.0f, std::max(minX - px, px - maxX));
    const float dy = std::max(0.0f, std::max(minY - py, py - maxY));
    return std::sqrt(dx * dx + dy * dy);
}

std::uint8_t RoundByte(float value) { return static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::nearbyint(value)), 0, 255)); }

}  // namespace

float SceneExporter::SmoothstepAo(float edge0, float edge1, float x) {
    const float t = std::clamp((x - edge0) / std::max(1e-5f, edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

std::vector<std::uint8_t> SceneExporter::ApplyWallSpriteAo(const std::vector<std::uint8_t>& src, int width, int height,
                                                           bool leftConcave, bool rightConcave) {
    std::vector<std::uint8_t> dst = src;
    constexpr float cornerReachTiles = 0.46f;
    for (int x = 0; x < width; x++) {
        int yBot = -1;
        for (int y = height - 1; y >= 0; y--) {
            if (src[static_cast<std::size_t>((y * width + x) * 4 + 3)] > 0) {
                yBot = y;
                break;
            }
        }
        if (yBot < 0) continue;

        float cornerOcc = 0.0f;
        if (leftConcave) {
            const float d = (static_cast<float>(x) + 0.5f) / 32.0f;
            if (d < cornerReachTiles) {
                const float t = 1.0f - d / cornerReachTiles;
                cornerOcc = std::max(cornerOcc, 0.27f * (0.55f * std::exp(-d / 0.11f) + 0.45f * t * t));
            }
        }
        if (rightConcave) {
            const float d = (static_cast<float>(width) - 0.5f - static_cast<float>(x)) / 32.0f;
            if (d < cornerReachTiles) {
                const float t = 1.0f - d / cornerReachTiles;
                cornerOcc = std::max(cornerOcc, 0.27f * (0.55f * std::exp(-d / 0.11f) + 0.45f * t * t));
            }
        }

        for (int y = 0; y <= yBot; y++) {
            const std::size_t off = static_cast<std::size_t>((y * width + x) * 4);
            if (dst[off + 3] == 0) continue;
            const float zUnits = static_cast<float>(yBot - y) / 40.0f;
            const float baseCrease = 0.22f * std::exp(-zUnits / 0.13f) * (1.0f - SmoothstepAo(0.26f, 0.56f, zUnits));
            const float vertLift = 0.94f + 0.06f * SmoothstepAo(0.0f, 1.8f, zUnits);
            const float factor = std::clamp(vertLift * (1.0f - baseCrease) * (1.0f - cornerOcc), 0.45f, 1.0f);
            dst[off] = RoundByte(static_cast<float>(dst[off]) * factor);
            dst[off + 1] = RoundByte(static_cast<float>(dst[off + 1]) * factor);
            dst[off + 2] = RoundByte(static_cast<float>(dst[off + 2]) * factor);
        }
    }
    return dst;
}

std::vector<std::uint8_t> SceneExporter::ApplyPropRootAo(const std::vector<std::uint8_t>& src, int width, int height) {
    std::vector<std::uint8_t> dst = src;
    int globalBot = -1;
    for (int y = height - 1; y >= 0; y--) {
        const int rowOff = y * width * 4;
        for (int x = 0; x < width; x++) {
            if (src[static_cast<std::size_t>(rowOff + x * 4 + 3)] > 16) {
                globalBot = y;
                break;
            }
        }
        if (globalBot >= 0) break;
    }
    if (globalBot < 0) return dst;

    const int minRow = std::max(0, globalBot - 18);
    for (int y = minRow; y <= globalBot; y++) {
        const float zUnits = static_cast<float>(globalBot - y) / 40.0f;
        const float rootOcc = 0.17f * std::exp(-zUnits / 0.11f) * (1.0f - SmoothstepAo(0.18f, 0.42f, zUnits));
        const float factor = 1.0f - rootOcc;
        const int rowOff = y * width * 4;
        for (int x = 0; x < width; x++) {
            const std::size_t off = static_cast<std::size_t>(rowOff + x * 4);
            if (dst[off + 3] == 0) continue;
            dst[off] = RoundByte(static_cast<float>(dst[off]) * factor);
            dst[off + 1] = RoundByte(static_cast<float>(dst[off + 1]) * factor);
            dst[off + 2] = RoundByte(static_cast<float>(dst[off + 2]) * factor);
        }
    }
    return dst;
}

void SceneExporter::EmitThumbnailAmbientOcclusion(const IffFile& lot, SimulationWorld& world,
                                                  const SimsEngine::Content::ObjectRegistry& registry, int lotSize, int viewLevel,
                                                  const LotCamera& camera, const std::vector<float>& heights, float baseHeight,
                                                  const std::function<bool(int, int)>& isInThumbnailLot,
                                                  const RoofCoverageByLevel* roofGrids,
                                                  const ShadowedObjectTiles& shadowedObjectTiles, std::vector<Texture>& textures,
                                                  FileMap& files, std::vector<SceneSprite>& sprites, std::vector<Mesh>& meshes,
                                                  MeshVertexList& meshVertices) {
    auto Elevation = [&](float x, float y) { return ElevationAt(heights, baseHeight, x, y); };

    std::vector<std::optional<LotArray>> wallArrays(static_cast<std::size_t>(viewLevel) + 1);
    std::vector<std::optional<std::vector<std::uint16_t>>> floorArrays(static_cast<std::size_t>(viewLevel) + 1);
    for (int lvl = 1; lvl <= viewLevel; lvl++) {
        wallArrays[static_cast<std::size_t>(lvl)] = ReadWalls(lot, lvl);
        floorArrays[static_cast<std::size_t>(lvl)] = ReadFloors(lot, lvl);
    }

    constexpr int Sub = 8;
    const int aoSize = lotSize * Sub;

    for (int floorLevel = 1; floorLevel <= viewLevel; floorLevel++) {
        const auto& floors = floorArrays[static_cast<std::size_t>(floorLevel)];
        const auto& walls = wallArrays[static_cast<std::size_t>(floorLevel)];
        if (floorLevel > 1 && !floors) continue;

        std::vector<std::vector<ThumbnailWallSeg>> cellSegs(static_cast<std::size_t>(lotSize) * lotSize);
        auto RegisterSeg = [&](float ax, float ay, float bx, float by, bool fullWall, float reach) {
            const int minTx = std::max(0, static_cast<int>(std::floor(std::min(ax, bx) - reach)));
            const int maxTx = std::min(lotSize - 1, static_cast<int>(std::floor(std::max(ax, bx) + reach)));
            const int minTy = std::max(0, static_cast<int>(std::floor(std::min(ay, by) - reach)));
            const int maxTy = std::min(lotSize - 1, static_cast<int>(std::floor(std::max(ay, by) + reach)));
            const ThumbnailWallSeg seg{ax, ay, bx, by, fullWall};
            for (int ty = minTy; ty <= maxTy; ty++)
                for (int tx = minTx; tx <= maxTx; tx++) cellSegs[static_cast<std::size_t>(ty * lotSize + tx)].push_back(seg);
        };

        if (walls) {
            for (int ty = 0; ty < std::min(lotSize, walls->Width()); ty++)
                for (int tx = 0; tx < std::min(lotSize, walls->Rows()); tx++) {
                    const auto cell = walls->Element(tx, ty);
                    const std::uint8_t flags = cell[0];
                    if (flags == 0) continue;

                    if ((flags & 1) != 0 && (isInThumbnailLot(tx, ty) || isInThumbnailLot(tx - 1, ty))) {
                        const bool full = NormalizedWallStyle(WallStyle0(cell)) == 1;
                        RegisterSeg(static_cast<float>(tx), static_cast<float>(ty), static_cast<float>(tx), static_cast<float>(ty + 1), full,
                                    full ? 0.90f : 0.52f);
                    }
                    if ((flags & 2) != 0 && (isInThumbnailLot(tx, ty) || isInThumbnailLot(tx, ty - 1))) {
                        const bool full = NormalizedWallStyle(WallStyle1(cell)) == 1;
                        RegisterSeg(static_cast<float>(tx), static_cast<float>(ty), static_cast<float>(tx + 1), static_cast<float>(ty), full,
                                    full ? 0.90f : 0.52f);
                    }
                    const int diag = flags & 0x30;
                    if (diag == 0x20 && isInThumbnailLot(tx, ty)) {
                        const std::uint16_t st = WallStyle1(cell);
                        const bool full = NormalizedWallStyle(st) == 1;
                        RegisterSeg(static_cast<float>(tx), static_cast<float>(ty), static_cast<float>(tx + 1), static_cast<float>(ty + 1), full,
                                    full ? 0.90f : 0.52f);
                    } else if (diag == 0x10 && isInThumbnailLot(tx, ty)) {
                        const std::uint16_t st = WallStyle1(cell);
                        const bool full = NormalizedWallStyle(st) == 1;
                        RegisterSeg(static_cast<float>(tx + 1), static_cast<float>(ty), static_cast<float>(tx), static_cast<float>(ty + 1), full,
                                    full ? 0.90f : 0.52f);
                    }
                }
        }

        std::vector<std::vector<ThumbnailObjFootprint>> cellObjs(static_cast<std::size_t>(lotSize) * lotSize);
        for (XObject* itemPtr : world.WalkOrder) {
            XObject& item = *itemPtr;
            if (dynamic_cast<XPerson*>(&item) != nullptr || item[ObjectData::Hidden] != 0 || item.Position.Height != floorLevel) continue;
            if (IsHierarchyContained(&item)) continue;
            const int tx = item.Position.X >> 4;
            const int ty = item.Position.Y >> 4;
            if (!isInThumbnailLot(tx, ty)) continue;

            if (world.OffLotTransit.IsApproachingVehicleMember(item.Id)) continue;
            if (item.Definition[static_cast<std::size_t>(ObjdField::SubIndex)] < 0 &&
                item.Definition[static_cast<std::size_t>(ObjdField::MasterId)] != 0)
                continue;

            const std::uint32_t guid = static_cast<std::uint32_t>(item.TypeRecord ? item.TypeRecord->Key : 0);
            const auto entry = registry.Find(guid);
            const std::uint16_t buildType = entry ? (*entry).Definition[ObjdField::BuildModeType]
                                                  : static_cast<std::uint16_t>(item.Definition[static_cast<std::size_t>(ObjdField::BuildModeType)]);
            const std::uint16_t wallStyle = entry ? (*entry).Definition[ObjdField::WallStyle]
                                                  : static_cast<std::uint16_t>(item.Definition[static_cast<std::size_t>(ObjdField::WallStyle)]);
            const std::uint16_t objType = entry ? (*entry).Definition[ObjdField::Type]
                                                : static_cast<std::uint16_t>(item.Definition[static_cast<std::size_t>(ObjdField::Type)]);
            if (buildType == 1 || buildType == 2 || buildType == 7 || wallStyle != 0 || objType == 2 || objType == 8 || objType == 9 ||
                SceneLighting::IsWindow(item))
                continue;
            if (item[ObjectData::WallPlacementFlags] != 0) continue;

            const float cx = (static_cast<float>(item.Position.X) + 0.5f) / 16.0f;
            const float cy = (static_cast<float>(item.Position.Y) + 0.5f) / 16.0f;
            const bool hasSprShadow = shadowedObjectTiles.Contains({floorLevel, tx, ty});
            const bool isFoliage = buildType == 4;
            const float half = isFoliage ? 0.26f : 0.30f;
            const float reach = hasSprShadow ? 0.68f : (isFoliage ? 0.60f : 0.54f);
            const float weight = hasSprShadow ? 0.17f : (isFoliage ? 0.35f : 0.31f);

            const ThumbnailObjFootprint fp{cx - half, cy - half, cx + half, cy + half, reach, weight};
            const int minOx = std::max(0, static_cast<int>(std::floor(fp.MinX - reach)));
            const int maxOx = std::min(lotSize - 1, static_cast<int>(std::floor(fp.MaxX + reach)));
            const int minOy = std::max(0, static_cast<int>(std::floor(fp.MinY - reach)));
            const int maxOy = std::min(lotSize - 1, static_cast<int>(std::floor(fp.MaxY + reach)));
            for (int oy = minOy; oy <= maxOy; oy++)
                for (int ox = minOx; ox <= maxOx; ox++) cellObjs[static_cast<std::size_t>(oy * lotSize + ox)].push_back(fp);
        }

        std::vector<std::uint8_t> aoRgba(static_cast<std::size_t>(aoSize) * aoSize * 4);
        std::vector<std::uint8_t> tileHasAo(static_cast<std::size_t>(lotSize) * lotSize);
        bool anyLevelAo = false;

        for (int ty = 0; ty < lotSize; ty++)
            for (int tx = 0; tx < lotSize; tx++) {
                if (!isInThumbnailLot(tx, ty)) continue;
                if (floors) {
                    const std::uint16_t pat = (*floors)[static_cast<std::size_t>(tx * Size + ty)];
                    if (pat == 65535) continue;
                    if (floorLevel > 1 && !HasFloorArtwork(pat)) continue;
                }

                const auto& segList = cellSegs[static_cast<std::size_t>(ty * lotSize + tx)];
                const auto& objList = cellObjs[static_cast<std::size_t>(ty * lotSize + tx)];
                if (segList.empty() && objList.empty()) continue;

                const bool featherLeft = floorLevel == 1 && !isInThumbnailLot(tx - 1, ty);
                const bool featherRight = floorLevel == 1 && !isInThumbnailLot(tx + 1, ty);
                const bool featherTop = floorLevel == 1 && !isInThumbnailLot(tx, ty - 1);
                const bool featherBottom = floorLevel == 1 && !isInThumbnailLot(tx, ty + 1);

                bool tileNonZero = false;
                for (int sy = 0; sy < Sub; sy++) {
                    const int gy = ty * Sub + sy;
                    const float wy = (static_cast<float>(gy) + 0.5f) / Sub;
                    const float localV = (static_cast<float>(sy) + 0.5f) / Sub;
                    float edgeFadeY = 1.0f;
                    if (featherTop && localV < 0.30f) edgeFadeY *= SmoothstepAo(0.0f, 0.30f, localV);
                    if (featherBottom && localV > 0.70f) edgeFadeY *= SmoothstepAo(0.0f, 0.30f, 1.0f - localV);

                    for (int sx = 0; sx < Sub; sx++) {
                        const int gx = tx * Sub + sx;
                        const float wx = (static_cast<float>(gx) + 0.5f) / Sub;
                        const float localU = (static_cast<float>(sx) + 0.5f) / Sub;
                        float edgeFade = edgeFadeY;
                        if (featherLeft && localU < 0.30f) edgeFade *= SmoothstepAo(0.0f, 0.30f, localU);
                        if (featherRight && localU > 0.70f) edgeFade *= SmoothstepAo(0.0f, 0.30f, 1.0f - localU);
                        if (edgeFade <= 0.005f) continue;

                        float rem = 1.0f;
                        for (const auto& seg : segList) {
                            const float reach = seg.FullWall ? 0.86f : 0.48f;
                            const float dist = PointToSegmentDist(wx, wy, seg.Ax, seg.Ay, seg.Bx, seg.By);
                            if (dist >= reach) continue;
                            const float t = 1.0f - dist / reach;
                            const float decay = seg.FullWall ? 0.16f : 0.11f;
                            const float term = 0.54f * std::exp(-dist / decay) * (1.0f - SmoothstepAo(reach * 0.50f, reach, dist)) + 0.46f * t * t;
                            const float weight = seg.FullWall ? 0.43f : 0.26f;
                            rem *= 1.0f - std::clamp(weight * term, 0.0f, 0.56f);
                        }
                        for (const auto& fp : objList) {
                            const float dist = PointToBoxDist(wx, wy, fp.MinX, fp.MinY, fp.MaxX, fp.MaxY);
                            if (dist >= fp.Reach) continue;
                            const float t = 1.0f - dist / fp.Reach;
                            const float term = 0.52f * std::exp(-dist / 0.17f) + 0.48f * t * t;
                            rem *= 1.0f - std::clamp(fp.Weight * term, 0.0f, 0.44f);
                        }

                        const float ao = std::clamp((1.0f - rem) * edgeFade, 0.0f, 0.60f);
                        const std::uint8_t alpha = static_cast<std::uint8_t>(std::nearbyint(ao * 255.0f));
                        if (alpha < 2) continue;

                        aoRgba[static_cast<std::size_t>((gy * aoSize + gx) * 4 + 3)] = alpha;
                        tileNonZero = true;
                    }
                }

                if (tileNonZero) {
                    tileHasAo[static_cast<std::size_t>(ty * lotSize + tx)] = 1;
                    anyLevelAo = true;
                }
            }

        if (anyLevelAo) {
            const std::string aoTexName = "thumb-ground-ao-l" + std::to_string(floorLevel) + ".rgba";
            files.Set(aoTexName, std::make_shared<const std::vector<std::uint8_t>>(std::move(aoRgba)));
            const int aoTexIndex = static_cast<int>(textures.size());
            textures.push_back(Texture{aoTexName, aoSize, aoSize, "rgba"});

            const float levelOffset = static_cast<float>(floorLevel - 1) * EntityTransform::StoryHeight * 40.0f;
            std::vector<Vertex> quadVertices;
            quadVertices.reserve(256);
            const float invLot = 1.0f / static_cast<float>(lotSize);

            auto GroundCorner = [&](int cx, int cy) {
                const float elev = Elevation(static_cast<float>(cx), static_cast<float>(cy)) + levelOffset;
                const auto pt = camera.Project(static_cast<float>(cx), static_cast<float>(cy), elev);
                return Vertex{pt.X, pt.Y, 1.0f, static_cast<float>(cx) * invLot, static_cast<float>(cy) * invLot, 0.0f, 1.0f, 0.0f};
            };

            for (int ty = 0; ty < lotSize; ty++)
                for (int tx = 0; tx < lotSize; tx++) {
                    if (!tileHasAo[static_cast<std::size_t>(ty * lotSize + tx)]) continue;
                    const Vertex v00 = GroundCorner(tx, ty);
                    const Vertex v10 = GroundCorner(tx + 1, ty);
                    const Vertex v11 = GroundCorner(tx + 1, ty + 1);
                    const Vertex v01 = GroundCorner(tx, ty + 1);
                    quadVertices.push_back(v00);
                    quadVertices.push_back(v10);
                    quadVertices.push_back(v11);
                    quadVertices.push_back(v11);
                    quadVertices.push_back(v01);
                    quadVertices.push_back(v00);
                    meshVertices.emplace_back(v00, tx, ty);
                    meshVertices.emplace_back(v10, tx, ty);
                    meshVertices.emplace_back(v11, tx, ty);
                    meshVertices.emplace_back(v01, tx, ty);
                }

            if (!quadVertices.empty()) {
                Mesh mesh;
                mesh.Texture = aoTexIndex;
                mesh.ObjectID = 0;
                mesh.Depth = 100.0f;
                mesh.Vertices = std::move(quadVertices);
                mesh.Level = floorLevel;
                mesh.Room = std::nullopt;
                mesh.Unlit = true;
                mesh.Layer = 0;
                meshes.push_back(std::move(mesh));
            }
        }
    }

    if (roofGrids != nullptr && roofGrids->Count() > 0) {
        int eaveTexIndex = -1;
        auto EnsureEaveGradientTexture = [&]() -> int {
            if (eaveTexIndex >= 0) return eaveTexIndex;
            constexpr int ew = 4;
            constexpr int eh = 32;
            std::vector<std::uint8_t> grad(static_cast<std::size_t>(ew) * eh * 4);
            for (int y = 0; y < eh; y++) {
                const float t = static_cast<float>(y) / static_cast<float>(eh - 1);
                const float effT = std::max(0.0f, (t - 0.28f) / 0.72f);
                const float occ = 0.34f * std::exp(-effT / 0.42f) * (1.0f - SmoothstepAo(0.35f, 1.0f, effT));
                const std::uint8_t a = RoundByte(occ * 255.0f);
                for (int x = 0; x < ew; x++) grad[static_cast<std::size_t>((y * ew + x) * 4 + 3)] = a;
            }
            const std::string eaveName = "thumb-eave-ao.rgba";
            files.Set(eaveName, std::make_shared<const std::vector<std::uint8_t>>(std::move(grad)));
            eaveTexIndex = static_cast<int>(textures.size());
            textures.push_back(Texture{eaveName, ew, eh, "rgba"});
            return eaveTexIndex;
        };

        const RoofSurface eaveMaterial{"edge", 0, 0.0f, "thumb-eave-ao"};
        for (int lvl = 1; lvl <= viewLevel; lvl++) {
            const auto& walls = wallArrays[static_cast<std::size_t>(lvl)];
            std::shared_ptr<const LotRoofCoverage> rGridPtr;
            if (!walls || !roofGrids->TryGetValue(lvl, rGridPtr)) continue;
            const LotRoofCoverage& rGrid = *rGridPtr;
            const std::optional<LotArray>* upperWalls = lvl < viewLevel ? &wallArrays[static_cast<std::size_t>(lvl) + 1] : nullptr;
            std::vector<Vertex> eaveVerts;

            auto CellRoofed = [&](int r, int c) {
                return static_cast<std::uint32_t>(r) < static_cast<std::uint32_t>(rGrid.Size()) &&
                       static_cast<std::uint32_t>(c) < static_cast<std::uint32_t>(rGrid.Size()) && rGrid.Has(r, c);
            };

            auto EmitEaveStrip = [&](float x0, float y0, float x1, float y1, int tileX, int tileY) {
                constexpr float stripDrop = 0.72f;
                const float baseZ0 = Elevation(x0, y0) / 40.0f + static_cast<float>(lvl) * EntityTransform::StoryHeight;
                const float baseZ1 = Elevation(x1, y1) / 40.0f + static_cast<float>(lvl) * EntityTransform::StoryHeight;

                auto MakeEaveVertex = [&](float wx, float wy, float wz, float u, float v) {
                    const auto pt = camera.Project(wx, wy, wz * 40.0f);
                    const float d = std::max(0.001f, camera.Depth(wx, wy, wz) - 0.0011f);
                    return Vertex{pt.X, pt.Y, d, u, v, 0.0f, 1.0f, 0.0f};
                };

                constexpr float vTop = 0.5f / 32.0f;
                constexpr float vBot = 31.5f / 32.0f;
                const Vertex tl = MakeEaveVertex(x0, y0, baseZ0, 0.25f, vTop);
                const Vertex tr = MakeEaveVertex(x1, y1, baseZ1, 0.75f, vTop);
                const Vertex br = MakeEaveVertex(x1, y1, baseZ1 - stripDrop, 0.75f, vBot);
                const Vertex bl = MakeEaveVertex(x0, y0, baseZ0 - stripDrop, 0.25f, vBot);
                eaveVerts.push_back(tl);
                eaveVerts.push_back(tr);
                eaveVerts.push_back(br);
                eaveVerts.push_back(br);
                eaveVerts.push_back(bl);
                eaveVerts.push_back(tl);
                meshVertices.emplace_back(tl, tileX, tileY);
                meshVertices.emplace_back(tr, tileX, tileY);
                meshVertices.emplace_back(br, tileX, tileY);
                meshVertices.emplace_back(bl, tileX, tileY);
            };

            auto UpperCell = [&](int tx, int ty) -> Base::ByteSpan {
                if (upperWalls == nullptr || !upperWalls->has_value() || tx >= (*upperWalls)->Rows() || ty >= (*upperWalls)->Width())
                    return {};
                return (*upperWalls)->Element(tx, ty);
            };

            for (int ty = 0; ty < std::min(lotSize, walls->Width()); ty++)
                for (int tx = 0; tx < std::min(lotSize, walls->Rows()); tx++) {
                    const auto cell = walls->Element(tx, ty);
                    const std::uint8_t flags = cell[0];
                    if (flags == 0) continue;

                    if ((flags & 1) != 0 && NormalizedWallStyle(WallStyle0(cell)) == 1 &&
                        (isInThumbnailLot(tx, ty) || isInThumbnailLot(tx - 1, ty))) {
                        const auto up = UpperCell(tx, ty);
                        const bool upperCovered = !up.empty() && (up[0] & 1) != 0 && NormalizedWallStyle(WallStyle0(up)) == 1;
                        const bool roofCoversEdge = (CellRoofed(2 * ty, 2 * tx - 1) && CellRoofed(2 * ty + 1, 2 * tx - 1)) ||
                                                    (CellRoofed(2 * ty, 2 * tx) && CellRoofed(2 * ty + 1, 2 * tx));
                        if (!upperCovered && roofCoversEdge)
                            EmitEaveStrip(static_cast<float>(tx), static_cast<float>(ty + 1), static_cast<float>(tx), static_cast<float>(ty), tx, ty);
                    }

                    if ((flags & 2) != 0 && NormalizedWallStyle(WallStyle1(cell)) == 1 &&
                        (isInThumbnailLot(tx, ty) || isInThumbnailLot(tx, ty - 1))) {
                        const auto up = UpperCell(tx, ty);
                        const bool upperCovered = !up.empty() && (up[0] & 2) != 0 && NormalizedWallStyle(WallStyle1(up)) == 1;
                        const bool roofCoversEdge = (CellRoofed(2 * ty - 1, 2 * tx) && CellRoofed(2 * ty - 1, 2 * tx + 1)) ||
                                                    (CellRoofed(2 * ty, 2 * tx) && CellRoofed(2 * ty, 2 * tx + 1));
                        if (!upperCovered && roofCoversEdge)
                            EmitEaveStrip(static_cast<float>(tx), static_cast<float>(ty), static_cast<float>(tx + 1), static_cast<float>(ty), tx, ty);
                    }

                    if ((flags & 0x30) == 0x10 && NormalizedWallStyle(WallStyle1(cell)) == 1 && isInThumbnailLot(tx, ty) &&
                        CellRoofed(2 * ty, 2 * tx)) {
                        const auto up = UpperCell(tx, ty);
                        const bool upperCovered = !up.empty() && (up[0] & 0x30) == 0x10;
                        if (!upperCovered)
                            EmitEaveStrip(static_cast<float>(tx), static_cast<float>(ty + 1), static_cast<float>(tx + 1), static_cast<float>(ty), tx, ty);
                    }
                }

            if (!eaveVerts.empty()) {
                const int texIdx = EnsureEaveGradientTexture();
                Mesh mesh;
                mesh.Texture = texIdx;
                mesh.ObjectID = 0;
                mesh.Depth = -1.0f;
                mesh.Vertices = std::move(eaveVerts);
                mesh.Level = lvl;
                mesh.Room = std::nullopt;
                mesh.Unlit = false;
                mesh.Layer = 2;
                mesh.Roof = eaveMaterial;
                meshes.push_back(std::move(mesh));
            }
        }
    }

    Base::Dictionary<std::tuple<int, bool, bool>, int, TupleHash> shadedWallCache;
    Base::Dictionary<int, int> shadedPropCache;

    auto HasStructuralSeg = [&](const std::optional<LotArray>& wArr, int wx, int wy, int bit) {
        if (!wArr || static_cast<std::uint32_t>(wx) >= static_cast<std::uint32_t>(wArr->Rows()) ||
            static_cast<std::uint32_t>(wy) >= static_cast<std::uint32_t>(wArr->Width()))
            return false;
        const auto c = wArr->Element(wx, wy);
        if ((c[0] & bit) == 0) return false;
        const std::uint16_t st = bit == 1 ? WallStyle0(c) : WallStyle1(c);
        return NormalizedWallStyle(st) == 1;
    };

    for (std::size_t sIdx = 0; sIdx < sprites.size(); sIdx++) {
        const SceneSprite sp = sprites[sIdx];
        if (sp.Wall) {
            const WallSide& wall = *sp.Wall;
            static const std::optional<LotArray> none;
            const std::optional<LotArray>& wArr =
                wall.Level >= 1 && wall.Level <= viewLevel ? wallArrays[static_cast<std::size_t>(wall.Level)] : none;
            bool leftConcave = false;
            bool rightConcave = false;
            if (!wall.Edge && wArr) {
                if (wall.Direction == 0) {
                    rightConcave = HasStructuralSeg(wArr, wall.X, wall.Y, 2);
                    leftConcave = HasStructuralSeg(wArr, wall.X, wall.Y + 1, 2);
                } else if (wall.Direction == 1) {
                    leftConcave = HasStructuralSeg(wArr, wall.X, wall.Y, 1);
                    rightConcave = HasStructuralSeg(wArr, wall.X + 1, wall.Y, 1);
                }
            }

            const std::tuple<int, bool, bool> key{sp.Texture, leftConcave, rightConcave};
            int shadedTex = 0;
            if (!shadedWallCache.TryGetValue(key, shadedTex)) {
                const Texture srcMeta = textures[static_cast<std::size_t>(sp.Texture)];
                const ByteArray srcBytes = files.At(srcMeta.File);
                if (srcMeta.Encoding == "rgba" && static_cast<int>(srcBytes->size()) == srcMeta.Width * srcMeta.Height * 4) {
                    auto dst = ApplyWallSpriteAo(*srcBytes, srcMeta.Width, srcMeta.Height, leftConcave, rightConcave);
                    const std::string shadedName = "thumb-wall-ao-" + std::to_string(sp.Texture) + "-" + (leftConcave ? "1" : "0") +
                                                   (rightConcave ? "1" : "0") + ".rgba";
                    files.Set(shadedName, std::make_shared<const std::vector<std::uint8_t>>(std::move(dst)));
                    shadedTex = static_cast<int>(textures.size());
                    textures.push_back(Texture{shadedName, srcMeta.Width, srcMeta.Height, "rgba"});
                } else {
                    shadedTex = sp.Texture;
                }
                shadedWallCache.Set(key, shadedTex);
            }
            if (shadedTex != sp.Texture) {
                SceneSprite replaced = sp;
                replaced.Texture = shadedTex;
                sprites[sIdx] = std::move(replaced);
            }
        } else if (sp.ObjectID > 0 && sp.Room && static_cast<float>(sp.Height) >= 22.0f && sp.DepthTexture) {
            int shadedPropTex = 0;
            if (!shadedPropCache.TryGetValue(sp.Texture, shadedPropTex)) {
                const Texture srcMeta = textures[static_cast<std::size_t>(sp.Texture)];
                const ByteArray srcBytes = files.At(srcMeta.File);
                if (srcMeta.Encoding == "rgba" && static_cast<int>(srcBytes->size()) == srcMeta.Width * srcMeta.Height * 4) {
                    auto dst = ApplyPropRootAo(*srcBytes, srcMeta.Width, srcMeta.Height);
                    const std::string shadedName = "thumb-prop-ao-" + std::to_string(sp.Texture) + ".rgba";
                    files.Set(shadedName, std::make_shared<const std::vector<std::uint8_t>>(std::move(dst)));
                    shadedPropTex = static_cast<int>(textures.size());
                    textures.push_back(Texture{shadedName, srcMeta.Width, srcMeta.Height, "rgba"});
                } else {
                    shadedPropTex = sp.Texture;
                }
                shadedPropCache.Set(sp.Texture, shadedPropTex);
            }
            if (shadedPropTex != sp.Texture) {
                SceneSprite replaced = sp;
                replaced.Texture = shadedPropTex;
                sprites[sIdx] = std::move(replaced);
            }
        }
    }
}

}  // namespace SimsSimulation
