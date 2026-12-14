#include "SimsEngine/Formats/AnimationCurves.hpp"

#include "Base/BinaryPrimitives.hpp"

namespace SimsEngine::Formats {

AnimationCurves AnimationCurveFile::Read(const Base::ReadOnlyMemory& data, const std::string& source,
                                         int translationFrames, int rotationFrames) {
    if (translationFrames < 0 || translationFrames > MaximumFrames || rotationFrames < 0 || rotationFrames > MaximumFrames)
        throw ResourceFormatException(source, std::nullopt, 0,
                                      "frame counts " + std::to_string(translationFrames) + " and " +
                                          std::to_string(rotationFrames) + " are outside 0 to " +
                                          std::to_string(MaximumFrames));
    ResourceReader reader(data, source);
    auto translations = DecodeChannels(reader, translationFrames, 3);
    auto rotations = DecodeChannels(reader, rotationFrames, 4);
    if (reader.Remaining() != 0)
        throw reader.Error(std::to_string(reader.Remaining()) + " bytes are left after " +
                           std::to_string(translationFrames) + " translation and " + std::to_string(rotationFrames) +
                           " rotation frames");
    return AnimationCurves{std::move(translations), std::move(rotations)};
}

std::vector<float> AnimationCurveFile::BuildDeltaTable() {
    constexpr float step = 1.0f / 252.0f;
    std::vector<float> table(254);
    for (int index = 0; index < 253; index++) {
        const float x = static_cast<float>(index) * step + static_cast<float>(index) * step - 1.0f;
        const float sign = x >= 0.0f ? 1.0f : -1.0f;
        table[index] = sign * x * x * x * x * 0.1f;
    }
    return table;
}

std::vector<float> AnimationCurveFile::DecodeChannels(ResourceReader& reader, int frames, int channels) {
    static const std::vector<float> deltaTable = BuildDeltaTable();
    struct {
        float Value = 0;
        int Hold = 0;
    } state;
    std::vector<float> output(static_cast<std::size_t>(frames) * channels);
    for (int channel = 0; channel < channels; channel++) {
        for (int frame = 0; frame < frames; frame++) {
            if (state.Hold > 0) {
                state.Hold--;
            } else {
                const auto code = reader.U8();
                if (code == 0xFF)
                    state.Value = Base::BinaryPrimitives::ReadSingleLittleEndian(reader.Bytes(4));
                else if (code == 0xFE)
                    state.Hold = reader.U16();
                else
                    state.Value += deltaTable[code];
            }
            output[static_cast<std::size_t>(frame) * channels + channel] = state.Value;
        }
    }
    return output;
}

}  // namespace SimsEngine::Formats
