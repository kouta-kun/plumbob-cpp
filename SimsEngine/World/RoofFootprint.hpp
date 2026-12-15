#pragma once

#include <optional>
#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/World/LotRoofPlan.hpp"

namespace SimsEngine::World {

class RoofFootprint {
public:
    // One rectangle of a cover, and which way its ridge runs.
    struct Rect {
        int X = 0;
        int Y = 0;
        int Width = 0;
        int Depth = 0;
        int Facing = 0;
        friend bool operator==(const Rect&, const Rect&) = default;
    };

    struct Piece {
        int X = 0;
        int Y = 0;
        int Width = 0;
        int Depth = 0;
        int Facing = 0;
        bool Hip = false;
        friend bool operator==(const Piece&, const Piece&) = default;
    };

    static std::vector<DrawnRoof> AutoRoofs(const Formats::IffFile& lot, int level,
                                            const std::vector<Simulation::XObject*>& objects, AutoRoofStyle style,
                                            const std::optional<std::vector<bool>>& upperFloors = std::nullopt);

    static void WrapBays(std::vector<Piece>& pieces);

    static std::vector<Rect> Cover(const std::vector<bool>& mask, int size,
                                   const std::optional<std::vector<bool>>& blocked = std::nullopt);
};

}  // namespace SimsEngine::World
