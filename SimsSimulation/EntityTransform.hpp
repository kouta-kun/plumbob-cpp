#pragma once

#include <vector>

#include "SimsEngine/Simulation/LotGeometry.hpp"

namespace SimsSimulation {

struct EntityTransform {
    static constexpr float StoryHeight = 2.95f;
    static float StoryBase(int level) {
        return static_cast<float>(SimsEngine::Simulation::LotGeometry::Elevation(level)) * StoryHeight;
    }
    static bool Below(int level, int otherLevel) {
        return SimsEngine::Simulation::LotGeometry::Elevation(level) <
               SimsEngine::Simulation::LotGeometry::Elevation(otherLevel);
    }
    static bool LevelHidden(int level, int viewLevel) {
        return level < 1 || level > SimsEngine::Simulation::LotGeometry::MaxSupportedStories || Below(viewLevel, level);
    }
    static int SliceLevel(int level, int viewLevel) { return Below(viewLevel, level) ? viewLevel : level; }
    static std::vector<int> DrawnLevels(int viewLevel, bool buriedBasement) {
        using SimsEngine::Simulation::LotGeometry;
        std::vector<int> levels;
        const bool viewingBasement = LotGeometry::IsBasement(viewLevel);
        if (viewingBasement || buriedBasement) levels.push_back(LotGeometry::BasementLevel);
        if (viewingBasement) return levels;
        for (int level = 1; level <= viewLevel; level++) levels.push_back(level);
        return levels;
    }
};

}  // namespace SimsSimulation
