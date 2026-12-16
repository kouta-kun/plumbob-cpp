#pragma once

// BuildBrushes.cs: so far only BuildableArea, which the build grid needs. The brushes are not ported yet.
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "Base/Json.hpp"

namespace SimsSDL {

class BuildableArea {
public:
    static std::optional<BuildableArea> Create(int width, int height, std::vector<std::uint8_t> tiles);
    // From a state's "width", "height" and the array named; nothing if one is missing or mistyped.
    static std::optional<BuildableArea> Create(const Base::Json& state, std::string_view key = "buildable");

    int Width() const { return width_; }
    int Height() const { return height_; }
    bool Contains(int x, int y) const {
        return x >= 0 && y >= 0 && x < width_ && y < height_ && tiles_[static_cast<std::size_t>(y * width_ + x)] != 0;
    }

    friend bool operator==(const BuildableArea&, const BuildableArea&) = default;

private:
    int width_ = 0, height_ = 0;
    std::vector<std::uint8_t> tiles_;
};

}  // namespace SimsSDL
