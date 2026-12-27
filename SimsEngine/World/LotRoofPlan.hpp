#pragma once

#include <cmath>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "Base/FloatClass.hpp"
#include "SimsEngine/Formats/IffFile.hpp"

namespace SimsEngine::World {

enum class AutoRoofStyle : std::uint8_t {
    Classic = 0,
    Gable = 1,
    None = 2,
};

enum class RoofTrim : std::uint8_t {
    None = 0,
    Thin = 1,
    Medium = 2,
    Thick = 3,
};

enum class RoofTrimColor : std::uint8_t {
    Matching = 0,
    White = 1,
};

enum class RoofEdge : std::uint8_t {
    None = 0,
    Matching = 1,
    White = 2,
};

// RoofTrimExtensions
inline float Depth(RoofTrim trim) {
    switch (trim) {
        case RoofTrim::Thin: return 0.08f;
        case RoofTrim::Medium: return 0.15f;
        case RoofTrim::Thick: return 0.25f;
        default: return 0.0f;
    }
}

enum class RoofShape : std::uint8_t {
    Gable = 0,
    Hip = 1,
    Shed = 2,
    Dormer = 3,
};

struct DrawnRoof {
    int Level = 0;
    int X = 0;
    int Y = 0;
    int Width = 0;
    int Depth = 0;
    RoofShape Shape = RoofShape::Gable;
    int Facing = 0;
    std::optional<float> Pitch = std::nullopt;
    std::uint32_t Window = 0;
    std::optional<float> Rise = std::nullopt;
    std::optional<RoofEdge> Edge = std::nullopt;
    bool Baked = false;

    bool SamePlace(const DrawnRoof& other) const {
        return Level == other.Level && X == other.X && Y == other.Y && Width == other.Width && Depth == other.Depth &&
               Shape == other.Shape && Facing == other.Facing;
    }

    int Right() const { return X + Width; }
    int Bottom() const { return Y + Depth; }

    bool Overlaps(int x, int y, int width, int depth) const {
        return X < x + width && x < Right() && Y < y + depth && y < Bottom();
    }

    bool Covers(int x, int y) const { return x >= X && x < Right() && y >= Y && y < Bottom(); }

    static int DefaultFacing(RoofShape shape, int width, int depth) {
        return shape == RoofShape::Shed ? (depth > width ? 1 : 2) : depth > width ? 1 : 0;
    }

    static int FacingCount(RoofShape shape) { return shape == RoofShape::Shed ? 4 : 2; }

    // Record equality: EqualityComparer<float?> holds NaN equal to NaN.
    friend bool operator==(const DrawnRoof& a, const DrawnRoof& b) {
        const auto same = [](const std::optional<float>& left, const std::optional<float>& right) {
            if (left.has_value() != right.has_value()) return false;
            return !left || *left == *right || (Base::IsNaN(*left) && Base::IsNaN(*right));
        };
        return a.SamePlace(b) && same(a.Pitch, b.Pitch) && a.Window == b.Window && same(a.Rise, b.Rise) &&
               a.Edge == b.Edge && a.Baked == b.Baked;
    }
};

class LotRoofPlan {
public:
    static constexpr Formats::ResourceType ChunkType = Formats::ResourceType::Parse("PBRf");

private:
    static constexpr Formats::ResourceType SelectionChunkType = Formats::ResourceType::Parse("PBRs");
    static constexpr Formats::ResourceType ErasingChunkType = Formats::ResourceType::Parse("PBRe");
    static constexpr Formats::ResourceType GhostChunkType = Formats::ResourceType::Parse("PBRg");

public:
    static constexpr std::uint16_t ChunkId = 1;
    static constexpr int MaxRoofs = 512;

private:
    static constexpr std::uint8_t Version = 3;

public:
    static constexpr RoofTrim DefaultTrim = RoofTrim::Medium;

private:
    static constexpr std::uint8_t BakedFlag = 0x80;
    static constexpr int EntrySize = 14;
    static constexpr float RiseSteps = 50.0f;
    static constexpr float PitchSteps = 50.0f;

    std::vector<DrawnRoof> roofs;

    LotRoofPlan(AutoRoofStyle auto_, RoofTrim trim, RoofTrimColor trimColor, std::vector<DrawnRoof> roofs_)
        : roofs(std::move(roofs_)), auto__(auto_), trim_(trim), trimColor_(trimColor) {}

public:
    AutoRoofStyle Auto() const { return auto__; }

    AutoRoofStyle Shown() const;

    RoofTrim Trim() const { return trim_; }

    RoofTrimColor TrimColor() const { return trimColor_; }

    const std::vector<DrawnRoof>& Roofs() const { return roofs; }

    bool IsDefault() const {
        return auto__ == AutoRoofStyle::Classic && trim_ == DefaultTrim && trimColor_ == RoofTrimColor::Matching &&
               roofs.empty();
    }

    std::vector<DrawnRoof> OnLevel(int level) const;

    static LotRoofPlan Read(const Formats::IffFile& lot);

    static bool IsValid(const DrawnRoof& roof);

    Formats::IffFile WriteTo(const Formats::IffFile& lot) const;

    bool SetAuto(AutoRoofStyle style);

    bool SetTrim(RoofTrim trim);

    bool SetTrimColor(RoofTrimColor color);

    bool Add(const DrawnRoof& roof);

    bool Remove(const DrawnRoof& roof);

    std::optional<DrawnRoof> Find(const DrawnRoof& place) const;

    int Bake(const std::vector<DrawnRoof>& generated);

    static Formats::IffFile WithSelection(const Formats::IffFile& lot, const DrawnRoof& roof);

    static Formats::IffFile WithGhost(const Formats::IffFile& lot, const DrawnRoof& roof);

    static std::optional<DrawnRoof> Ghost(const Formats::IffFile& lot);

    static Formats::IffFile WithErasing(const Formats::IffFile& lot, const std::vector<DrawnRoof>& doomed);

    static std::vector<DrawnRoof> Erasing(const Formats::IffFile& lot);

    static std::optional<DrawnRoof> Selection(const Formats::IffFile& lot);

    int Erase(int level, int x, int y, int width, int depth);

    std::vector<DrawnRoof> Overlapping(int level, int x, int y, int width, int depth) const;

    std::optional<DrawnRoof> DormerAt(int level, int x, int y) const;

    bool Replace(const DrawnRoof& old, const DrawnRoof& updated);

    LotRoofPlan Clone() const { return LotRoofPlan(auto__, trim_, trimColor_, roofs); }

private:
    AutoRoofStyle auto__;
    RoofTrim trim_;
    RoofTrimColor trimColor_;
};

}  // namespace SimsEngine::World
