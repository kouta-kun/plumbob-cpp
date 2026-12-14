#pragma once

// The ObjectPosition record of Simulation/WorldEntities.cs and the LotCoordinateBounds record declared there.
namespace SimsEngine::Simulation {

struct ObjectPosition {
    int X = 0;
    int Y = 0;
    int Height = 0;
    friend bool operator==(const ObjectPosition&, const ObjectPosition&) = default;
};

struct LotCoordinateBounds {
    int MinX = 0;
    int MaxX = 0;
    int MinY = 0;
    int MaxY = 0;
    friend bool operator==(const LotCoordinateBounds&, const LotCoordinateBounds&) = default;
};

}  // namespace SimsEngine::Simulation
