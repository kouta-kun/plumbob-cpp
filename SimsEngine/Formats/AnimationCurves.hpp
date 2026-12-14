#pragma once

#include <string>
#include <vector>

#include "Base/Memory.hpp"
#include "SimsEngine/Formats/ResourceReader.hpp"

namespace SimsEngine::Formats {

struct AnimationCurves {
    std::vector<float> Translations;
    std::vector<float> Rotations;
};

class AnimationCurveFile {
public:
    static constexpr int MaximumFrames = 10'000'000;

    static AnimationCurves Read(const Base::ReadOnlyMemory& data, const std::string& source, int translationFrames,
                                int rotationFrames);

private:
    static std::vector<float> BuildDeltaTable();
    static std::vector<float> DecodeChannels(ResourceReader& reader, int frames, int channels);
};

}  // namespace SimsEngine::Formats
