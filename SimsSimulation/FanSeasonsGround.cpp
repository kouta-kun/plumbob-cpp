#include "SimsSimulation/FanSeasonsGround.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "Base/Path.hpp"
#include "SimsEngine/Simulation/FanSeasons.hpp"
#include "SimsEngine/World/MaterialFiles.hpp"
#include "SimsSimulation/SceneExporter.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Simulation;

namespace {
constexpr float LeafRadius = 2.6f;
constexpr float Steps = 20.f;
const TerrainColor BrownLight{0x9D, 0x76, 0x41}, BrownDark{0x51, 0x3C, 0x12};
const TerrainColor GreenLight{0x50, 0x74, 0x3B}, GreenDark{0x0E, 0x35, 0x08};
const TerrainColor OliveLight{0x5C, 0x76, 0x38}, OliveDark{0x17, 0x3A, 0x0B};
const TerrainColor DryLight{0x9A, 0x7A, 0x44}, DryDark{0x4E, 0x3A, 0x14};
const TerrainColor LeafLight[3] = {{0x9A, 0x34, 0x18}, {0xB4, 0x5E, 0x22}, {0xA8, 0x80, 0x38}};
const TerrainColor LeafDark[3] = {{0x4A, 0x14, 0x08}, {0x5E, 0x2C, 0x0C}, {0x58, 0x40, 0x12}};
const TerrainColor SnowLight{0xE6, 0xF0, 0xFF}, SnowDark{0xA1, 0xB4, 0xD2};
}  // namespace

std::string FanSeasonsGround::KeyOf(float snow, float leaf) {
    char text[64];
    std::snprintf(text, sizeof text, "%.2f/%.2f", static_cast<double>(snow), static_cast<double>(leaf));
    return text;
}

std::optional<std::pair<float, float>> FanSeasonsGround::Amounts(SimulationWorld* world, std::int16_t house, bool presented) {
    if (presented || world == nullptr || !world->FanSeasons) return std::nullopt;
    const int terrain = SceneExporter::TerrainType(house);
    if (!(terrain == 0 || terrain == 2 || terrain == 4) || !FanSeasons::IsSeasonalHouse(house)) return std::nullopt;
    const auto state = world->FanSeasons->State(*world);
    const float snow = std::nearbyint(std::clamp(state.SnowCover, 0.f, 1.f) * Steps) / Steps;
    const float leaf = std::nearbyint(std::clamp(state.LeafCover, 0.f, 1.f) * Steps) / Steps;
    if (snow > 0.f || leaf > 0.f) return std::make_pair(snow, leaf);
    return std::nullopt;
}

std::optional<std::string> FanSeasonsGround::KeyFor(SimulationWorld* world, std::int16_t house, bool presented) {
    const auto a = Amounts(world, house, presented);
    return a ? std::optional<std::string>(KeyOf(a->first, a->second)) : std::nullopt;
}

std::unique_ptr<FanSeasonsGround> FanSeasonsGround::For(SimulationWorld* world, const SimsEngine::Content::ObjectRegistry* registry,
                                                       std::int16_t house, bool presented) {
    const auto a = Amounts(world, house, presented);
    if (!a) return nullptr;
    LeafMapData map{};
    if (a->second > 0.f) map = LeafMap(*world, registry);
    return std::unique_ptr<FanSeasonsGround>(new FanSeasonsGround(a->first, a->second, map));
}

std::pair<TerrainColor, TerrainColor> FanSeasonsGround::Colors(float brownBlend, int cornerX, int cornerY) const {
    const float green = 1.f - std::clamp(brownBlend, 0.f, 1.f);
    const float tint = leaf_ * 0.8f;
    TerrainColor light = TerrainColor::Lerp(TerrainColor::Lerp(BrownLight, DryLight, tint), TerrainColor::Lerp(GreenLight, OliveLight, tint), green);
    TerrainColor dark = TerrainColor::Lerp(TerrainColor::Lerp(BrownDark, DryDark, tint), TerrainColor::Lerp(GreenDark, OliveDark, tint), green);
    if (leaf_ > 0.01f) {
        float cover = 0.f;
        for (int dx = -1; dx <= 0; dx++)
            for (int dy = -1; dy <= 0; dy++) cover += LeafAt(cornerX + dx, cornerY + dy);
        const float litter = std::clamp(cover * 0.25f * 1.3f - (1.f - leaf_) * 1.3f, 0.f, 1.f);
        if (litter > 0.01f) {
            const std::uint32_t seed = static_cast<std::uint32_t>(static_cast<std::uint8_t>(cornerX) * 64 + static_cast<std::uint8_t>(cornerY)) * 2654435761u;
            const float hue = Hash01(seed) * 8.f / 9.f;
            const auto [leafLight, leafDark] = LeafColors(hue);
            light = TerrainColor::Lerp(light, leafLight, litter);
            dark = TerrainColor::Lerp(dark, leafDark, litter);
        }
    }
    const float frost = std::min(1.f, snow_ * 1.2f);
    return {TerrainColor::Lerp(light, SnowLight, frost), TerrainColor::Lerp(dark, SnowDark, frost)};
}

