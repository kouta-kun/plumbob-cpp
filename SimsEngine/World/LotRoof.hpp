#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"

namespace SimsEngine::World {

class LotRoof {
public:
    static constexpr float DefaultPitch = 0.5f;
    static constexpr float MaxPitch = 2.0f;

private:
    static constexpr float Epsilon = 9.999999974752427e-07f;

    LotRoof(float pitch, std::string style, bool present)
        : pitch_(pitch), style_(std::move(style)), present_(present) {}

public:
    float Pitch() const { return pitch_; }

    const std::string& Style() const { return style_; }

    bool Present() const { return present_; }

private:
    static const Formats::IffChunk* HouseChunk(const Formats::IffFile& lot);

public:
    static LotRoof Read(const Formats::IffFile& lot);

    bool SetPitch(float pitch);

    bool SetStyle(const std::string& style);

    static std::vector<std::string> Styles(const std::string& game);

    static std::optional<std::string> MaterialPath(const std::string& game, const std::string& style);

    Formats::IffFile WriteTo(const Formats::IffFile& lot) const;

private:
    float pitch_;
    std::string style_;
    bool present_;
};

}  // namespace SimsEngine::World
