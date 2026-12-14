#pragma once

#include <cstdint>
#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"

namespace SimsEngine::Formats {

struct DrawGroupSprite {
    int SpriteId = 0;
    int Frame = 0;
    int X = 0;
    int Y = 0;
    std::uint32_t Flags = 0;
    float Offset1 = 0;
    float Offset2 = 0;
    float Offset3 = 0;
    friend bool operator==(const DrawGroupSprite&, const DrawGroupSprite&) = default;
};

struct DrawGroupImage {
    int Direction = 0;
    int Zoom = 0;
    std::vector<DrawGroupSprite> Sprites;
};

class DrawGroup {
public:
    static DrawGroup Read(const IffFile& file, const IffChunk& chunk);

    int Version() const { return version_; }
    const std::vector<DrawGroupImage>& Images() const { return images_; }
    int DroppedSprites() const { return droppedSprites_; }

private:
    DrawGroup(int version, std::vector<DrawGroupImage> images, int droppedSprites)
        : version_(version), images_(std::move(images)), droppedSprites_(droppedSprites) {}
    static std::vector<DrawGroupImage> ReadOld(ResourceReader& reader, int version, int& dropped);
    static std::vector<DrawGroupImage> ReadNew(ResourceReader& reader, int version);

    int version_;
    std::vector<DrawGroupImage> images_;
    int droppedSprites_;
};

}  // namespace SimsEngine::Formats
