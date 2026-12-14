#include "SimsEngine/Formats/DrawGroup.hpp"

#include "Base/BinaryPrimitives.hpp"

namespace SimsEngine::Formats {

using Base::BinaryPrimitives::Int32BitsToSingle;

DrawGroup DrawGroup::Read(const IffFile& file, const IffChunk& chunk) {
    auto reader = file.Reader(chunk);
    const int version = reader.S16();
    int dropped = 0;
    auto images = version < 20003 ? ReadOld(reader, version, dropped) : ReadNew(reader, version);
    return DrawGroup(version, std::move(images), dropped);
}

std::vector<DrawGroupImage> DrawGroup::ReadOld(ResourceReader& reader, int version, int& dropped) {
    const int imageCount = reader.S16();
    if (imageCount < 0 || imageCount > reader.Remaining() / 4)
        throw reader.Error(std::to_string(imageCount) + " images do not fit the chunk");
    std::vector<DrawGroupImage> images;
    images.reserve(imageCount);
    for (int image = 0; image < imageCount; image++) {
        const int spriteCount = reader.S16();
        const int direction = reader.S8();
        const int zoom = reader.S8();
        if (spriteCount < 0) throw reader.Error("sprite count " + std::to_string(spriteCount) + " is negative");
        std::vector<DrawGroupSprite> sprites;
        for (int sprite = 0; sprite < spriteCount; sprite++) {
            const int type = reader.S16();
            const int id = reader.S16();
            const int frame = reader.S16();
            const std::uint32_t flags = static_cast<std::uint16_t>(reader.S16());
            const int x = reader.S16();
            const int y = reader.S16();
            const float offset1 = version > 20000 ? Int32BitsToSingle(reader.S32()) : 0.0f;
            if (type == -3)
                sprites.push_back({id, frame, x, y, flags, offset1, 0.0f, 0.0f});
            else
                dropped++;
        }
        images.push_back({direction, zoom, std::move(sprites)});
    }
    return images;
}

std::vector<DrawGroupImage> DrawGroup::ReadNew(ResourceReader& reader, int version) {
    const auto imageCount = reader.U32();
    if (std::int64_t{imageCount} > reader.Remaining() / 12)
        throw reader.Error(std::to_string(imageCount) + " images do not fit the chunk");
    const int spriteSize = version >= 20004 ? 32 : 24;
    std::vector<DrawGroupImage> images;
    images.reserve(imageCount);
    for (std::uint32_t image = 0; image < imageCount; image++) {
        const auto direction = static_cast<int>(reader.U32());
        const auto zoom = static_cast<int>(reader.U32());
        const auto spriteCount = reader.U32();
        if (std::int64_t{spriteCount} > reader.Remaining() / spriteSize)
            throw reader.Error(std::to_string(spriteCount) + " sprites do not fit the chunk");
        std::vector<DrawGroupSprite> sprites;
        sprites.reserve(spriteCount);
        for (std::uint32_t sprite = 0; sprite < spriteCount; sprite++) {
            const auto id = static_cast<int>(reader.U32());
            const auto frame = static_cast<int>(reader.U32());
            const auto x = reader.S32();
            const auto y = reader.S32();
            const float offset1 = Int32BitsToSingle(reader.S32());
            const auto flags = reader.U32();
            float offset2 = 0.0f, offset3 = 0.0f;
            if (version >= 20004) {
                offset2 = Int32BitsToSingle(reader.S32());
                offset3 = Int32BitsToSingle(reader.S32());
            }
            sprites.push_back({id, frame, x, y, flags, offset1, offset2, offset3});
        }
        images.push_back({direction, zoom, std::move(sprites)});
    }
    return images;
}

}  // namespace SimsEngine::Formats