std::pair<TerrainColor, TerrainColor> FanSeasonsGround::LeafColors(float t) {
    const float s = t * 2.f;
    const int k = s >= 1.f ? 1 : 0;
    const float f = s - static_cast<float>(k);
    return {TerrainColor::Lerp(LeafLight[k], LeafLight[k + 1], f), TerrainColor::Lerp(LeafDark[k], LeafDark[k + 1], f)};
}

float FanSeasonsGround::LeafAt(int x, int y) const {
    return x >= 0 && x < MapSize && y >= 0 && y < MapSize ? leafMap_[static_cast<std::size_t>(x)][static_cast<std::size_t>(y)] : 0.f;
}

FanSeasonsGround::LeafMapData FanSeasonsGround::LeafMap(SimulationWorld& world, const SimsEngine::Content::ObjectRegistry* registry) {
    LeafMapData map{};
    for (int x = 0; x < MapSize; x++)
        for (int y = 0; y < MapSize; y++) {
            const float noise = LeafNoise(x, y);
            if (noise > 0.55f) map[static_cast<std::size_t>(x)][static_cast<std::size_t>(y)] = std::min(0.95f, (noise - 0.55f) / 0.45f * 1.6f);
        }
    const int reach = static_cast<int>(std::ceil(LeafRadius));
    for (XObject* item : world.WalkOrder) {
        if (item->Position.Height != 1 || item->Position.X < 0 || item->Position.Y < 0 || !IsTree(item, registry)) continue;
        const int tx = item->Position.X >> 4, ty = item->Position.Y >> 4;
        for (int dx = -reach; dx <= reach; dx++)
            for (int dy = -reach; dy <= reach; dy++) {
                const int x = tx + dx, y = ty + dy;
                if (x < 0 || x >= MapSize || y < 0 || y >= MapSize) continue;
                const float radius = LeafRadius * (0.75f + 0.5f * Hash01(static_cast<std::uint32_t>(x * 131 + y * 7919 + tx * 17 + ty)));
                const float f = (1.f - std::sqrt(static_cast<float>(dx * dx + dy * dy)) / radius) * 1.6f;
                auto& cell = map[static_cast<std::size_t>(x)][static_cast<std::size_t>(y)];
                if (f > 0.f && cell < f) cell = std::min(1.f, f);
            }
    }
    return map;
}

bool FanSeasonsGround::IsTree(XObject* item, const SimsEngine::Content::ObjectRegistry* registry) {
    if (!item->TypeRecord || registry == nullptr) return false;
    const auto entry = registry->Find(static_cast<std::uint32_t>(item->TypeRecord->Key));
    if (!entry) return false;
    const std::string file = SimsEngine::World::MaterialFiles::ToLowerInvariant(Base::Path::GetFileName(entry->Source));
    return file.find("tree") != std::string::npos && file.find("street") == std::string::npos && file.find("christmas") == std::string::npos;
}

float FanSeasonsGround::LeafNoise(int x, int y) {
    constexpr float cell = 5.f;
    const float fx = static_cast<float>(x) / cell, fy = static_cast<float>(y) / cell;
    const int ix = static_cast<int>(fx), iy = static_cast<int>(fy);
    float tx = fx - static_cast<float>(ix), ty = fy - static_cast<float>(iy);
    tx = tx * tx * (3.f - 2.f * tx);
    ty = ty * ty * (3.f - 2.f * ty);
    const auto corner = [](int cx, int cy) {
        return Hash01(static_cast<std::uint32_t>(cx) * 73856093u ^ static_cast<std::uint32_t>(cy) * 19349663u ^ 0x51EDu);
    };
    const float a = corner(ix, iy), b = corner(ix + 1, iy), c = corner(ix, iy + 1), d = corner(ix + 1, iy + 1);
    const float ab = a + (b - a) * tx, cd = c + (d - c) * tx;
    return (ab + (cd - ab) * ty) * 0.8f + 0.2f * Hash01(static_cast<std::uint32_t>(x * 131 + y * 7919));
}

float FanSeasonsGround::Hash01(std::uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352d;
    x ^= x >> 15;
    x *= 0x846ca68b;
    x ^= x >> 16;
    return static_cast<float>(x & 0xFFFF) / 65535.f;
}

}  // namespace SimsSimulation
