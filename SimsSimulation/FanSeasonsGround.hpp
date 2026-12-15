#pragma once

// FanSeasonsGround.cs: the seasonal tint of the terrain (snow and fallen leaves).
#include <array>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsSimulation/TerrainColors.hpp"

namespace SimsSimulation {

class FanSeasonsGround {
public:
    static constexpr int MapSize = 64;

    std::string Key() const { return KeyOf(snow_, leaf_); }
    static std::optional<std::string> KeyFor(SimsEngine::Simulation::SimulationWorld* world, std::int16_t house, bool presented);
    static std::unique_ptr<FanSeasonsGround> For(SimsEngine::Simulation::SimulationWorld* world, const SimsEngine::Content::ObjectRegistry* registry,
                                                 std::int16_t house, bool presented);
    std::pair<TerrainColor, TerrainColor> Colors(float brownBlend, int cornerX, int cornerY) const;

private:
    using LeafMapData = std::array<std::array<float, MapSize>, MapSize>;
    FanSeasonsGround(float snow, float leaf, LeafMapData leafMap) : snow_(snow), leaf_(leaf), leafMap_(leafMap) {}
    static std::string KeyOf(float snow, float leaf);
    static std::optional<std::pair<float, float>> Amounts(SimsEngine::Simulation::SimulationWorld* world, std::int16_t house, bool presented);
    static std::pair<TerrainColor, TerrainColor> LeafColors(float t);
    float LeafAt(int x, int y) const;
    static LeafMapData LeafMap(SimsEngine::Simulation::SimulationWorld& world, const SimsEngine::Content::ObjectRegistry* registry);
    static bool IsTree(SimsEngine::Simulation::XObject* item, const SimsEngine::Content::ObjectRegistry* registry);
    static float LeafNoise(int x, int y);
    static float Hash01(std::uint32_t x);

    float snow_, leaf_;
    LeafMapData leafMap_;
};

}  // namespace SimsSimulation
