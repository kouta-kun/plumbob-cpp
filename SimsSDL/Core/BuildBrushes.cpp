#include "SimsSDL/Core/BuildBrushes.hpp"

#include <string>

namespace SimsSDL {

std::optional<BuildableArea> BuildableArea::Create(int width, int height, std::vector<std::uint8_t> tiles) {
    if (width <= 0 || height <= 0 ||
        static_cast<long long>(tiles.size()) != static_cast<long long>(width) * height)
        return std::nullopt;
    BuildableArea area;
    area.width_ = width;
    area.height_ = height;
    area.tiles_ = std::move(tiles);
    return area;
}

std::optional<BuildableArea> BuildableArea::Create(const Base::Json& state, std::string_view key) {
    const auto whole = [&](std::string_view name) -> std::optional<int> {
        const auto* value = state.Find(name);
        return value && value->kind() == Base::Json::Kind::Number ? value->TryInt32() : std::nullopt;
    };
    const auto width = whole("width"), height = whole("height");
    const auto* array = state.Find(key);
    if (!width || !height || !array || !array->IsArray()) return std::nullopt;
    std::vector<std::uint8_t> tiles;
    for (const auto& item : array->Items()) {
        if (item.kind() == Base::Json::Kind::True) tiles.push_back(1);
        else if (item.kind() == Base::Json::Kind::False) tiles.push_back(0);
        else return std::nullopt;
    }
    return Create(*width, *height, std::move(tiles));
}

}  // namespace SimsSDL
