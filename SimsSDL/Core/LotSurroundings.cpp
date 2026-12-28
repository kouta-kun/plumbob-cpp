#include "SimsSDL/Core/LotSurroundings.hpp"

#include <algorithm>
#include <bit>
#include <array>
#include <cctype>
#include <cmath>
#include <initializer_list>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>

namespace SimsSDL {

namespace {

using Base::Vector2;
using Mesh = LotScene::Mesh;
using Sprite = LotScene::Sprite;
using Coord = std::pair<int, int>;

constexpr float Pi = 3.14159265f;

struct Rgb {
    std::uint8_t R, G, B;
};

constexpr std::array<Rgb, 8> LightGreen{{{0x50, 0x74, 0x3b}, {0x50, 0x74, 0x3b}, {0x50, 0x74, 0x3b}, {0xe6, 0xf0, 0xff},
                                         {0x50, 0x74, 0x3b}, {0x50, 0x5c, 0x48}, {0x90, 0x7a, 0x38}, {0xe6, 0xf0, 0xff}}};
constexpr std::array<Rgb, 8> LightBrown{{{0x9d, 0x75, 0x41}, {0xdc, 0xd2, 0xaa}, {0x9d, 0x75, 0x41}, {0x9d, 0x75, 0x41},
                                         {0x9d, 0x75, 0x41}, {0x5a, 0x48, 0x2b}, {0x75, 0x4b, 0x28}, {0x14, 0x14, 0x8c}}};
constexpr std::array<Rgb, 8> DarkGreen{{{0x0e, 0x35, 0x08}, {0x0e, 0x35, 0x08}, {0x0e, 0x35, 0x08}, {0xa1, 0xb4, 0xd2},
                                        {0x0e, 0x35, 0x08}, {0x0e, 0x18, 0x0a}, {0x68, 0x3c, 0x20}, {0xa1, 0xb4, 0xd2}}};
constexpr std::array<Rgb, 8> DarkBrown{{{0x51, 0x3c, 0x12}, {0xbd, 0xb3, 0x8b}, {0x51, 0x3c, 0x12}, {0x51, 0x3c, 0x12},
                                        {0x51, 0x3c, 0x12}, {0x47, 0x46, 0x0f}, {0x3a, 0x26, 0x0e}, {0x14, 0x14, 0x8c}}};

int ResolveTerrainType(int house) {
    if (house == 28 || house == 29 || house == 46 || house == 47 || house == 48) return 1;
    if (house >= 40 && house <= 42) return 3;
    if (house >= 90 && house <= 94) return 5;
    if (house == 95 || house == 96) return 6;
    return house == 99 ? 7 : 0;
}

float SmoothStep(float edge0, float edge1, float x) {
    if (edge1 <= edge0) return x >= edge1 ? 1.0f : 0.0f;
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// MathF.Round rounds halves to even, as nearbyint does.
int RoundToInt(float value) { return static_cast<int>(std::nearbyint(value)); }

std::uint8_t ByteOf(float value) { return static_cast<std::uint8_t>(std::clamp(RoundToInt(value), 0, 255)); }

Rgb LerpColor(Rgb a, Rgb b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return {ByteOf(a.R + (b.R - a.R) * t), ByteOf(a.G + (b.G - a.G) * t), ByteOf(a.B + (b.B - a.B) * t)};
}

// A dictionary that is walked in the order its keys were added.
template <class K, class V>
struct Ordered {
    std::vector<std::pair<K, V>> Items;
    std::map<K, std::size_t> Index;

    V& operator[](const K& key) {
        const auto [entry, added] = Index.try_emplace(key, Items.size());
        if (added) Items.emplace_back(key, V{});
        return Items[entry->second].second;
    }
    const V* Find(const K& key) const {
        const auto found = Index.find(key);
        return found == Index.end() ? nullptr : &Items[found->second].second;
    }
    bool Contains(const K& key) const { return Index.count(key) != 0; }
};

int FloorDiv(int a, int b) { return static_cast<int>(std::floor(static_cast<double>(a) / b)); }

// ---- flora

struct Proto {
    const std::vector<Sprite>* Sprites;
    std::uint32_t Guid;
    std::string Name;
    int Order;
};

std::string Lower(std::string text) {
    for (auto& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

bool ContainsAny(const std::string& lower, std::initializer_list<const char*> words) {
    return std::any_of(words.begin(), words.end(),
                       [&](const char* word) { return lower.find(word) != std::string::npos; });
}

bool ClassifyAsShrub(std::uint32_t guid, const std::string& name, float spanY) {
    const auto lower = Lower(name);
    if (ContainsAny(lower, {"shrub", "bush", "fern", "tumbleweed"})) return true;
    if (ContainsAny(lower, {"tree", "palm", "cactus", "birch", "pine", "willow", "sycamore", "poplar"})) return false;
    return guid == 0 && name.empty() && spanY < 80.0f;
}

bool IsSubCanopyTree(std::uint32_t guid, const std::string& name) {
    for (const std::uint32_t known : {0x09D8DCECu, 0x2B83B971u, 0x440087F3u, 0x3484C1F7u, 0x678F09FFu, 0x9DA7B210u,
                                      0xC99AC74Eu, 0x99400B4Au, 0xD9BD21CDu})
        if (guid == known) return true;
    return ContainsAny(Lower(name), {"mulberry", "apple", "prune", "myrtle", "orange", "beverly", "poplar", "barrel",
                                     "cherry", "small"});
}

int EcologicalStandGroup(const std::string& name) {
    const auto lower = Lower(name);
    if (ContainsAny(lower, {"pine", "fir", "spruce", "cypress", "cedar", "palm", "cactus"})) return 0;
    return ContainsAny(lower, {"birch", "poplar", "sycamore", "spellbound"}) ? 1 : 2;
}

bool CompareTreeProto(const Proto& a, const Proto& b) {
    return std::make_tuple(EcologicalStandGroup(a.Name), a.Guid, a.Order) <
           std::make_tuple(EcologicalStandGroup(b.Name), b.Guid, b.Order);
}

std::uint32_t Hash2D(int ix, int iy, std::uint32_t seed) {
    std::uint32_t h = static_cast<std::uint32_t>(ix) * 0x27D4EB2Du ^ static_cast<std::uint32_t>(iy) * 0x165667B1u ^
                      seed * 0x9E3779B9u;
    h ^= h >> 15;
    h *= 0x85EBCA6Bu;
    h ^= h >> 13;
    h *= 0xC2B2AE35u;
    h ^= h >> 16;
    return h;
}

float QuinticFade(float t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); }

float GradDot(std::uint32_t hash, float dx, float dy) {
    switch (hash % 12u) {
        case 0: return dx;
        case 1: return -dx;
        case 2: return dy;
        case 3: return -dy;
        case 4: return 0.70710678f * (dx + dy);
        case 5: return 0.70710678f * (-dx + dy);
        case 6: return 0.70710678f * (dx - dy);
        case 7: return 0.70710678f * (-dx - dy);
        case 8: return 0.92387953f * dx + 0.38268343f * dy;
        case 9: return -0.92387953f * dx + 0.38268343f * dy;
        case 10: return 0.38268343f * dx - 0.92387953f * dy;
        default: return -0.38268343f * dx - 0.92387953f * dy;
    }
}

float GradNoise2D(float x, float y, std::uint32_t seed) {
    const int ix = static_cast<int>(std::floor(x));
    const int iy = static_cast<int>(std::floor(y));
    const float fx = x - static_cast<float>(ix);
    const float fy = y - static_cast<float>(iy);
    const float u = QuinticFade(fx);
    const float v = QuinticFade(fy);
    const float n00 = GradDot(Hash2D(ix, iy, seed), fx, fy);
    const float n10 = GradDot(Hash2D(ix + 1, iy, seed), fx - 1.0f, fy);
    const float n01 = GradDot(Hash2D(ix, iy + 1, seed), fx, fy - 1.0f);
    const float n11 = GradDot(Hash2D(ix + 1, iy + 1, seed), fx - 1.0f, fy - 1.0f);
    const float nx0 = n00 + (n10 - n00) * u;
    const float nx1 = n01 + (n11 - n01) * u;
    return nx0 + (nx1 - nx0) * v;
}

float Fbm2D(float x, float y, std::uint32_t seed, int octaves) {
    float value = 0.0f, amp = 0.5f, norm = 0.0f, freq = 1.0f;
    for (int i = 0; i < octaves; i++) {
        value += amp * GradNoise2D(x * freq, y * freq, seed + static_cast<std::uint32_t>(i) * 0x9E3779B9u);
        norm += amp;
        freq *= 2.03f;
        amp *= 0.5f;
    }
    return value / norm;
}

float SampleArraySmooth(const std::vector<float>& arr, int minIdx, int maxIdx, int center, float radius) {
    const auto at = [&](int i) { return arr[static_cast<std::size_t>(std::clamp(i, minIdx, maxIdx))]; };
    if (radius <= 0.001f) return at(center);
    const int span = static_cast<int>(std::ceil(radius));
    float sum = 0.0f, weightSum = 0.0f;
    for (int k = -span; k <= span; k++) {
        const float w = std::max(0.0f, radius + 1.0f - static_cast<float>(std::abs(k)));
        sum += at(center + k) * w;
        weightSum += w;
    }
    return sum / weightSum;
}

}  // namespace

std::uint64_t LotSurroundings::Inputs(const LotScene& scene) {
    std::uint64_t hash = 14695981039346656037ull;  // FNV-1a, a word at a time
    const auto add = [&](std::uint32_t value) { hash = (hash ^ value) * 1099511628211ull; };
    const auto real = [&](float value) { add(std::bit_cast<std::uint32_t>(value)); };
    add(static_cast<std::uint32_t>(scene.LotWidth.value_or(0)));
    add(static_cast<std::uint32_t>(scene.LotHeight.value_or(0)));
    add(static_cast<std::uint32_t>(scene.House));
    real(scene.OriginX.value_or(0));
    real(scene.OriginY.value_or(0));
    add(static_cast<std::uint32_t>(scene.Camera()));
    add(static_cast<std::uint32_t>(scene.CameraOrientation.value_or(0)));
    add(scene.TerrainHeights ? static_cast<std::uint32_t>(scene.TerrainHeights->size()) + 1 : 0);
    const std::size_t vertices = scene.HasTerrain() ? scene.TerrainCount() : 0;
    add(static_cast<std::uint32_t>(vertices));
    for (std::size_t i = 0; i < vertices; i++) {
        const auto v = scene.TerrainAt(i);
        real(v.X);
        real(v.Y);
        add(v.R | v.G << 8 | v.B << 16);
        add(static_cast<std::uint32_t>(v.DR.value_or(0) | v.DG.value_or(0) << 8 | v.DB.value_or(0) << 16) ^
            static_cast<std::uint32_t>(v.Grass.value_or(127)) << 24);
    }
    if (scene.Meshes)
        for (const auto& mesh : *scene.Meshes) {
            if (mesh.Level.value_or(1) != 1 || !mesh.Floor || mesh.Floor->Half != 0) continue;
            const auto pattern = mesh.Floor->Pattern;
            if (pattern < 9 || (pattern > 12 && pattern < 256)) continue;
            add(static_cast<std::uint32_t>(mesh.Floor->X));
            add(static_cast<std::uint32_t>(mesh.Floor->Y));
            add(pattern);
        }
    if (scene.Scenery)
        for (const auto& group : *scene.Scenery) {
            add(static_cast<std::uint32_t>(group.size()));
            for (const auto& sprite : group) {
                real(sprite.X);
                real(sprite.Y);
                add(static_cast<std::uint32_t>(sprite.Texture));
            }
        }
    if (scene.SceneryTypes)
        for (const auto& type : *scene.SceneryTypes) add(type.Guid);
    return hash;
}

LotSurroundings::LotSurroundings(const LotScene& scene, int margin) {
    const auto vertexCount = scene.TerrainCount();
    if (!scene.LotWidth || !scene.LotHeight || *scene.LotWidth <= 2 || *scene.LotHeight <= 2 || !scene.HasTerrain() ||
        vertexCount != static_cast<std::size_t>(*scene.LotWidth) * static_cast<std::size_t>(*scene.LotHeight) * 6 ||
        !scene.OriginX || !scene.OriginY)
        return;

    const int width = *scene.LotWidth, height = *scene.LotHeight;
    const float originX = *scene.OriginX, originY = *scene.OriginY;
    const LotCamera camera = scene.Camera();
    const Vector2 size{static_cast<float>(width), static_cast<float>(height)};
    const auto projected = [&](float x, float y) { return ProjectedPoint(camera, {x, y}, size); };
    const auto cameraPoint = [&](float x, float y) { return CameraPoint(camera, {x, y}, size); };
    const int clampedMargin = std::max(4, margin);
    const int terrainType = ResolveTerrainType(scene.House);
    const bool hasRealHeights =
        scene.TerrainHeights && scene.TerrainHeights->size() == static_cast<std::size_t>(width) * height;

    const auto lotVertexAt = [&](int ix, int iy) -> LotScene::TerrainVertex {
        ix = std::clamp(ix, 1, width - 1);
        iy = std::clamp(iy, 1, height - 1);
        const int tx = std::min(width - 2, ix);
        const int ty = std::min(height - 2, iy);
        const int corner = iy > ty ? (ix > tx ? 2 : 4) : (ix > tx ? 1 : 0);
        return scene.TerrainAt(static_cast<std::size_t>((ty * width + tx) * 6 + corner));
    };
    const auto lotElevAt = [&](int ix, int iy) {
        ix = std::clamp(ix, 1, width - 1);
        iy = std::clamp(iy, 1, height - 1);
        return projected(static_cast<float>(ix), static_cast<float>(iy)).Y - originY - lotVertexAt(ix, iy).Y;
    };
    const auto grassAt = [&](int ix, int iy) { return static_cast<float>(lotVertexAt(ix, iy).Grass.value_or(127)); };

    // ---- heights, slopes and grass wear along the four edges

    const auto w = static_cast<std::size_t>(width), h = static_cast<std::size_t>(height);
    std::vector<float> topElev(w), bottomElev(w), leftElev(h), rightElev(h);
    std::vector<float> topSlope(w), bottomSlope(w), leftSlope(h), rightSlope(h);
    std::vector<float> topGrass(w), bottomGrass(w), leftGrass(h), rightGrass(h);
    std::vector<float> perimeterElevSample;
    double grassAccum = 0.0;
    int grassCount = 0;

    const int innerStepY = std::min(height - 1, 2), innerStepBackY = std::max(1, height - 2);
    const int innerStepX = std::min(width - 1, 2), innerStepBackX = std::max(1, width - 2);

    for (int x = 1; x <= width - 1; x++) {
        const auto i = static_cast<std::size_t>(x);
        topElev[i] = lotElevAt(x, 1);
        bottomElev[i] = lotElevAt(x, height - 1);
        topSlope[i] = std::clamp(topElev[i] - lotElevAt(x, innerStepY), -7.5f, 7.5f);
        bottomSlope[i] = std::clamp(bottomElev[i] - lotElevAt(x, innerStepBackY), -7.5f, 7.5f);
        topGrass[i] = grassAt(x, 1);
        bottomGrass[i] = grassAt(x, height - 1);
        perimeterElevSample.push_back(topElev[i]);
        perimeterElevSample.push_back(bottomElev[i]);
        grassAccum += topGrass[i] + bottomGrass[i];
        grassCount += 2;
    }
    for (int y = 1; y <= height - 1; y++) {
        const auto i = static_cast<std::size_t>(y);
        leftElev[i] = lotElevAt(1, y);
        rightElev[i] = lotElevAt(width - 1, y);
        leftSlope[i] = std::clamp(leftElev[i] - lotElevAt(innerStepX, y), -7.5f, 7.5f);
        rightSlope[i] = std::clamp(rightElev[i] - lotElevAt(innerStepBackX, y), -7.5f, 7.5f);
        leftGrass[i] = grassAt(1, y);
        rightGrass[i] = grassAt(width - 1, y);
        perimeterElevSample.push_back(leftElev[i]);
        perimeterElevSample.push_back(rightElev[i]);
        grassAccum += leftGrass[i] + rightGrass[i];
        grassCount += 2;
    }

    std::sort(perimeterElevSample.begin(), perimeterElevSample.end());
    const float medianPerimeterElev =
        perimeterElevSample.empty() ? 0.0f : perimeterElevSample[perimeterElevSample.size() / 2];
    const float meanPerimeterGrass = grassCount > 0 ? static_cast<float>(grassAccum / grassCount) : 115.0f;

    // ---- the lot's paving, custom floors and ocean

    Ordered<Coord, const Mesh*> tiles, customFloors, oceanMap;
    std::vector<const Mesh*> oceanTiles;
    bool hasStandardAsphalt = false;
    if (scene.Meshes) {
        for (const auto& mesh : *scene.Meshes) {
            if (mesh.Level.value_or(1) != 1 || !mesh.Floor || mesh.Floor->Half != 0) continue;
            const auto& floor = *mesh.Floor;
            const Coord at{floor.X, floor.Y};
            if (floor.Pattern >= 9 && floor.Pattern <= 12) {
                tiles[at] = &mesh;
                if (floor.Pattern < 12) hasStandardAsphalt = true;
            } else if (floor.Pattern == 65534) {
                oceanTiles.push_back(&mesh);
                oceanMap[at] = &mesh;
            } else if (floor.Pattern >= 256 && floor.Pattern < 65534) {
                customFloors[at] = &mesh;
            }
        }
    }

    // A custom floor used as a road: it covers one edge of the lot, 4 to 8 tiles deep.
    std::optional<std::uint16_t> customRoadPattern;
    if (!hasStandardAsphalt && !customFloors.Items.empty()) {
        for (int e = 0; e < 4 && !customRoadPattern; e++) {
            const int borderLen = (e < 2 ? height : width) - 2;
            if (borderLen < 12) continue;
            Ordered<std::uint16_t, int> counts;
            for (int i = 1; i <= borderLen; i++) {
                const Coord at = e == 0   ? Coord{1, i}
                                 : e == 1 ? Coord{width - 2, i}
                                 : e == 2 ? Coord{i, 1}
                                          : Coord{i, height - 2};
                if (const auto* m = customFloors.Find(at)) counts[(*m)->Floor->Pattern]++;
            }
            for (const auto& [pattern, count] : counts.Items) {
                if (count < borderLen - 2) continue;
                const int mid = borderLen / 2;
                int depth = 0;
                while (depth < 10) {
                    const Coord at = e == 0   ? Coord{1 + depth, mid}
                                     : e == 1 ? Coord{width - 2 - depth, mid}
                                     : e == 2 ? Coord{mid, 1 + depth}
                                              : Coord{mid, height - 2 - depth};
                    const auto* m = customFloors.Find(at);
                    if (!m || (*m)->Floor->Pattern != pattern) break;
                    depth++;
                }
                if (depth >= 4 && depth <= 8) {
                    customRoadPattern = pattern;
                    break;
                }
            }
        }
        if (customRoadPattern)
            for (const auto& [at, mesh] : customFloors.Items)
                if (mesh->Floor->Pattern == *customRoadPattern) tiles[at] = mesh;
    }

    const auto isRoadSurface = [&](std::uint16_t pattern) {
        return pattern < 12 || (customRoadPattern && pattern == *customRoadPattern);
    };

    const int surfMaskW = width + 2 * clampedMargin;
    const int surfMaskH = height + 2 * clampedMargin;
    std::vector<std::uint8_t> surfMask(static_cast<std::size_t>(surfMaskW) * static_cast<std::size_t>(surfMaskH));
    const auto maskIndex = [&](int tx, int ty) {
        return static_cast<std::size_t>((ty + clampedMargin) * surfMaskW + (tx + clampedMargin));
    };
    const auto setSurfBit = [&](int tx, int ty, std::uint8_t bit) {
        const int gx = tx + clampedMargin, gy = ty + clampedMargin;
        if (gx >= 0 && gx < surfMaskW && gy >= 0 && gy < surfMaskH) surfMask[maskIndex(tx, ty)] |= bit;
    };

    struct Street {
        int Edge, Along;
        std::optional<int> Width;
        float Elev;
    };
    struct OceanEdge {
        int Edge, Low, High;
        float Elev;
    };
    Ordered<std::tuple<int, std::optional<int>, std::optional<int>>, std::deque<LotScene::MeshVertex>> batches;
    std::vector<Street> streets;
    std::vector<OceanEdge> oceanEdges;
    const auto projOrigin = projected(0, 0);
    const auto axisX = projected(1, 0) - projOrigin;
    const auto axisY = projected(0, 1) - projOrigin;
    const float determinant = axisX.X * axisY.Y - axisX.Y * axisY.X;

    const auto insideLot = [&](Coord at) {
        return at.first >= 1 && at.first <= width - 2 && at.second >= 1 && at.second <= height - 2;
    };

    std::set<Coord> placedRoadCoords, asphaltCoords;
    const Mesh* anyStdSidewalk = nullptr;
    for (const auto& [at, mesh] : tiles.Items) {
        if (!insideLot(at)) continue;
        const auto pattern = mesh->Floor->Pattern;
        if (isRoadSurface(pattern)) {
            asphaltCoords.insert(at);
            setSurfBit(at.first, at.second, 0x40);
        } else {
            if (!anyStdSidewalk && pattern == 12) anyStdSidewalk = mesh;
            setSurfBit(at.first, at.second, pattern == 12 ? 0x80 : 0x10);
        }
    }
    for (const auto& [at, mesh] : customFloors.Items)
        if (insideLot(at) && !tiles.Contains(at)) setSurfBit(at.first, at.second, 0x10);
    for (const auto& [at, mesh] : oceanMap.Items)
        if (insideLot(at)) setSurfBit(at.first, at.second, 0x20);

    const auto hasAsphaltWithinChebyshev = [&](Coord at, int radius) {
        for (int dy = -radius; dy <= radius; dy++)
            for (int dx = -radius; dx <= radius; dx++)
                if (asphaltCoords.count({at.first + dx, at.second + dy})) return true;
        return false;
    };
    const auto tileForEdge = [&](int edge, int along, int inward) -> Coord {
        switch (edge) {
            case 0: return {1 + inward, along};
            case 1: return {width - 2 - inward, along};
            case 2: return {along, 1 + inward};
            default: return {along, height - 2 - inward};
        }
    };
    const auto edgeElev = [&](int edge, int along) {
        const auto& values = edge == 0 ? leftElev : edge == 1 ? rightElev : edge == 2 ? topElev : bottomElev;
        return values[static_cast<std::size_t>(std::clamp(along, 1, (edge < 2 ? height : width) - 1))];
    };
    const auto tileAt = [&](Coord at) -> const Mesh* {
        const auto* found = tiles.Find(at);
        return found ? *found : nullptr;
    };
    const auto edgeTile = [&](int edge, int along, int inward) { return tileAt(tileForEdge(edge, along, inward)); };
    // Pattern of the paving at a tile, or -1.
    const auto patternAt = [&](int edge, int along, int inward) {
        const auto* m = edgeTile(edge, along, inward);
        return m ? static_cast<int>(m->Floor->Pattern) : -1;
    };
    const auto isDash = [](int pattern) { return pattern == 10 || pattern == 11; };
    const auto isRoadAt = [&](int edge, int along, int inward) {
        const auto* m = edgeTile(edge, along, inward);
        return m && isRoadSurface(m->Floor->Pattern);
    };
    // A sidewalk tile: paving that is not road.
    const auto walkTile = [&](Coord at) -> const Mesh* {
        const auto* m = tileAt(at);
        return m && !isRoadSurface(m->Floor->Pattern) ? m : nullptr;
    };
    const auto sidewalkAt = [&](Coord at) -> const Mesh* {
        if (const auto* m = walkTile(at)) return m;
        if (!customRoadPattern)
            if (const auto* m = customFloors.Find(at)) return *m;
        return nullptr;
    };

    const auto batchFor = [&](const Mesh& source) -> std::deque<LotScene::MeshVertex>& {
        return batches[{source.Texture, source.NearTexture, source.FarTexture}];
    };

    // Copies a lot tile to a tile outside the lot, optionally mirrored across an edge.
    const auto placeAt = [&](const Mesh& source, Coord from, Coord target, std::optional<int> mirrorEdge) {
        if (insideLot(target)) return;
        if (!placedRoadCoords.insert(target).second) return;
        if (source.Floor) {
            if (isRoadSurface(source.Floor->Pattern)) {
                asphaltCoords.insert(target);
                setSurfBit(target.first, target.second, 0x40);
            } else {
                setSurfBit(target.first, target.second, source.Floor->Pattern == 12 ? 0x80 : 0x10);
            }
        }

        const auto delta = projected(static_cast<float>(target.first), static_cast<float>(target.second)) -
                           projected(static_cast<float>(from.first), static_cast<float>(from.second));
        Vector2 centre{};
        for (const auto& v : source.Vertices) centre = centre + Vector2{v.X, v.Y};
        const auto count = static_cast<float>(std::max<std::size_t>(1, source.Vertices.size()));
        centre = {centre.X / count, centre.Y / count};

        auto& list = batchFor(source);
        for (const auto& v : source.Vertices) {
            Vector2 p{v.X, v.Y};
            if (mirrorEdge && determinant != 0.0f) {
                const auto d = p - centre;
                if (*mirrorEdge < 2)
                    p = p - 2.0f * (d.X * axisY.Y - d.Y * axisY.X) / determinant * axisX;
                else
                    p = p - 2.0f * (axisX.X * d.Y - axisX.Y * d.X) / determinant * axisY;
            }
            list.push_back({p.X + delta.X, p.Y + delta.Y, 1.0f, v.U, v.V, v.NX, v.NY, v.NZ});
        }
    };
    const auto placeFromOwnTile = [&](const Mesh& source, Coord target, std::optional<int> mirrorEdge) {
        placeAt(source, {source.Floor->X, source.Floor->Y}, target, mirrorEdge);
    };

    // ---- which edges have roads running along them, and which have roads leaving the lot

    struct ExitPlan {
        int Lo, Hi;
        std::optional<int> WindowStart;
        std::vector<int> Sidewalks;
        const Mesh* PlainRoad;
    };
    std::array<std::set<int>, 4> edgeLengthwiseAlongs;
    std::array<std::vector<std::pair<int, int>>, 4> edgeRawExits;
    std::array<int, 4> edgeUniformBand{}, edgeOuterSidewalkStep{}, edgeOuterBand{};
    std::array<bool, 4> edgeMirrorHalf{}, edgeCenterlineOnBorder{}, edgeOneLaneClipped{};
    std::array<std::vector<ExitPlan>, 4> edgeExitPlans;
    std::vector<std::pair<int, int>> boulevardMedians;  // (edge, along)

    for (int edge = 0; edge < 4; edge++) {
        const int maxAlong = (edge < 2 ? height : width) - 2;
        const int maxLotInward = (edge < 2 ? width : height) - 3;
        auto& lwSet = edgeLengthwiseAlongs[edge];
        auto& exits = edgeRawExits[edge];
        if (maxAlong < 2 || maxLotInward < 1) continue;

        const auto asphaltDepth = [&](int along) {
            int d = 0;
            while (d <= maxLotInward && isRoadAt(edge, along, d)) d++;
            return d;
        };
        const auto totalBandDepth = [&](int along) {
            int count = 0, trailingSidewalk = 0;
            bool seenAsphalt = false;
            while (count <= maxLotInward) {
                const auto* m = edgeTile(edge, along, count);
                if (!m) break;
                if (isRoadSurface(m->Floor->Pattern)) {
                    seenAsphalt = true;
                    trailingSidewalk = 0;
                } else if (seenAsphalt) {
                    if (++trailingSidewalk > 1) break;
                }
                count++;
            }
            return count;
        };

        std::vector<std::pair<int, int>> roadSpans;
        for (int a = 1; a <= maxAlong; a++) {
            if (!isRoadAt(edge, a, 0)) continue;
            if (!roadSpans.empty() && roadSpans.back().second == a - 1)
                roadSpans.back().second = a;
            else
                roadSpans.emplace_back(a, a);
        }

        for (const auto& [lo, hi] : roadSpans) {
            const int spanLen = hi - lo + 1;
            std::vector<int> spanDepths;
            for (int a = lo; a <= hi; a++) spanDepths.push_back(asphaltDepth(a));
            std::sort(spanDepths.begin(), spanDepths.end());
            const int baseDepth = spanDepths[spanDepths.size() / 2];

            if (!(spanLen >= 8 && baseDepth * 2 < spanLen)) {
                exits.emplace_back(lo, hi);
                continue;
            }
            const int crossThreshold = std::max(12, baseDepth * 2);
            std::vector<int> run;
            const auto flushRun = [&] {
                if (run.empty()) return;
                int peak = 0;
                for (const int a : run) peak = std::max(peak, asphaltDepth(a));
                const bool touchesCorner = run.front() <= 2 || run.back() >= maxAlong - 1;
                bool hasCrosswalk = false;
                if (touchesCorner && !customRoadPattern) {
                    const int dMax = std::min(maxLotInward, baseDepth + 5);
                    for (int d = std::max(1, baseDepth - 1); d <= dMax && !hasCrosswalk; d++) {
                        int dashes = 0;
                        for (const int a : run)
                            if (isDash(patternAt(edge, a, d))) dashes++;
                        hasCrosswalk = dashes >= std::max(3, static_cast<int>(run.size() + 1) / 2);
                    }
                }
                const bool cornerBend = touchesCorner && !hasCrosswalk && (baseDepth <= 4 || customRoadPattern);
                if (run.size() >= 4 && peak >= maxLotInward - 2 && !cornerBend)
                    exits.emplace_back(run.front(), run.back());
                else
                    lwSet.insert(run.begin(), run.end());
                run.clear();
            };
            for (int a = lo; a <= hi; a++) {
                if (asphaltDepth(a) >= crossThreshold) {
                    run.push_back(a);
                } else {
                    flushRun();
                    lwSet.insert(a);
                }
            }
            flushRun();
        }

        for (auto& [lo, hi] : exits) {
            if (!(hi - lo + 1 >= 8 && maxLotInward >= 20)) continue;
            const auto trimCorner = [&](int cornerCol, int innerCol) {
                for (int d = 12; d <= 20; d++)
                    if (isRoadAt(edge, cornerCol, d) || !isRoadAt(edge, innerCol, d)) return false;
                return true;
            };
            const auto unpave = [&](int along) {
                const auto at = tileForEdge(edge, along, 0);
                asphaltCoords.erase(at);
                surfMask[maskIndex(at.first, at.second)] &= static_cast<std::uint8_t>(~0x40);
            };
            if (lo == 1 && trimCorner(1, 2)) {
                unpave(1);
                lo = 2;
            }
            if (hi == maxAlong && trimCorner(maxAlong, maxAlong - 1)) {
                unpave(maxAlong);
                hi = maxAlong - 1;
            }
        }

        if (lwSet.empty()) continue;
        std::vector<int> lwTotals, lwAsphalts;
        int centerlineCount = 0, clAt2Count = 0;
        for (const int a : lwSet) {
            lwTotals.push_back(totalBandDepth(a));
            lwAsphalts.push_back(asphaltDepth(a));
            if (isDash(patternAt(edge, a, 0)) && patternAt(edge, a, 1) == 9) centerlineCount++;
            if (!customRoadPattern && patternAt(edge, a, 0) == 9 && patternAt(edge, a, 1) == 9 &&
                isDash(patternAt(edge, a, 2)) && patternAt(edge, a, 3) == 9)
                clAt2Count++;
        }
        std::sort(lwTotals.begin(), lwTotals.end());
        std::sort(lwAsphalts.begin(), lwAsphalts.end());
        const int uniformBand = lwTotals[lwTotals.size() / 2];
        const int medianAsphalt = lwAsphalts[lwAsphalts.size() / 2];
        const int lwCount = static_cast<int>(lwSet.size());
        const bool clOnBorder = medianAsphalt == 4 && centerlineCount * 4 >= lwCount;
        const bool oneLaneClipped = !customRoadPattern && medianAsphalt == 6 && clAt2Count * 6 >= lwCount;
        const bool mirrorHalf = uniformBand > 0 && (medianAsphalt <= 3 || clOnBorder || oneLaneClipped);
        int swStep = 0;
        if (clOnBorder || oneLaneClipped) {
            const int first = clOnBorder ? 4 : 6;
            int atFirst = 0, atSecond = 0;
            for (const int a : lwSet) {
                if (walkTile(tileForEdge(edge, a, first)))
                    atFirst++;
                else if (walkTile(tileForEdge(edge, a, first + 1)))
                    atSecond++;
            }
            if (atFirst * 3 >= lwCount)
                swStep = clOnBorder ? 4 : 2;
            else if (atSecond * 3 >= lwCount)
                swStep = clOnBorder ? 5 : 3;
        }

        edgeUniformBand[edge] = uniformBand;
        edgeMirrorHalf[edge] = mirrorHalf;
        edgeCenterlineOnBorder[edge] = clOnBorder;
        edgeOneLaneClipped[edge] = oneLaneClipped;
        edgeOuterSidewalkStep[edge] = swStep;
        edgeOuterBand[edge] = clOnBorder ? (swStep > 0 ? swStep : 3)
                                         : (oneLaneClipped ? (swStep > 0 ? swStep : 1) : (mirrorHalf ? uniformBand : 0));
    }

    // ---- continue the roads and sidewalks outwards

    struct DeferredSidewalk {
        int Edge, Along, Step;
        const Mesh* Source;
        std::optional<int> MirrorEdge;
        int ClearRadius;
    };
    std::vector<DeferredSidewalk> deferredSidewalks;

    for (int edge = 0; edge < 4; edge++) {
        const auto& lwSet = edgeLengthwiseAlongs[edge];
        if (lwSet.empty()) continue;

        const int maxAlong = (edge < 2 ? height : width) - 2;
        const int uniformBand = edgeUniformBand[edge];
        const bool mirrorHalf = edgeMirrorHalf[edge];
        const bool clOnBorder = edgeCenterlineOnBorder[edge];
        const bool oneLaneClipped = edgeOneLaneClipped[edge];
        const int swStep = edgeOuterSidewalkStep[edge];
        const int outerBand = edgeOuterBand[edge];
        const int maxLotInward = (edge < 2 ? width : height) - 3;

        const Mesh* edgePlain = nullptr;
        for (const int a : lwSet) {
            for (int d = 0; d <= std::min(maxLotInward, 5) && !edgePlain; d++)
                if (patternAt(edge, a, d) == 9) edgePlain = edgeTile(edge, a, d);
            if (edgePlain) break;
        }

        for (const int along : lwSet) {
            const float sElev = edgeElev(edge, along);
            if (!mirrorHalf) {
                streets.push_back({edge, along, 0, sElev});
                continue;
            }

            if (clOnBorder) {
                streets.push_back({edge, along, outerBand, sElev});
                int inlineDepth = 0;
                while (inlineDepth <= maxLotInward && isRoadAt(edge, along, inlineDepth)) inlineDepth++;
                for (int step = 1; step <= 3; step++) {
                    if (inlineDepth > 8 && edgePlain) {
                        placeFromOwnTile(*edgePlain, tileForEdge(edge, along, -step), std::nullopt);
                        continue;
                    }
                    const auto from = tileForEdge(edge, along, step);
                    if (const auto* m = tileAt(from)) placeAt(*m, from, tileForEdge(edge, along, -step), edge);
                }
                if (swStep > 0 && swStep <= maxLotInward) {
                    const auto* own = walkTile(tileForEdge(edge, along, swStep));
                    const auto* swMesh = own ? own : anyStdSidewalk;
                    if (swMesh)
                        deferredSidewalks.push_back({edge, along, swStep, swMesh,
                                                     own ? std::optional<int>(edge) : std::nullopt,
                                                     swStep >= 5 ? 1 : 0});
                }
            } else if (oneLaneClipped) {
                streets.push_back({edge, along, outerBand, sElev});
                const auto* lane = edgeTile(edge, along, std::min(maxLotInward, 5));
                const auto* laneMesh = lane && isRoadSurface(lane->Floor->Pattern) ? lane : edgePlain;
                if (laneMesh) placeFromOwnTile(*laneMesh, tileForEdge(edge, along, -1), edge);
                if (swStep > 0) {
                    const int innerSwD = swStep == 2 ? 6 : 7;
                    const auto* own = walkTile(tileForEdge(edge, along, std::min(maxLotInward, innerSwD)));
                    const auto* swMesh = own ? own : anyStdSidewalk;
                    if (swMesh)
                        deferredSidewalks.push_back({edge, along, swStep, swMesh,
                                                     own ? std::optional<int>(edge) : std::nullopt,
                                                     swStep >= 3 ? 1 : 0});
                }
            } else {
                int across = 0;
                while (across < uniformBand && across <= maxLotInward && edgeTile(edge, along, across)) across++;
                streets.push_back({edge, along, across, sElev});
                for (int step = 1; step <= across; step++) {
                    const auto from = tileForEdge(edge, along, step - 1);
                    placeAt(*tileAt(from), from, tileForEdge(edge, along, -step), edge);
                }
            }
        }

        if (clOnBorder && swStep >= 5 && anyStdSidewalk) {
            const auto defer = [&](int along) {
                deferredSidewalks.push_back({edge, along, swStep, anyStdSidewalk, std::nullopt, 1});
            };
            if (lwSet.count(maxAlong - 1)) {
                defer(maxAlong);
                defer(maxAlong + 1);
            }
            if (lwSet.count(2) && !lwSet.count(1)) {
                defer(1);
                defer(0);
            }
        }
    }

    for (int edge = 0; edge < 4; edge++) {
        const int maxAlong = (edge < 2 ? height : width) - 2;
        const int maxLotInward = (edge < 2 ? width : height) - 3;
        const auto& lwSet = edgeLengthwiseAlongs[edge];
        const bool mirrorHalf = edgeMirrorHalf[edge];
        const bool clOnBorder = edgeCenterlineOnBorder[edge];
        const bool oneLaneClipped = edgeOneLaneClipped[edge];
        const int uniformBand = edgeUniformBand[edge];
        const auto& rawExits = edgeRawExits[edge];

        for (std::size_t exIdx = 0; exIdx < rawExits.size(); exIdx++) {
            const auto [lo, hi] = rawExits[exIdx];
            // The six-tile slice of the road that repeats best beyond the edge.
            std::optional<int> bestWindow;
            int bestDashes = -1;
            const int minBand = std::max(edgeUniformBand[edge], edgeOuterBand[edge]);
            const int searchStart = minBand > 0 && minBand + 11 <= maxLotInward ? minBand + 1 : 0;

            for (int pass = 0; pass < 2 && bestDashes < 2; pass++) {
                const int wsBegin = pass == 0 ? searchStart : 0;
                const int wsEnd = pass == 0 ? maxLotInward - 5 : searchStart - 1;
                for (int ws = wsBegin; ws <= wsEnd; ws++) {
                    bool clean = true;
                    int windowDashes = 0;
                    for (int d = ws; d < ws + 6; d++) {
                        int sliceDashes = 0;
                        for (int a = lo; a <= hi; a++) {
                            if (!isRoadAt(edge, a, d)) {
                                clean = false;
                                break;
                            }
                            if (!customRoadPattern && isDash(patternAt(edge, a, d))) sliceDashes++;
                        }
                        if (!clean) break;
                        if ((lo > 1 && isRoadAt(edge, lo - 1, d)) || (hi < maxAlong && isRoadAt(edge, hi + 1, d))) {
                            clean = false;
                            break;
                        }
                        if (!customRoadPattern && hi - lo + 1 >= 4 && sliceDashes >= 3) {
                            clean = false;
                            break;
                        }
                        windowDashes += sliceDashes;
                    }
                    if (clean && windowDashes > bestDashes) {
                        bestDashes = windowDashes;
                        bestWindow = ws;
                        if (windowDashes >= 2) break;
                    }
                }
            }

            const Mesh* plainRoad = nullptr;
            const int probeD = bestWindow.value_or(0);
            for (int a = lo; a <= hi && !plainRoad; a++) {
                const auto* m = edgeTile(edge, a, probeD);
                if (m && (m->Floor->Pattern == 9 || (customRoadPattern && m->Floor->Pattern == *customRoadPattern)))
                    plainRoad = m;
            }
            if (!plainRoad) plainRoad = edgeTile(edge, lo, 0);

            bool isBoulevard = false;
            if (!bestWindow) {
                if (exIdx + 1 < rawExits.size()) {
                    const int gap = rawExits[exIdx + 1].first - hi - 1;
                    if (gap >= 1 && gap <= 3) {
                        isBoulevard = true;
                        for (int med = hi + 1; med < rawExits[exIdx + 1].first; med++) {
                            boulevardMedians.emplace_back(edge, med);
                            streets.push_back({edge, med, std::nullopt, edgeElev(edge, med)});
                        }
                    }
                }
                if (exIdx > 0) {
                    const int gap = lo - rawExits[exIdx - 1].second - 1;
                    if (gap >= 1 && gap <= 3) isBoulevard = true;
                }
            }

            std::vector<int> exitSidewalks;
            for (const int sideDir : {-1, 1}) {
                const int anchor = sideDir < 0 ? lo : hi;
                int contiguousCustom = 0;
                for (int offset = 1; offset <= 4; offset++) {
                    const int cand = anchor + sideDir * offset;
                    if (cand < 1 || cand > maxAlong) break;
                    if (isRoadAt(edge, cand, 0) && !lwSet.count(cand)) break;
                    if (bestWindow && isRoadAt(edge, cand, *bestWindow)) break;

                    if (bestWindow) {
                        bool allSixStd = true;
                        for (int d = *bestWindow; d < *bestWindow + 6 && allSixStd; d++)
                            allSixStd = patternAt(edge, cand, d) == 12;
                        if (allSixStd) {
                            exitSidewalks.push_back(cand);
                            continue;
                        }
                    } else if (patternAt(edge, cand, 0) == 12) {
                        exitSidewalks.push_back(cand);
                        continue;
                    }

                    if (!customRoadPattern && offset == contiguousCustom + 1) {
                        const int customStart = bestWindow.value_or(0);
                        const int neededRun = std::min(12, std::max(4, maxLotInward - customStart + 1));
                        int runLen = 0;
                        bool seenCustom = false;
                        while (customStart + runLen <= maxLotInward) {
                            const auto* walk = sidewalkAt(tileForEdge(edge, cand, customStart + runLen));
                            if (!walk) break;
                            if (walk->Floor->Pattern >= 256) seenCustom = true;
                            runLen++;
                        }
                        if (seenCustom && runLen >= neededRun &&
                            (sidewalkAt(tileForEdge(edge, cand, 0)) || lwSet.count(cand))) {
                            exitSidewalks.push_back(cand);
                            contiguousCustom++;
                        }
                    }
                }
            }

            std::sort(exitSidewalks.begin(), exitSidewalks.end());
            edgeExitPlans[edge].push_back({lo, hi, bestWindow, exitSidewalks, plainRoad});

            for (int along = lo; along <= hi; along++) {
                streets.push_back({edge, along, std::nullopt, edgeElev(edge, along)});
                for (int step = 1; step <= clampedMargin; step++) {
                    const auto target = tileForEdge(edge, along, -step);
                    if (mirrorHalf) {
                        if ((clOnBorder || oneLaneClipped) && step <= (clOnBorder ? 3 : 1) && plainRoad) {
                            placeFromOwnTile(*plainRoad, target, std::nullopt);
                            continue;
                        }
                        if (!clOnBorder && !oneLaneClipped && step <= uniformBand) {
                            const auto bandFrom = tileForEdge(edge, along, step - 1);
                            if (const auto* band = tileAt(bandFrom)) {
                                placeAt(*band, bandFrom, target, edge);
                                continue;
                            }
                        }
                    } else if (uniformBand > 0 && step == 1) {
                        const auto prefixFrom = tileForEdge(edge, along, uniformBand);
                        if (const auto* prefix = tileAt(prefixFrom)) {
                            placeAt(*prefix, prefixFrom, tileForEdge(edge, along, -1), edge);
                            continue;
                        }
                    }

                    if (bestWindow) {
                        const int r = ((-step - *bestWindow) % 6 + 6) % 6;
                        const auto from = tileForEdge(edge, along, *bestWindow + r);
                        placeAt(*tileAt(from), from, target, std::nullopt);
                    } else if (isBoulevard && plainRoad) {
                        placeFromOwnTile(*plainRoad, target, std::nullopt);
                    } else {
                        const auto boundaryFrom = tileForEdge(edge, along, 0);
                        const auto* boundary = tileAt(boundaryFrom);
                        if (isDash(boundary->Floor->Pattern) && plainRoad) {
                            const int phase = (step - 1) % 6;
                            const auto* chosen = phase == 0 || phase == 1 || phase == 5 ? boundary : plainRoad;
                            placeFromOwnTile(*chosen, target, std::nullopt);
                        } else {
                            placeAt(*boundary, boundaryFrom, target, std::nullopt);
                        }
                    }
                }
            }
        }
    }

    // Corners where a road along one edge meets a road leaving another.
    for (int lwEdge = 0; lwEdge < 4; lwEdge++) {
        if (!edgeMirrorHalf[lwEdge]) continue;

        const bool clOnBorder = edgeCenterlineOnBorder[lwEdge];
        const bool oneLaneClipped = edgeOneLaneClipped[lwEdge];
        const int outerBand = edgeOuterBand[lwEdge];
        const int swStep = edgeOuterSidewalkStep[lwEdge];
        const std::array<int, 2> perpEdges = lwEdge < 2 ? std::array<int, 2>{2, 3} : std::array<int, 2>{0, 1};

        for (const int exitEdge : perpEdges) {
            const int maxAlong = (exitEdge < 2 ? height : width) - 2;
            const bool lowCorner = lwEdge == 0 || lwEdge == 2;
            const int cornerAlong = lowCorner ? 1 : maxAlong;

            for (const auto& plan : edgeExitPlans[exitEdge]) {
                if (lowCorner ? plan.Lo != 1 : plan.Hi != maxAlong) continue;

                const float cornerElev = edgeElev(exitEdge, cornerAlong);
                for (int mStep = 1; mStep <= outerBand; mStep++) {
                    if (clOnBorder && mStep == 4 && swStep == 5) continue;
                    if (oneLaneClipped && mStep == 2 && swStep == 3) continue;

                    const int mirroredAlong = lowCorner ? 1 - mStep : maxAlong + mStep;
                    const bool isSidewalkCol = (clOnBorder && mStep > 3) || (oneLaneClipped && mStep > 1);
                    const int srcOffset = clOnBorder ? mStep
                                          : oneLaneClipped ? (isSidewalkCol ? (swStep == 2 ? 6 : 7) : 5)
                                                           : mStep - 1;
                    const int srcAlong = lowCorner ? 1 + srcOffset : maxAlong - srcOffset;

                    streets.push_back({exitEdge, mirroredAlong, std::nullopt, cornerElev});
                    for (int step = 1; step <= clampedMargin; step++) {
                        const int d = plan.WindowStart
                                          ? *plan.WindowStart + (((-step - *plan.WindowStart) % 6 + 6) % 6)
                                          : 0;
                        const auto from = tileForEdge(exitEdge, srcAlong, d);
                        if (isSidewalkCol) {
                            const auto* walk = sidewalkAt(from);
                            if (!walk) walk = anyStdSidewalk;
                            if (walk)
                                deferredSidewalks.push_back(
                                    {exitEdge, mirroredAlong, step, walk, lwEdge,
                                     swStep >= 5 || (oneLaneClipped && swStep >= 3) ? 1 : 0});
                        } else {
                            const Mesh* src = tileAt(from);
                            if (!src) src = plan.PlainRoad ? plan.PlainRoad : sidewalkAt(from);
                            if (src) placeFromOwnTile(*src, tileForEdge(exitEdge, mirroredAlong, -step), lwEdge);
                        }
                    }
                }
            }
        }
    }

    // Sidewalks beside the roads that leave the lot.
    for (int edge = 0; edge < 4; edge++) {
        const int maxAlong = (edge < 2 ? height : width) - 2;
        const int maxLotInward = (edge < 2 ? width : height) - 3;
        const auto& lwSet = edgeLengthwiseAlongs[edge];
        const bool mirrorHalf = edgeMirrorHalf[edge];
        const int outerBand = edgeOuterBand[edge];
        const int oppEdge = edge ^ 1;

        for (const auto& plan : edgeExitPlans[edge]) {
            const int lo = plan.Lo, hi = plan.Hi;
            const auto& walks = plan.Sidewalks;
            const auto hasWalk = [&](int along) { return std::find(walks.begin(), walks.end(), along) != walks.end(); };
            const bool hasVergeStdSw = hasWalk(lo - 2) || hasWalk(hi + 2);
            for (const int swAlong : walks) {
                streets.push_back({edge, swAlong, std::nullopt, edgeElev(edge, swAlong)});
                const int startStep = mirrorHalf && lwSet.count(swAlong) ? outerBand + 1 : 1;
                const int clearR = swAlong == lo - 2 || swAlong == hi + 2 ? 1 : 0;
                for (int step = startStep; step <= clampedMargin; step++) {
                    const auto target = tileForEdge(edge, swAlong, -step);
                    if (asphaltCoords.count(target)) continue;
                    if (clearR > 0 && hasAsphaltWithinChebyshev(target, clearR)) continue;
                    const auto borderFrom = tileForEdge(edge, swAlong, 0);
                    if (plan.WindowStart) {
                        const int ws = *plan.WindowStart;
                        const auto from = tileForEdge(edge, swAlong, ws + ((-step - ws) % 6 + 6) % 6);
                        if (const auto* walk = sidewalkAt(from))
                            placeAt(*walk, from, target, std::nullopt);
                        else if (const auto* border = sidewalkAt(borderFrom))
                            placeAt(*border, borderFrom, target, std::nullopt);
                        else if (anyStdSidewalk)
                            placeFromOwnTile(*anyStdSidewalk, target, std::nullopt);
                    } else if (const auto* border = sidewalkAt(borderFrom)) {
                        placeAt(*border, borderFrom, target, std::nullopt);
                    } else if (anyStdSidewalk) {
                        placeFromOwnTile(*anyStdSidewalk, target, std::nullopt);
                    }
                }
            }

            const int midRoad = (lo + hi) / 2;
            int lastRoadInward = 0;
            while (lastRoadInward + 1 <= maxLotInward && isRoadAt(edge, midRoad, lastRoadInward + 1)) lastRoadInward++;
            const int endInward = lastRoadInward >= maxLotInward ? maxLotInward + edgeOuterBand[oppEdge]
                                                                 : std::min(maxLotInward + 1, lastRoadInward + 2);

            // Extends a sidewalk along a column beside the lot, outwards and across it.
            const auto column = [&](const Mesh& source, int outerAlong, const auto& blocked) {
                for (int step = 1; step <= clampedMargin; step++) {
                    const auto target = tileForEdge(edge, outerAlong, -step);
                    if (!blocked(target)) placeFromOwnTile(source, target, std::nullopt);
                }
                for (int d = 0; d <= endInward; d++) {
                    const auto target = tileForEdge(edge, outerAlong, d);
                    if (!blocked(target)) placeFromOwnTile(source, target, std::nullopt);
                }
            };

            if (!customRoadPattern && hi - lo + 1 == 7 && hasVergeStdSw && anyStdSidewalk) {
                for (const int outerAlong : {lo - 2, hi + 2}) {
                    if (outerAlong >= 1 && outerAlong <= maxAlong) continue;
                    streets.push_back(
                        {edge, outerAlong, std::nullopt, edgeElev(edge, std::clamp(outerAlong, 1, maxAlong))});
                    column(*anyStdSidewalk, outerAlong,
                           [&](Coord target) { return hasAsphaltWithinChebyshev(target, 1); });
                }
            } else if (!customRoadPattern && hi - lo + 1 == 6) {
                // dir is the side of the road that has custom sidewalks; they are copied past the other side.
                const auto mirrorCustom = [&](int anchor, int dir, int outerStart, int clampedAlong) {
                    const int window = plan.WindowStart.value_or(0);
                    int k = 0;
                    while (k < 4 && hasWalk(anchor + dir * (1 + k))) {
                        const auto* walk = sidewalkAt(tileForEdge(edge, anchor + dir * (1 + k), window));
                        if (!walk || walk->Floor->Pattern < 256) break;
                        k++;
                    }
                    for (int off = 1; off <= k; off++) {
                        const int outerAlong = outerStart - dir * off;
                        const auto* source = sidewalkAt(tileForEdge(edge, anchor + dir * off, window));
                        if (!source) continue;
                        streets.push_back({edge, outerAlong, std::nullopt, edgeElev(edge, clampedAlong)});
                        column(*source, outerAlong, [&](Coord target) { return asphaltCoords.count(target) != 0; });
                    }
                };
                if (lo == 1 && hasWalk(hi + 1) && hasWalk(hi + 2))
                    mirrorCustom(hi, 1, 1, 1);
                else if (hi == maxAlong && hasWalk(lo - 1) && hasWalk(lo - 2))
                    mirrorCustom(lo, -1, maxAlong, maxAlong);
            }
        }
    }

    for (const auto& dsw : deferredSidewalks) {
        const auto target = tileForEdge(dsw.Edge, dsw.Along, -dsw.Step);
        if (dsw.ClearRadius > 0 && hasAsphaltWithinChebyshev(target, dsw.ClearRadius)) continue;
        placeFromOwnTile(*dsw.Source, target, dsw.MirrorEdge);
    }

    // ---- ocean

    if (oceanTiles.size() >= 8) {
        const Mesh* openWaterSource = nullptr;
        for (const auto* m : oceanTiles) {
            if (m->Floor->Water && m->Floor->Water->Adjacency == 255) {
                openWaterSource = m;
                break;
            }
        }

        std::array<bool, 4> edgeHasOcean{};
        std::array<std::pair<int, int>, 4> edgeSpan{};
        for (int edge = 0; edge < 4; edge++) {
            std::vector<int> borderAlongs;
            for (const auto* m : oceanTiles) {
                const int coord = edge < 2 ? m->Floor->Y : m->Floor->X;
                if (tileForEdge(edge, coord, 0) == Coord{m->Floor->X, m->Floor->Y}) borderAlongs.push_back(coord);
            }
            if (borderAlongs.size() < 8) continue;
            std::sort(borderAlongs.begin(), borderAlongs.end());
            const int minA = borderAlongs.front(), maxA = borderAlongs.back();
            const float oElev = edgeElev(edge, (minA + maxA) / 2);
            edgeHasOcean[edge] = true;
            edgeSpan[edge] = {minA, maxA};
            oceanEdges.push_back({edge, minA, maxA, oElev});

            for (const int along : borderAlongs) {
                const auto borderCoord = tileForEdge(edge, along, 0);
                const auto* border = *oceanMap.Find(borderCoord);
                for (int step = 1; step <= clampedMargin; step++) {
                    const auto target = tileForEdge(edge, along, -step);
                    setSurfBit(target.first, target.second, 0x20);
                    const auto delta =
                        projected(static_cast<float>(target.first), static_cast<float>(target.second)) -
                        projected(static_cast<float>(borderCoord.first), static_cast<float>(borderCoord.second));
                    auto& list = batchFor(*border);
                    for (const auto& v : border->Vertices)
                        list.push_back({v.X + delta.X, v.Y + delta.Y, 1.0f, v.U, v.V, v.NX, v.NY, v.NZ});
                }
            }
        }

        if (openWaterSource) {
            const auto fillCornerQuadrant = [&](int x0, int y0, int x1, int y1) {
                auto& list = batchFor(*openWaterSource);
                const auto srcP = projected(static_cast<float>(openWaterSource->Floor->X),
                                            static_cast<float>(openWaterSource->Floor->Y));
                for (int ty = y0; ty < y1; ty++) {
                    for (int tx = x0; tx < x1; tx++) {
                        setSurfBit(tx, ty, 0x20);
                        const auto delta = projected(static_cast<float>(tx), static_cast<float>(ty)) - srcP;
                        for (const auto& v : openWaterSource->Vertices)
                            list.push_back({v.X + delta.X, v.Y + delta.Y, 1.0f, v.U, v.V, v.NX, v.NY, v.NZ});
                    }
                }
            };
            const int m = clampedMargin;
            if (edgeHasOcean[0] && edgeHasOcean[2] && edgeSpan[0].first <= 3 && edgeSpan[2].first <= 3)
                fillCornerQuadrant(1 - m, 1 - m, 1, 1);
            if (edgeHasOcean[1] && edgeHasOcean[2] && edgeSpan[1].first <= 3 && edgeSpan[2].second >= width - 4)
                fillCornerQuadrant(width - 1, 1 - m, width - 1 + m, 1);
            if (edgeHasOcean[0] && edgeHasOcean[3] && edgeSpan[0].second >= height - 4 && edgeSpan[3].first <= 3)
                fillCornerQuadrant(1 - m, height - 1, 1, height - 1 + m);
            if (edgeHasOcean[1] && edgeHasOcean[3] && edgeSpan[1].second >= height - 4 && edgeSpan[3].second >= width - 4)
                fillCornerQuadrant(width - 1, height - 1, width - 1 + m, height - 1 + m);
        }
    }

    std::stable_sort(batches.Items.begin(), batches.Items.end(),
                     [](const auto& a, const auto& b) { return std::get<0>(a.first) < std::get<0>(b.first); });
    for (auto& [key, list] : batches.Items) {
        Mesh mesh;
        mesh.Texture = std::get<0>(key);
        mesh.NearTexture = std::get<1>(key);
        mesh.FarTexture = std::get<2>(key);
        mesh.Unlit = true;
#ifdef _EE
        // Pieces that fit the renderer's shared vertex buffers (whole triangles): a longer run would need one buffer
        // larger than a fragmented heap can give.
        constexpr std::size_t Piece = 2046;
#else
        const std::size_t Piece = std::max<std::size_t>(list.size(), 1);
#endif
        for (std::size_t first = 0; first == 0 || first < list.size(); first += Piece) {
            Mesh piece = mesh;
            const auto begin = list.begin() + static_cast<std::ptrdiff_t>(first);
            piece.Vertices.assign(begin, begin + static_cast<std::ptrdiff_t>(std::min(Piece, list.size() - first)));
            Roads.push_back(std::move(piece));
        }
        list = {};
    }

    // ---- terrain heights and colours beyond the edge

    const auto nearOrInOcean = [&](float x, float y, float pad, float& oceanElev) {
        oceanElev = medianPerimeterElev;
        for (const auto& oe : oceanEdges) {
            const float outward = oe.Edge == 0   ? 1.0f - x
                                  : oe.Edge == 1 ? x - (width - 2.0f)
                                  : oe.Edge == 2 ? 1.0f - y
                                                 : y - (height - 2.0f);
            const float along = oe.Edge < 2 ? y : x;
            if (outward >= -pad && along >= oe.Low - pad && along <= oe.High + pad) {
                oceanElev = oe.Elev;
                return true;
            }
        }
        for (std::size_t i = 0; i < oceanEdges.size(); i++) {
            for (std::size_t j = i + 1; j < oceanEdges.size(); j++) {
                const int e0 = oceanEdges[i].Edge, e1 = oceanEdges[j].Edge;
                if ((e0 < 2) == (e1 < 2)) continue;
                const int xEdge = e0 < 2 ? e0 : e1;
                const int yEdge = e0 < 2 ? e1 : e0;
                const bool outX = xEdge == 0 ? x <= 1.0f + pad : x >= width - 2.0f - pad;
                const bool outY = yEdge == 2 ? y <= 1.0f + pad : y >= height - 2.0f - pad;
                if (outX && outY) {
                    oceanElev = oceanEdges[i].Elev;
                    return true;
                }
            }
        }
        return false;
    };

    // Distance to the nearest street and the height it runs at.
    const auto nearestStreetInfo = [&](float x, float y) -> std::pair<float, float> {
        if (streets.empty()) return {999.0f, medianPerimeterElev};
        float bestDist = 999.0f, bestElev = medianPerimeterElev;
        for (const auto& st : streets) {
            const float outward = st.Edge == 0   ? 1.0f - x
                                  : st.Edge == 1 ? x - (width - 1.0f)
                                  : st.Edge == 2 ? 1.0f - y
                                                 : y - (height - 1.0f);
            const float along = st.Edge < 2 ? y : x;
            if (outward < -1.0f) continue;
            const float maxOut = st.Width ? static_cast<float>(*st.Width) : clampedMargin + 16.0f;
            const float dOut = outward > maxOut ? outward - maxOut : (outward < 0.0f ? -outward : 0.0f);
            const float dAlong = std::max(0.0f, std::abs(along - static_cast<float>(st.Along)) - 0.5f);
            const float d = std::sqrt(dOut * dOut + dAlong * dAlong);
            if (d < bestDist) {
                bestDist = d;
                bestElev = st.Elev;
            }
        }
        return {bestDist, bestElev};
    };

    const std::uint32_t houseSeed = static_cast<std::uint32_t>(scene.House) * 2654435761u;
    const float phaseA = static_cast<float>(houseSeed & 0xFFu) * 0.02454369f;
    const float phaseB = static_cast<float>((houseSeed >> 8) & 0xFFu) * 0.02454369f;
    const float phaseC = static_cast<float>((houseSeed >> 16) & 0xFFu) * 0.02454369f;

    struct Sample {
        float Elev, Grass;
    };
    const auto surroundSample = [&](int x, int y) -> Sample {
        if (x >= 1 && x <= width - 1 && y >= 1 && y <= height - 1) return {lotElevAt(x, y), grassAt(x, y)};

        const int bx = std::clamp(x, 1, width - 1);
        const int by = std::clamp(y, 1, height - 1);
        const int dxOut = x < 1 ? 1 - x : (x > width - 1 ? x - (width - 1) : 0);
        const int dyOut = y < 1 ? 1 - y : (y > height - 1 ? y - (height - 1) : 0);

        const float dist = std::sqrt(static_cast<float>(dxOut * dxOut + dyOut * dyOut));
        const float nearRadius = std::min(18.0f, dist * 0.85f);
        constexpr float regionalRadius = 24.0f;

        float smoothEdgeElev, regionalElev, smoothOutSlope, smoothEdgeGrass;
        if (dyOut == 0 || dxOut == 0) {
            const bool side = dyOut == 0;
            const auto& eArr = side ? (x < 1 ? leftElev : rightElev) : (y < 1 ? topElev : bottomElev);
            const auto& sArr = side ? (x < 1 ? leftSlope : rightSlope) : (y < 1 ? topSlope : bottomSlope);
            const auto& gArr = side ? (x < 1 ? leftGrass : rightGrass) : (y < 1 ? topGrass : bottomGrass);
            const int last = (side ? height : width) - 1;
            const int at = side ? by : bx;
            smoothEdgeElev = SampleArraySmooth(eArr, 1, last, at, nearRadius);
            regionalElev = SampleArraySmooth(eArr, 1, last, at, regionalRadius);
            smoothOutSlope = SampleArraySmooth(sArr, 1, last, at, std::max(2.0f, nearRadius));
            smoothEdgeGrass = SampleArraySmooth(gArr, 1, last, at, nearRadius);
        } else {
            const auto& xEArr = x < 1 ? leftElev : rightElev;
            const auto& xSArr = x < 1 ? leftSlope : rightSlope;
            const auto& xGArr = x < 1 ? leftGrass : rightGrass;
            const auto& yEArr = y < 1 ? topElev : bottomElev;
            const auto& ySArr = y < 1 ? topSlope : bottomSlope;
            const auto& yGArr = y < 1 ? topGrass : bottomGrass;
            const int shiftY = y < 1 ? std::min(height - 1, 1 + dyOut / 2) : std::max(1, height - 1 - dyOut / 2);
            const int shiftX = x < 1 ? std::min(width - 1, 1 + dxOut / 2) : std::max(1, width - 1 - dxOut / 2);
            const float eX = SampleArraySmooth(xEArr, 1, height - 1, shiftY, nearRadius + 2.0f);
            const float eY = SampleArraySmooth(yEArr, 1, width - 1, shiftX, nearRadius + 2.0f);
            const float rX = SampleArraySmooth(xEArr, 1, height - 1, shiftY, regionalRadius);
            const float rY = SampleArraySmooth(yEArr, 1, width - 1, shiftX, regionalRadius);
            const float sX = SampleArraySmooth(xSArr, 1, height - 1, shiftY, nearRadius + 3.0f);
            const float sY = SampleArraySmooth(ySArr, 1, width - 1, shiftX, nearRadius + 3.0f);
            const float gX = SampleArraySmooth(xGArr, 1, height - 1, shiftY, nearRadius + 2.0f);
            const float gY = SampleArraySmooth(yGArr, 1, width - 1, shiftX, nearRadius + 2.0f);
            const auto sumD = static_cast<float>(dxOut + dyOut);
            smoothEdgeElev = (dxOut * eX + dyOut * eY) / sumD;
            regionalElev = (dxOut * rX + dyOut * rY) / sumD;
            smoothOutSlope = (dxOut * sX + dyOut * sY) / sumD;
            smoothEdgeGrass = (dxOut * gX + dyOut * gY) / sumD;
        }

        const float slopeCarry = smoothOutSlope * 4.5f * (1.0f - std::exp(-dist / 4.5f));
        const float farTarget = regionalElev * 0.80f + medianPerimeterElev * 0.20f;
        const float settleT = 1.0f - std::exp(-dist * dist / (42.0f * 42.0f));
        float elev = (smoothEdgeElev + slopeCarry) * (1.0f - settleT) + farTarget * settleT;

        const auto [streetDist, streetElev] = nearestStreetInfo(static_cast<float>(x), static_cast<float>(y));
        if (hasRealHeights && terrainType != 7) {
            const float streetClear = SmoothStep(1.5f, 9.0f, streetDist);
            const float hillRamp = SmoothStep(1.5f, 12.0f, dist) * streetClear;
            const float hillAmp = terrainType == 1 ? 5.0f : 11.0f;
            const float roll =
                hillAmp * (0.65f * std::sin(x * 0.115f + phaseA) * std::cos(y * 0.105f + phaseB) +
                           0.35f * std::sin((x * 0.68f - y * 0.82f) * 0.175f + phaseC));
            elev += roll * hillRamp;
        }

        float ocElev;
        if (nearOrInOcean(static_cast<float>(x), static_cast<float>(y), 4.0f, ocElev)) {
            elev = ocElev;
        } else if (streetDist < 8.0f) {
            const float lockT = SmoothStep(0.0f, 8.0f, streetDist);
            elev = streetElev + (elev - streetElev) * lockT;
        }

        const float targetGrass =
            terrainType == 1 || terrainType == 7
                ? 255.0f
                : std::clamp(meanPerimeterGrass + 14.0f * std::sin(x * 0.19f + phaseB) * std::cos(y * 0.17f + phaseA),
                             18.0f, 248.0f);
        const float grassRamp = terrainType == 1 ? SmoothStep(0.0f, 2.5f, dist) : SmoothStep(0.0f, 12.0f, dist);
        return {elev, smoothEdgeGrass + (targetGrass - smoothEdgeGrass) * grassRamp};
    };

    const int camOrient = (scene.CameraOrientation.value_or(0) % 4 + 4) % 4;
    constexpr float sunLatitude = 0.31415927f;
    const float sunLongitude = camOrient == 0 ? Pi * 0.25f : camOrient == 2 ? Pi * 0.75f : Pi * 1.25f;
    const float sunZ = std::cos(sunLatitude);
    const float sunX = std::sin(sunLongitude) * std::sin(sunLatitude);
    const float sunY = -std::cos(sunLongitude) * std::sin(sunLatitude);

    const auto slopeDotSqContinuous = [&](float dx, float dy) {
        dx = std::clamp(dx, -5.0f, 5.0f);
        dy = std::clamp(dy, -5.0f, 5.0f);
        const float dot = (2.82842712f * sunZ + dx * sunX + dy * sunY) / std::sqrt(8.0f + dx * dx + dy * dy);
        return dot * dot;
    };

    struct GroundPoint {
        LotScene::TerrainVertex Vertex;
        float Depth;
        int Index = -1;  // in Terrain, once a triangle uses it
    };
    std::map<Coord, GroundPoint> pointCache;
    const auto point = [&](int x, int y) -> GroundPoint {
        if (const auto found = pointCache.find({x, y}); found != pointCache.end()) return found->second;

        const int bx = std::clamp(x, 1, width - 1);
        const int by = std::clamp(y, 1, height - 1);
        const int dxOut = x < 1 ? 1 - x : (x > width - 1 ? x - (width - 1) : 0);
        const int dyOut = y < 1 ? 1 - y : (y > height - 1 ? y - (height - 1) : 0);
        const auto cam = cameraPoint(static_cast<float>(x), static_cast<float>(y));
        const float depth = std::clamp(0.62f - 0.003f * (cam.X + cam.Y), 0.001f, 0.999f);

        const auto& edge = lotVertexAt(bx, by);
        if (dxOut == 0 && dyOut == 0) return pointCache[{x, y}] = {edge, depth};

        const auto sample = surroundSample(x, y);
        const auto screen = projected(static_cast<float>(x), static_cast<float>(y));
        LotScene::TerrainVertex vertex = edge;
        vertex.X = screen.X - originX;
        vertex.Y = screen.Y - originY - sample.Elev;
        const float dist = std::sqrt(static_cast<float>(dxOut * dxOut + dyOut * dyOut));

        if (hasRealHeights) {
            const float hL = surroundSample(x - 1, y).Elev / 7.5f;
            const float hR = surroundSample(x + 1, y).Elev / 7.5f;
            const float hU = surroundSample(x, y - 1).Elev / 7.5f;
            const float hD = surroundSample(x, y + 1).Elev / 7.5f;
            const float dotSq = slopeDotSqContinuous((hL - hR) * 0.28f, (hD - hU) * 0.28f);

            std::uint32_t hash = static_cast<std::uint32_t>(x * 0x40de9 + y * 0x10dcd) ^ 0x40de9u;
            hash ^= hash >> 16;
            hash *= 0x7feb352du;
            hash ^= hash >> 15;
            int jitter = static_cast<int>(std::min(hash % 3u, (hash >> 8) % 3u));
            if ((hash & 0x10000u) != 0) jitter = -jitter;

            const auto grassByte = ByteOf(sample.Grass);
            const float blend = grassByte / 255.0f;
            const Rgb lightBase = LerpColor(LightGreen[terrainType], LightBrown[terrainType], blend);
            const Rgb darkBase = LerpColor(DarkGreen[terrainType], DarkBrown[terrainType], blend);
            const int vertexShade = std::clamp(static_cast<int>((1.0f - dotSq) * 127.0f) + jitter, 0, 127);
            const Rgb shadedLight = LerpColor(lightBase, darkBase, vertexShade / 128.0f);

            const float shadeBlend = SmoothStep(0.0f, 3.0f, dist);
            const Rgb light = LerpColor({edge.R, edge.G, edge.B}, shadedLight, shadeBlend);
            const Rgb edgeDark{edge.DR.value_or(darkBase.R), edge.DG.value_or(darkBase.G),
                               edge.DB.value_or(darkBase.B)};
            const Rgb dark = LerpColor(edgeDark, darkBase, shadeBlend);
            const int edgeGrass = edge.Grass.value_or(grassByte);

            vertex.R = light.R;
            vertex.G = light.G;
            vertex.B = light.B;
            vertex.DR = dark.R;
            vertex.DG = dark.G;
            vertex.DB = dark.B;
            vertex.Grass = ByteOf(edgeGrass + (grassByte - edgeGrass) * shadeBlend);
        }
        return pointCache[{x, y}] = {vertex, depth};
    };

    const auto emitTri = [&](int x0, int y0, int x1, int y1, int x2, int y2) {
        for (const auto& [px, py] : {Coord{x0, y0}, Coord{x1, y1}, Coord{x2, y2}}) {
            point(px, py);
            auto& cached = pointCache.find({px, py})->second;
            if (cached.Index < 0) {
                cached.Index = static_cast<int>(Terrain.size());
                Terrain.push_back(cached.Vertex);
                Depths.push_back(cached.Depth);
            }
            Indices.push_back(static_cast<std::uint32_t>(cached.Index));
        }
    };
    const auto emitCellQuad = [&](int x0, int y0, int x1, int y1) {
        emitTri(x0, y0, x1, y0, x1, y1);
        emitTri(x1, y1, x0, y1, x0, y0);
    };

    // One-tile cells near the lot, two-tile cells further out, stitched together by fans.
    const int innerLo = -6;
    const int innerHiX = (width + 7) & ~1;
    const int innerHiY = (height + 7) & ~1;
    const int outerLo = std::min(innerLo - 2, -((clampedMargin + 7) & ~1));
    const int outerHiX = std::max(innerHiX + 2, (width + clampedMargin + 7) & ~1);
    const int outerHiY = std::max(innerHiY + 2, (height + clampedMargin + 7) & ~1);

    // Room for the depths, one per point, taken at once.
    const auto quads = [](int across, int down) { return static_cast<std::size_t>(across) * static_cast<std::size_t>(down); };
    const std::size_t points = quads(innerHiX - innerLo + 1, innerHiY - innerLo + 1) - quads(width - 3, height - 3) +
                               quads((outerHiX - outerLo) / 2 + 1, (outerHiY - outerLo) / 2 + 1);  // at most
    Depths.reserve(points);

    for (int y = innerLo + 1; y < innerHiY - 1; y++) {
        for (int x = innerLo + 1; x < innerHiX - 1; x++) {
            if (x >= 1 && x < width - 1 && y >= 1 && y < height - 1) continue;
            emitCellQuad(x, y, x + 1, y + 1);
        }
    }
    for (int x = innerLo + 2; x <= innerHiX - 4; x += 2) {
        emitTri(x, innerLo + 1, x, innerLo, x + 1, innerLo + 1);
        emitTri(x + 1, innerLo + 1, x, innerLo, x + 2, innerLo);
        emitTri(x + 1, innerLo + 1, x + 2, innerLo, x + 2, innerLo + 1);

        emitTri(x, innerHiY - 1, x + 1, innerHiY - 1, x, innerHiY);
        emitTri(x + 1, innerHiY - 1, x + 2, innerHiY, x, innerHiY);
        emitTri(x + 1, innerHiY - 1, x + 2, innerHiY - 1, x + 2, innerHiY);
    }
    for (int y = innerLo + 2; y <= innerHiY - 4; y += 2) {
        emitTri(innerLo + 1, y, innerLo + 1, y + 1, innerLo, y);
        emitTri(innerLo + 1, y + 1, innerLo, y + 2, innerLo, y);
        emitTri(innerLo + 1, y + 1, innerLo + 1, y + 2, innerLo, y + 2);

        emitTri(innerHiX - 1, y, innerHiX, y, innerHiX - 1, y + 1);
        emitTri(innerHiX - 1, y + 1, innerHiX, y, innerHiX, y + 2);
        emitTri(innerHiX - 1, y + 1, innerHiX, y + 2, innerHiX - 1, y + 2);
    }

    emitTri(innerLo, innerLo, innerLo + 2, innerLo, innerLo + 2, innerLo + 1);
    emitTri(innerLo, innerLo, innerLo + 2, innerLo + 1, innerLo + 1, innerLo + 1);
    emitTri(innerLo, innerLo, innerLo + 1, innerLo + 1, innerLo + 1, innerLo + 2);
    emitTri(innerLo, innerLo, innerLo + 1, innerLo + 2, innerLo, innerLo + 2);

    emitTri(innerHiX, innerLo, innerHiX, innerLo + 2, innerHiX - 1, innerLo + 2);
    emitTri(innerHiX, innerLo, innerHiX - 1, innerLo + 2, innerHiX - 1, innerLo + 1);
    emitTri(innerHiX, innerLo, innerHiX - 1, innerLo + 1, innerHiX - 2, innerLo + 1);
    emitTri(innerHiX, innerLo, innerHiX - 2, innerLo + 1, innerHiX - 2, innerLo);

    emitTri(innerLo, innerHiY, innerLo, innerHiY - 2, innerLo + 1, innerHiY - 2);
    emitTri(innerLo, innerHiY, innerLo + 1, innerHiY - 2, innerLo + 1, innerHiY - 1);
    emitTri(innerLo, innerHiY, innerLo + 1, innerHiY - 1, innerLo + 2, innerHiY - 1);
    emitTri(innerLo, innerHiY, innerLo + 2, innerHiY - 1, innerLo + 2, innerHiY);

    emitTri(innerHiX, innerHiY, innerHiX - 2, innerHiY, innerHiX - 2, innerHiY - 1);
    emitTri(innerHiX, innerHiY, innerHiX - 2, innerHiY - 1, innerHiX - 1, innerHiY - 1);
    emitTri(innerHiX, innerHiY, innerHiX - 1, innerHiY - 1, innerHiX - 1, innerHiY - 2);
    emitTri(innerHiX, innerHiY, innerHiX - 1, innerHiY - 2, innerHiX, innerHiY - 2);

    for (int y = outerLo; y < outerHiY; y += 2) {
        for (int x = outerLo; x < outerHiX; x += 2) {
            if (x >= innerLo && x < innerHiX && y >= innerLo && y < innerHiY) continue;
            emitCellQuad(x, y, x + 2, y + 2);
        }
    }

    // Where a point between terrain vertices lands on screen.
    const auto sampleGroundPosition = [&](float x, float y) -> Vector2 {
        const bool inInner = x >= innerLo + 1 && x <= innerHiX - 1 && y >= innerLo + 1 && y <= innerHiY - 1;
        const int step = inInner ? 1 : 2;
        const int x0 = inInner ? static_cast<int>(std::floor(x)) : FloorDiv(static_cast<int>(std::floor(x)), 2) * 2;
        const int y0 = inInner ? static_cast<int>(std::floor(y)) : FloorDiv(static_cast<int>(std::floor(y)), 2) * 2;
        const float fx = (x - x0) / step;
        const float fy = (y - y0) / step;
        const auto v00 = point(x0, y0).Vertex;
        const auto v11 = point(x0 + step, y0 + step).Vertex;
        if (fx >= fy) {
            const auto v10 = point(x0 + step, y0).Vertex;
            return {v00.X + (v10.X - v00.X) * fx + (v11.X - v10.X) * fy,
                    v00.Y + (v10.Y - v00.Y) * fx + (v11.Y - v10.Y) * fy};
        }
        const auto v01 = point(x0, y0 + step).Vertex;
        return {v00.X + (v01.X - v00.X) * fy + (v11.X - v01.X) * fx,
                v00.Y + (v01.Y - v00.Y) * fy + (v11.Y - v01.Y) * fx};
    };

    // ---- decorations

    std::vector<std::pair<float, float>> placedPositions;
    const auto finish = [&] {
        std::stable_sort(Decorations.begin(), Decorations.end(), [](const Sprite& a, const Sprite& b) {
            return a.Depth.value_or(0.0f) < b.Depth.value_or(0.0f);
        });
        SurfaceMaskWidth = surfMaskW;
        SurfaceMaskHeight = surfMaskH;
        SurfaceMaskMargin = clampedMargin;
        SurfaceMask = std::move(surfMask);
    };

    // Carries the lot's median planting of a boulevard on beyond the edge.
    ReadsSprites = !boulevardMedians.empty();
    if (!boulevardMedians.empty() && !scene.Sprites.empty()) {
        Ordered<int, std::vector<const Sprite*>> spritesByObj;
        for (const auto& sp : scene.Sprites) {
            if (sp.ObjectID && *sp.ObjectID > 0 && !sp.Wall && !sp.Junction && sp.Level.value_or(1) == 1 &&
                sp.Layer.value_or(1) == 1)
                spritesByObj[*sp.ObjectID].push_back(&sp);
        }

        for (const auto& [bEdge, medAlong] : boulevardMedians) {
            const auto [mx, my] = tileForEdge(bEdge, medAlong, 0);
            const auto srcGround = sampleGroundPosition(mx + 0.5f, my + 0.5f);
            const auto srcCam = cameraPoint(mx + 0.5f, my + 0.5f);
            const float srcSortDepth = srcCam.X + srcCam.Y;
            const std::vector<const Sprite*>* medianObj = nullptr;
            float bestScore = 3.40282347e+38f;
            for (const auto& [id, group] : spritesByObj.Items) {
                float minX = 3.40282347e+38f, maxX = -3.40282347e+38f, maxY = -3.40282347e+38f;
                std::optional<float> groupDepth;
                for (const auto* sp : group) {
                    minX = std::min(minX, sp->X);
                    maxX = std::max(maxX, sp->X + sp->Width);
                    maxY = std::max(maxY, sp->Y + sp->Height);
                    if (!groupDepth) groupDepth = sp->Depth;
                }
                const float dx = std::abs((minX + maxX) * 0.5f - srcGround.X);
                if (dx > 16.0f) continue;
                if (groupDepth) {
                    const float dDepth = std::abs(*groupDepth - srcSortDepth);
                    if (dDepth <= 1.25f && dx + dDepth * 16.0f < bestScore) {
                        bestScore = dx + dDepth * 16.0f;
                        medianObj = &group;
                    }
                } else {
                    const float dy = std::abs(maxY - srcGround.Y);
                    if (dy <= 28.0f && dx + dy < bestScore) {
                        bestScore = dx + dy;
                        medianObj = &group;
                    }
                }
            }
            if (!medianObj) continue;

            const auto srcFlat = projected(mx + 0.5f, my + 0.5f);
            const float srcAlt = (srcFlat.Y - originY - srcGround.Y) / 40.0f;
            const float srcBaseDepth = 0.62f - 0.003f * (srcCam.X + srcCam.Y + srcAlt * 0.8f);

            for (int step = 1; step <= clampedMargin; step++) {
                const auto [tx, ty] = tileForEdge(bEdge, medAlong, -step);
                const auto dstGround = sampleGroundPosition(tx + 0.5f, ty + 0.5f);
                const auto offset = dstGround - srcGround;
                const auto dstCam = cameraPoint(tx + 0.5f, ty + 0.5f);
                const auto dstFlat = projected(tx + 0.5f, ty + 0.5f);
                const float dstAlt = (dstFlat.Y - originY - dstGround.Y) / 40.0f;
                const float dstBaseDepth = 0.62f - 0.003f * (dstCam.X + dstCam.Y + dstAlt * 0.8f);
                const float sortDelta = (dstCam.X + dstCam.Y) - (srcCam.X + srcCam.Y);
                const float depthDelta = dstBaseDepth - srcBaseDepth;

                placedPositions.emplace_back(tx + 0.5f, ty + 0.5f);
                for (const auto* sp : *medianObj) {
                    Sprite copy = *sp;
                    copy.X = sp->X + offset.X;
                    copy.Y = sp->Y + offset.Y;
                    copy.ObjectID = 0;
                    copy.Layer = 1;
                    copy.Level = 1;
                    copy.Room = 255;
                    copy.Depth = sp->Depth.value_or(srcCam.X + srcCam.Y) + sortDelta;
                    if (sp->DepthNear) copy.DepthNear = std::clamp(*sp->DepthNear + depthDelta, 0.001f, 0.999f);
                    if (sp->DepthFar) copy.DepthFar = std::clamp(*sp->DepthFar + depthDelta, 0.001f, 0.999f);
                    Decorations.push_back(std::move(copy));
                }
            }
        }
    }

    if (!scene.Scenery || scene.Scenery->empty() || terrainType == 7) {
        finish();
        return;
    }

    std::vector<Proto> overstoryProtos, subCanopyProtos, shrubProtos;
    for (std::size_t i = 0; i < scene.Scenery->size(); i++) {
        const auto& group = (*scene.Scenery)[i];
        if (group.empty()) continue;
        const bool typed = scene.SceneryTypes && i < scene.SceneryTypes->size();
        const std::uint32_t guid = typed ? (*scene.SceneryTypes)[i].Guid : 0;
        const std::string name = typed ? (*scene.SceneryTypes)[i].Name : std::string();
        float minY = 3.40282347e+38f, maxY = -3.40282347e+38f;
        for (const auto& sprite : group) {
            minY = std::min(minY, sprite.Y);
            maxY = std::max(maxY, sprite.Y + sprite.Height);
        }
        const Proto proto{&group, guid, name, static_cast<int>(i)};
        if (ClassifyAsShrub(guid, name, maxY - minY))
            shrubProtos.push_back(proto);
        else if (IsSubCanopyTree(guid, name))
            subCanopyProtos.push_back(proto);
        else
            overstoryProtos.push_back(proto);
    }
    if (overstoryProtos.empty()) overstoryProtos.swap(subCanopyProtos);
    if (overstoryProtos.empty()) {
        overstoryProtos.swap(shrubProtos);
        for (std::size_t i = 0; i < overstoryProtos.size(); i++) overstoryProtos[i].Order = static_cast<int>(i);
    }
    std::sort(overstoryProtos.begin(), overstoryProtos.end(), CompareTreeProto);
    std::sort(subCanopyProtos.begin(), subCanopyProtos.end(), CompareTreeProto);

    const bool sparseBiome =
        terrainType == 1 || (scene.House >= 20 && scene.House <= 30) || (scene.House >= 81 && scene.House <= 89);
    const float groveLow = sparseBiome ? 0.088f : 0.048f;
    const float groveHigh = sparseBiome ? 0.215f : 0.165f;

    const auto lotBoundaryDist = [&](float x, float y) {
        const float dx = x < 1.0f ? 1.0f - x : (x > width - 1.0f ? x - (width - 1.0f) : 0.0f);
        const float dy = y < 1.0f ? 1.0f - y : (y > height - 1.0f ? y - (height - 1.0f) : 0.0f);
        return std::sqrt(dx * dx + dy * dy);
    };

    struct Woodland {
        float Canopy, WarpedX, WarpedY;
    };
    const auto evaluateWoodland = [&](float x, float y, float lotDist, float streetDist) -> Woodland {
        const float wx = x + 9.0f * Fbm2D(x / 26.0f, y / 26.0f, houseSeed ^ 0xA341316Cu, 2);
        const float wy = y + 9.0f * Fbm2D(x / 26.0f + 7.3f, y / 26.0f - 4.1f, houseSeed ^ 0xC8013EA4u, 2);
        const float macro = Fbm2D(wx / 33.0f, wy / 33.0f, houseSeed ^ 0x5BF03635u, 3);
        const float meso = Fbm2D(wx / 14.0f - 3.7f, wy / 14.0f + 5.1f, houseSeed ^ 0x1F83D9ABu, 2);
        float raw = 0.68f * macro + 0.32f * meso;
        if (!sparseBiome) raw += 0.020f * SmoothStep(12.0f, 42.0f, lotDist) * SmoothStep(8.0f, 22.0f, streetDist);
        if (hasRealHeights && !sparseBiome)
            raw += std::clamp((surroundSample(RoundToInt(x), RoundToInt(y)).Elev - medianPerimeterElev) / 70.0f,
                              -0.025f, 0.035f);
        return {SmoothStep(groveLow, groveHigh, raw), wx, wy};
    };

    const auto nearExistingFlora = [&](float x, float y, float minDistSq) {
        return std::any_of(placedPositions.begin(), placedPositions.end(), [&](const auto& placed) {
            const float dx = x - placed.first, dy = y - placed.second;
            return dx * dx + dy * dy < minDistSq;
        });
    };

    const auto placePrototype = [&](const Proto& proto, float x, float y) {
        placedPositions.emplace_back(x, y);
        const auto ground = sampleGroundPosition(x, y);
        const auto cam = cameraPoint(x, y);
        const auto flat = projected(x, y);
        const float altitude = (flat.Y - originY - ground.Y) / 40.0f;
        const float baseDepth = 0.62f - 0.003f * (cam.X + cam.Y + altitude * 0.8f);
        for (const auto& sprite : *proto.Sprites) {
            Sprite copy;
            copy.Texture = sprite.Texture;
            copy.X = ground.X + sprite.X;
            copy.Y = ground.Y + sprite.Y;
            copy.Width = sprite.Width;
            copy.Height = sprite.Height;
            copy.Flip = sprite.Flip;
            copy.ObjectID = 0;
            copy.Layer = 1;
            copy.Level = 1;
            copy.Room = sprite.Room.value_or(255);
            copy.Depth = cam.X + cam.Y + sprite.Depth.value_or(0.0f);
            copy.DepthTexture = sprite.DepthTexture;
            if (sprite.DepthNear) copy.DepthNear = std::clamp(*sprite.DepthNear + baseDepth, 0.001f, 0.999f);
            if (sprite.DepthFar) copy.DepthFar = std::clamp(*sprite.DepthFar + baseDepth, 0.001f, 0.999f);
            copy.Near = sprite.Near;
            copy.Far = sprite.Far;
            copy.Shadow = sprite.Shadow;
            copy.ShadowBrightness = sprite.ShadowBrightness;
            copy.FloorShadow = sprite.FloorShadow;
            copy.FloorShadowNear = sprite.FloorShadowNear;
            copy.FloorShadowFar = sprite.FloorShadowFar;
            Decorations.push_back(std::move(copy));
        }
    };

    const auto selectTreeSpecies = [&](float wx, float wy, float x, float y, float canopy,
                                       std::uint32_t cellHash) -> const Proto& {
        if (!subCanopyProtos.empty() && canopy < 0.46f && (cellHash >> 12) % 100u < 22u)
            return subCanopyProtos[(cellHash >> 20) % subCanopyProtos.size()];
        if (overstoryProtos.size() == 1) return overstoryProtos[0];

        // Stands are cells of a jittered grid; a tree takes the species mix of the nearest one.
        constexpr float standScale = 34.0f;
        const float sx = wx / standScale, sy = wy / standScale;
        const int baseIx = static_cast<int>(std::floor(sx)), baseIy = static_cast<int>(std::floor(sy));
        float bestD2 = 3.40282347e+38f, secondD2 = 3.40282347e+38f;
        std::uint32_t bestStandHash = 0, secondStandHash = 0;
        for (int oy = -1; oy <= 1; oy++) {
            for (int ox = -1; ox <= 1; ox++) {
                const int gx = baseIx + ox, gy = baseIy + oy;
                const auto sh = Hash2D(gx, gy, houseSeed ^ 0x6C8E9CF5u);
                const float jx = gx + 0.15f + ((sh & 0xFFu) / 255.0f) * 0.70f;
                const float jy = gy + 0.15f + (((sh >> 8) & 0xFFu) / 255.0f) * 0.70f;
                const float dx = sx - jx, dy = sy - jy;
                const float d2 = dx * dx + dy * dy;
                if (d2 < bestD2) {
                    secondD2 = bestD2;
                    secondStandHash = bestStandHash;
                    bestD2 = d2;
                    bestStandHash = sh;
                } else if (d2 < secondD2) {
                    secondD2 = d2;
                    secondStandHash = sh;
                }
            }
        }
        const float edgeDelta = std::sqrt(secondD2) - std::sqrt(bestD2);
        const bool blendNeighborStand =
            edgeDelta < 0.18f &&
            (cellHash >> 14) % 100u < static_cast<std::uint32_t>((1.0f - edgeDelta / 0.18f) * 48.0f);
        const auto standHash = blendNeighborStand ? secondStandHash : bestStandHash;

        const int count = static_cast<int>(overstoryProtos.size());
        float standBias = ((standHash >> 16) & 0xFFFFu) / 65535.0f;
        if (hasRealHeights) {
            const float relElev =
                (surroundSample(RoundToInt(x), RoundToInt(y)).Elev - medianPerimeterElev) / 60.0f;
            standBias = std::clamp(standBias - relElev * 0.18f, 0.0f, 1.0f);
        }
        const int dominant = std::clamp(static_cast<int>(std::floor(standBias * count)), 0, count - 1);
        const int compOffset = ((standHash >> 11) & 1u) == 0 ? 1 : -1;
        int companion = std::clamp(dominant + compOffset, 0, count - 1);
        if (companion == dominant) companion = std::clamp(dominant - compOffset, 0, count - 1);

        const auto roll = (cellHash >> 18) % 100u;
        const int idx = roll < 78u ? dominant
                        : roll < 96u ? companion
                                     : static_cast<int>((cellHash >> 25) % static_cast<std::uint32_t>(count));
        return overstoryProtos[static_cast<std::size_t>(idx)];
    };

    constexpr int cellStep = 3;
    struct Candidate {
        bool Active;
        float X, Y, Canopy, WarpedX, WarpedY, MinSpacing;
        std::uint32_t Priority, Hash;
    };
    std::map<Coord, Candidate> candidateCache;
    const auto getTreeCandidate = [&](int cx, int cy) -> Candidate {
        if (const auto found = candidateCache.find({cx, cy}); found != candidateCache.end()) return found->second;

        const auto hsh = Hash2D(cx, cy, houseSeed ^ 0x45D9F3Bu);
        const float px = cx * cellStep + 0.25f + ((hsh % 11u) * 0.25f);
        const float py = cy * cellStep + 0.25f + (((hsh >> 4) % 11u) * 0.25f);
        const Candidate none{false, px, py, 0.0f, px, py, 5.0f, 0, hsh};

        if (px >= -0.25f && px <= width + 0.25f && py >= -0.25f && py <= height + 0.25f)
            return candidateCache[{cx, cy}] = none;
        const float lotDist = lotBoundaryDist(px, py);
        const float streetDist = nearestStreetInfo(px, py).first;
        float ignored;
        if (lotDist < 4.2f || streetDist < 4.8f || nearOrInOcean(px, py, 2.8f, ignored))
            return candidateCache[{cx, cy}] = none;

        const auto wood = evaluateWoodland(px, py, lotDist, streetDist);
        const float sightlineRamp = SmoothStep(4.2f, 10.0f, lotDist) * SmoothStep(4.8f, 9.0f, streetDist);
        float prob = 0.0f, minSpacing = 5.0f;
        if (wood.Canopy > 0.001f) {
            const float maxGroveProb = sparseBiome ? 0.60f : 0.78f;
            prob = (0.14f + maxGroveProb * std::pow(wood.Canopy, 0.90f)) * sightlineRamp;
            minSpacing = 4.6f - 1.6f * wood.Canopy;
        }
        const auto draw = Hash2D(cx, cy, houseSeed ^ 0x1B873593u);
        const float roll = (draw & 0xFFFFu) / 65535.0f;
        const auto priority =
            (static_cast<std::uint32_t>(std::clamp(wood.Canopy, 0.0f, 1.0f) * 4095.0f) << 20) | (draw >> 12);
        return candidateCache[{cx, cy}] = {roll < prob,  px,       py,       wood.Canopy, wood.WarpedX,
                                           wood.WarpedY, minSpacing, priority, hsh};
    };

    const auto survivesSpacing = [&](int cx, int cy, const Candidate& self) {
        if (!self.Active) return false;
        for (int dy = -2; dy <= 2; dy++) {
            for (int dx = -2; dx <= 2; dx++) {
                if (dx == 0 && dy == 0) continue;
                const int nx = cx + dx, ny = cy + dy;
                const auto other = getTreeCandidate(nx, ny);
                if (!other.Active) continue;
                if (std::make_tuple(other.Priority, nx, ny) <= std::make_tuple(self.Priority, cx, cy)) continue;
                const float req = 0.5f * (self.MinSpacing + other.MinSpacing);
                const float ddx = self.X - other.X, ddy = self.Y - other.Y;
                if (ddx * ddx + ddy * ddy < req * req) return false;
            }
        }
        return true;
    };

    const int minCellX = FloorDiv(outerLo + 2, cellStep), maxCellX = FloorDiv(outerHiX - 2, cellStep);
    const int minCellY = FloorDiv(outerLo + 2, cellStep), maxCellY = FloorDiv(outerHiY - 2, cellStep);
    const auto outsideOuter = [&](float x, float y) {
        return x < outerLo + 2.0f || x > outerHiX - 2.0f || y < outerLo + 2.0f || y > outerHiY - 2.0f;
    };

    struct GroveTree {
        float X, Y;
    };
    std::vector<GroveTree> groveEdgeTrees;
    for (int cy = minCellY; cy <= maxCellY; cy++) {
        for (int cx = minCellX; cx <= maxCellX; cx++) {
            const auto cand = getTreeCandidate(cx, cy);
            if (!survivesSpacing(cx, cy, cand) || outsideOuter(cand.X, cand.Y)) continue;
            placePrototype(
                selectTreeSpecies(cand.WarpedX, cand.WarpedY, cand.X, cand.Y, cand.Canopy, cand.Hash), cand.X, cand.Y);
            if (cand.Canopy >= 0.04f && cand.Canopy <= 0.62f) groveEdgeTrees.push_back({cand.X, cand.Y});
        }
    }

    // Shrubs around the trees at the edge of a grove.
    if (!shrubProtos.empty()) {
        constexpr std::array<std::pair<float, float>, 8> offsets{{{2.25f, 1.00f}, {-2.25f, 1.25f}, {1.25f, -2.25f},
                                                                  {-1.50f, -2.00f}, {2.50f, -1.00f},
                                                                  {-2.50f, -0.75f}, {0.75f, 2.50f}, {-0.75f, 2.50f}}};
        for (const auto& parent : groveEdgeTrees) {
            const auto sHash = Hash2D(RoundToInt(parent.X * 4.0f), RoundToInt(parent.Y * 4.0f), houseSeed ^ 0x7F4A7C15u);
            const int shrubQuota = sHash % 100u < 28u ? (sHash % 100u < 7u ? 2 : 1) : 0;
            if (shrubQuota == 0) continue;

            const auto& baseShrub = shrubProtos[(sHash >> 8) % shrubProtos.size()];
            for (int k = 0; k < shrubQuota; k++) {
                const auto& off = offsets[((sHash >> (13 + k * 4)) + static_cast<std::uint32_t>(k * 3)) & 7u];
                const float sx = parent.X + off.first, sy = parent.Y + off.second;
                if (outsideOuter(sx, sy)) continue;
                if (sx >= -0.25f && sx <= width + 0.25f && sy >= -0.25f && sy <= height + 0.25f) continue;
                float ignored;
                if (lotBoundaryDist(sx, sy) < 3.5f || nearestStreetInfo(sx, sy).first < 3.8f ||
                    nearOrInOcean(sx, sy, 2.5f, ignored))
                    continue;
                if (nearExistingFlora(sx, sy, 6.25f)) continue;
                placePrototype(baseShrub, sx, sy);
            }
        }
    }
    finish();
}

}  // namespace SimsSDL
