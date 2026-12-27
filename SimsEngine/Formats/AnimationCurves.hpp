#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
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

// A curve file as read, which is a fraction of the size of its decoded curves (no C# counterpart).
struct PackedCurves {
    Base::ReadOnlyMemory Data;
    std::string Source;
    int TranslationFrames = 0, RotationFrames = 0;
    PackedCurves() = default;
    PackedCurves(Base::ReadOnlyMemory data, std::string source, int translationFrames, int rotationFrames)
        : Data(std::move(data)), Source(std::move(source)), TranslationFrames(translationFrames), RotationFrames(rotationFrames) {}
    PackedCurves(const PackedCurves&) = delete;
    ~PackedCurves();  // forgets its decoded curves

    // The decoded curves, made again if they have been dropped. Those of files used in the last RecentMilliseconds all
    // stay (a smaller cache would decode them again every frame); older ones only while everything fits in Budget, the
    // longest unused going first. The caller's pointer keeps its own alive whatever happens to the cache.
    std::shared_ptr<const AnimationCurves> Decode() const;

    static std::size_t Budget;  // bytes of decoded curves
    static constexpr std::uint32_t RecentMilliseconds = 2000;
    // Drops every decoded curve. It neither allocates nor waits, for when memory has run out (ps2/oom.hpp).
    static void ReleaseDecoded();
};

}  // namespace SimsEngine::Formats
