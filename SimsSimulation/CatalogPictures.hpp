#pragma once

// Catalog pictures made ahead (no C# counterpart): <game>/CatalogPictures.bin, which tools/index writes for the PS2
// disc with the pictures the catalog pages would make. A game folder without the file has every picture made as it is
// asked for, and so does a picture the file does not have (custom content).
//
// The file: "SCP1", a count, that many records (key hash, offset) sorted by hash, then the pictures. An offset of 0 is
// an item that has no picture.
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "Base/Json.hpp"
#include "Base/Memory.hpp"

namespace SimsSimulation::CatalogPictures {

inline constexpr std::string_view FileName = "CatalogPictures.bin";
inline constexpr std::string_view Magic = "SCP1";
inline constexpr std::size_t HeaderSize = 8, RecordSize = 12;
// A picture: width and height (16 bits each), columns, flags, two zero bytes, the data's size (32 bits), then the data,
// deflated: RGBA, or what Base::PaletteImage::Pack makes of it.
inline constexpr std::size_t PictureHeaderSize = 12;
inline constexpr std::uint8_t HasAlpha = 1, Palettized = 2;

inline std::uint64_t Hash(std::string_view key) {  // FNV-1a
    std::uint64_t hash = 0xcbf29ce484222325u;
    for (const char c : key) hash = (hash ^ static_cast<std::uint8_t>(c)) * 0x100000001b3u;
    return hash;
}

struct Picture {
    int Width = 0, Height = 0;
    bool Alpha = false;
    Base::Bytes Rgba;  // as SimsBitmap decodes the bitmap the picture was made from
};

// The reference ({ file, columns, rows }, or null for no picture) stored for `key`; nothing when the game folder has none.
std::optional<Base::Json> Find(const std::string& game, const std::string& key);
// The picture a reference of Find's names; nothing when `file` is not such a name (then it is a file of the session's).
std::optional<Picture> Read(const std::string& file);

// While set, every picture is made and passed on: how the file is made.
using Recorder = std::function<void(const std::string& key, const Base::Json& reference)>;
void Record(Recorder recorder);
void Recorded(const std::string& key, const Base::Json& reference);
bool Recording();

// The stored picture of `key`, else what `make` returns.
template <class F>
Base::Json Get(const std::optional<std::string>& game, const std::string& key, F&& make) {
    if (!Recording() && game)
        if (auto found = Find(*game, key)) return std::move(*found);
    Base::Json made = make();
    if (Recording()) Recorded(key, made);
    return made;
}

}  // namespace SimsSimulation::CatalogPictures
