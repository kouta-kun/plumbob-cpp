#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/World/LotWalls.hpp"

namespace SimsEngine::World {

class RoomMap;

class LotFoundation {
public:
    static constexpr Formats::ResourceType ChunkType = Formats::ResourceType::Parse("PBFd");
    static constexpr std::uint16_t ChunkId = 1;
    static constexpr float UnitHeight = 7.5f;
    static constexpr int DefaultUnits = 4;
    static constexpr std::uint16_t DefaultPattern = 21;
    static constexpr std::array<int, 3> HeightChoices{2, 4, 6};
    static constexpr float Height = DefaultUnits * UnitHeight;

private:
    static constexpr std::uint8_t Version = 3;
    static constexpr std::uint8_t Raised = 1;
    static constexpr std::uint8_t StepsBase = 0x10;
    static constexpr std::uint8_t HalfBase = 0x20;
    static constexpr int TileCount = LotWalls::Size * LotWalls::Size;

public:
    // (Dx, Dy)
    static constexpr std::array<std::pair<int, int>, 4> Directions{{{-1, 0}, {0, -1}, {1, 0}, {0, 1}}};

    static constexpr int StepsSide = 4;

    static LotFoundation Empty();
    static LotFoundation Read(const Formats::IffFile& lot);
    Formats::IffFile WriteTo(const Formats::IffFile& lot) const;
    LotFoundation Clone() const;
    bool Any() const;
    int Revision() const { return revision_; }
    // The C# returns `this` when nothing overhangs; here that is a copy of this.
    LotFoundation WithOverhangs(const RoomMap* groundRooms,
                                const std::function<bool(int, int)>& builtAbove = nullptr) const;
    std::vector<std::uint16_t> Patterns() const;
    bool IsFoundation(int x, int y) const;
    bool IsWholeFoundation(int x, int y) const;
    int RaisedHalf(int x, int y) const;
    int Units(int x, int y) const;
    std::uint16_t Pattern(int x, int y) const;
    std::uint16_t SidePattern(int x, int y, int side) const;
    bool SetSidePattern(int x, int y, int side, std::uint16_t pattern);
    static int DiagonalSide(int half);
    bool Matches(int x, int y, int height, std::uint16_t pattern) const;
    float TileHeight(int x, int y) const;
    static int StepCount(int height);
    static bool InHalf(int half, float fx, float fy);
    static bool HalfTouches(int half, int direction);
    bool RaisedAtEdge(int x, int y, int direction) const;
    float HalfLift(int x, int y, int half) const;
    bool IsSteps(int x, int y) const;
    bool Occupies(int x, int y) const;
    int StepsDirection(int x, int y) const;
    void SetFoundation(int x, int y, bool raised, int height = DefaultUnits, std::uint16_t pattern = DefaultPattern);
    void SetHalfFoundation(int x, int y, int half, int height = DefaultUnits, std::uint16_t pattern = DefaultPattern);
    void SetSteps(int x, int y, int direction);
    float TileLift(int x, int y, float fx, float fy) const;
    static float StepFraction(float rise, int height);
    float PointLift(float x, float y) const;
    float TileTopLift(int x, int y) const;
    float VertexLift(int x, int y) const;
    float WallObjectLift(int x, int y, int direction, int placement) const;
    float EdgeLift(int ax, int ay, int bx, int by) const;
    bool EdgeBlocked(int ax, int ay, int bx, int by) const;

private:
    LotFoundation(std::vector<std::uint8_t> tiles, std::vector<std::uint8_t> units, std::vector<std::uint16_t> patterns)
        : tiles_(std::move(tiles)), units_(std::move(units)), patterns_(std::move(patterns)) {}

    static std::uint16_t Valid(std::uint16_t pattern);
    std::uint8_t Value(int x, int y) const;
    float EdgeTop(int x, int y, int direction) const;
    void Set(int x, int y, std::uint8_t value, int height, std::uint16_t pattern);
    static int DirectionBetween(int ax, int ay, int bx, int by);
    bool StepsLeadTo(int sx, int sy, int fx, int fy) const;
    bool StepsSideBlocked(int sx, int sy, int ox, int oy) const;
    static bool InBounds(int x, int y);

    std::vector<std::uint8_t> tiles_;
    std::vector<std::uint8_t> units_;
    std::vector<std::uint16_t> patterns_;
    int revision_ = 0;
    mutable int anyRevision_ = -1;  // Any() scans the whole lot, and every placement test asks
    mutable bool any_ = false;
};

}  // namespace SimsEngine::World
