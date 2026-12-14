#include "SimsEngine/Formats/Palette.hpp"

namespace SimsEngine::Formats {

Palette Palette::Read(const IffFile& file, const IffChunk& chunk) {
    auto reader = file.Reader(chunk);
    const auto version = reader.U32();
    const auto count = reader.U32();
    reader.Bytes(8);
    if (std::int64_t{count} > reader.Remaining() / 3)
        throw reader.Error(std::to_string(count) + " colours do not fit the chunk");
    std::vector<PaletteColor> colors(count);
    for (auto& color : colors) {
        const auto rgb = reader.Bytes(3);
        color = {rgb[0], rgb[1], rgb[2]};
    }
    return Palette(version, std::move(colors));
}

}  // namespace SimsEngine::Formats
