#pragma once

// SimPortrait.cs: renders the posed head meshes into the small portrait and speech pictures.
#include <tuple>
#include <vector>

#include "Base/Memory.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsSimulation/AvatarSceneGeometry.hpp"

namespace SimsSimulation {

class SimPortrait {
public:
    static constexpr int PieHeadWidth = 128, PieHeadHeight = 128;
    using Meshes = std::vector<AvatarSceneGeometry::PosedHeadMesh>;

    static Base::Bytes FaceBitmap(const Meshes& meshes);
    static SimsEngine::Formats::IffFile WithPortraits(SimsEngine::Formats::IffFile iff, const Meshes& meshes);
    static Base::Bytes PieHeadPreview(const Meshes& meshes, float yaw, float pitch, int resolutionScale = 1);
    // (Width, Height, Rgba)
    static std::tuple<int, int, Base::Bytes> SpeechIcon(const Meshes& meshes, int size = 16);
};

}  // namespace SimsSimulation
