#pragma once

#include <optional>
#include <cstdint>
#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"

namespace SimsEngine::Formats {

struct IndexedFrame {
    std::int16_t BoundsLeft = 0;
    std::int16_t BoundsTop = 0;
    int Width = 0;
    int Height = 0;
    std::vector<std::uint8_t> Indices;
    std::vector<std::uint8_t> Opaque;  // bool[]

    bool WritesOutside = false;
};

class Sprite {
public:
    static Sprite Read(const IffFile& file, const IffChunk& chunk);

    int PaletteId() const { return paletteId_; }
    std::uint32_t Version() const { return version_; }
    bool BigEndian() const { return bigEndian_; }
    int Sets() const { return sets_; }
    const std::vector<IndexedFrame>& Frames() const { return frames_; }

private:
    Sprite(std::uint32_t version, bool bigEndian, int paletteId, int sets, std::vector<IndexedFrame> frames)
        : version_(version), bigEndian_(bigEndian), paletteId_(paletteId), sets_(sets), frames_(std::move(frames)) {}
    static IndexedFrame ReadFrame(ResourceReader& reader, bool bigEndian);

    std::uint32_t version_;
    bool bigEndian_;
    int paletteId_;
    int sets_;
    std::vector<IndexedFrame> frames_;
};

// SPR2 alpha values are 5-bit (0..31).
struct DepthFrame {
    int Width = 0;
    int Height = 0;
    std::uint32_t Flags = 0;
    std::uint16_t PaletteId = 0;
    std::uint16_t TransparentIndex = 0;
    std::int16_t X = 0;
    std::int16_t Y = 0;
    std::vector<std::uint8_t> Indices;
    std::vector<std::uint8_t> Depth;
    std::vector<std::uint8_t> Alpha;
    bool WritesOutside = false;
};

class DepthSprite {
public:
    static DepthSprite Read(const IffFile& file, const IffChunk& chunk);

    std::uint32_t Version() const { return version_; }
    int PaletteId() const { return paletteId_; }
    const std::vector<DepthFrame>& Frames() const { return frames_; }
    bool ReadBySimsExe() const { return version_ == 1000; }

private:
    DepthSprite(std::uint32_t version, int paletteId, std::vector<DepthFrame> frames)
        : version_(version), paletteId_(paletteId), frames_(std::move(frames)) {}
    static std::optional<DepthSprite> ReadInPieces(const IffFile& file, const IffChunk& chunk);
    static DepthFrame ReadFrame(ResourceReader& reader);
    static void Align(ResourceReader& reader);

    std::uint32_t version_;
    int paletteId_;
    std::vector<DepthFrame> frames_;
};

}  // namespace SimsEngine::Formats
