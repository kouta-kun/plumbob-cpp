#pragma once

// Wall and floor art made ahead (no C# counterpart): <game>/ArtPictures.bin, which tools/index writes for the PS2 disc
// from the game's sprites at the medium zoom, as the GS draws them: each wall pattern's art and each wall style's mask
// (the GS puts the two together as it draws), the fences whole (their rims are softened), and the floors. What the file
// does not have (custom content, a fence object's own masks) is composed as it is asked for.
//
// The file: "SAP1", a count, that many records (name hash 64 bits, offset, pictures) sorted by hash, then for each name
// its pictures' records (variant, offset, size, width and height of the art, 16 bits each) sorted by variant and the
// pictures (Base/GsImage.hpp, at the size stored: half the art's) that no name before it has.
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "Base/Memory.hpp"

namespace SimsSimulation::ArtPictures {

inline constexpr std::string_view FileName = "ArtPictures.bin";
inline constexpr std::string_view Magic = "SAP1";
inline constexpr std::size_t HeaderSize = 8, NameSize = 16, RecordSize = 16;

// The name of a sprite's pictures: 'a'rt, 'm'ask, 'w'hole fence or 'f'loor, the file it is in (without folders, lower case), the chunk.
std::string Name(char kind, std::string_view source, int sprite);
// A wall's picture among those of its sprite. `frame` below 4.
inline std::uint32_t WallVariant(int mask, int frame, bool sealed) {
    return static_cast<std::uint32_t>(mask) | static_cast<std::uint32_t>(frame) << 16 |
           static_cast<std::uint32_t>(sealed) << 18;
}
// A mask's picture among those of its sprite: it is made for art of one size.
inline std::uint32_t MaskVariant(int frame, int width, int height) {
    return static_cast<std::uint32_t>(frame) | static_cast<std::uint32_t>(width) << 2 |
           static_cast<std::uint32_t>(height) << 16;
}

struct Picture {
    int Width = 0, Height = 0;  // of the art
    std::shared_ptr<const Base::Bytes> Gs;
};
// The pictures last asked for are kept (a scene built again asks for them again, and the disc is slow to seek).
std::optional<Picture> Find(const std::string& game, const std::string& name, std::uint32_t variant);
// Lets go of those. Safe inside an allocation that found no memory.
void Release();

class Writer {
public:
    void Add(const std::string& name, std::uint32_t variant, int width, int height, const Base::Bytes& picture);
    Base::Bytes Finish() const;
    std::size_t Pictures() const;

private:
    struct Entry {
        int Width, Height;
        const Base::Bytes* Data;
    };
    std::map<std::uint64_t, std::map<std::uint32_t, Entry>> names_;
    std::map<Base::Bytes, char> pictures_;  // each kept once
};

}  // namespace SimsSimulation::ArtPictures
