#pragma once

#include <cmath>

#include "Base/Numerics.hpp"

namespace SimsSimulation {

struct AvatarCoordinates {
    static Base::Vector3 RootTranslation(float lotX, float lotY, float altitude) { return {lotY, altitude, lotX}; }
    static float ElevationSample(float rootFtile) { return std::trunc(rootFtile + 0.5f) / 16.0f; }
    static Base::Vector3 ToLot(Base::Vector3 sourceWorld) { return {sourceWorld.Z, sourceWorld.X, sourceWorld.Y}; }
};

}  // namespace SimsSimulation
