#include "SimsEngine/World/LotFoundation.hpp"

#include <algorithm>
#include <cmath>
#include <deque>
#include <optional>
#include <set>
#include <unordered_set>

#include "Base/BinaryPrimitives.hpp"
#include "SimsEngine/World/FoundationTool.hpp"
#include "SimsEngine/World/LotSupport.hpp"
#include "SimsEngine/World/RoomMap.hpp"

namespace SimsEngine::World {

using Formats::IffFile;
using LotSupport::At;
using LotSupport::Max;
namespace BinaryPrimitives = Base::BinaryPrimitives;

namespace {
bool IsHeightChoice(int height) {
    return std::find(LotFoundation::HeightChoices.begin(), LotFoundation::HeightChoices.end(), height) !=
           LotFoundation::HeightChoices.end();
}
}  // namespace

LotFoundation LotFoundation::Empty() {
    return LotFoundation(std::vector<std::uint8_t>(TileCount), std::vector<std::uint8_t>(TileCount),
                         std::vector<std::uint16_t>(TileCount * 4));
}

LotFoundation LotFoundation::Read(const IffFile& lot) {
    auto result = Empty();
    const auto* chunk = lot.Find(ChunkType, ChunkId);
    if (!chunk) return result;
    const auto memory = chunk->Data();
    const auto data = memory.Span();
    if (data.size() < 1 + TileCount || (data[0] != 1 && data[0] != 2 && data[0] != Version)) return result;
    const bool detailed = data[0] >= 2 && data.size() >= 1 + TileCount * 4;
    const bool perSide = data[0] == Version && data.size() >= 1 + TileCount * 10;
    for (int i = 0; i < TileCount; i++) {
        const auto value = data[1 + i];
        if (!(value == Raised || (value >= StepsBase && value < StepsBase + 4) ||
              (value > HalfBase && value <= HalfBase + 4)))
            continue;
        result.tiles_[i] = value;
        const auto height = detailed ? data[1 + TileCount + i] : static_cast<std::uint8_t>(DefaultUnits);
        result.units_[i] = IsHeightChoice(height) ? height : static_cast<std::uint8_t>(DefaultUnits);
        for (int side = 0; side < 4; side++) {
            const std::uint16_t pattern =
                perSide ? BinaryPrimitives::ReadUInt16LittleEndian(data.subspan(1 + TileCount * 2 + (i * 4 + side) * 2, 2))
                : detailed ? BinaryPrimitives::ReadUInt16LittleEndian(data.subspan(1 + TileCount * 2 + i * 2, 2))
                           : DefaultPattern;
            result.patterns_[i * 4 + side] = Valid(pattern);
        }
    }
    return result;
}

IffFile LotFoundation::WriteTo(const IffFile& lot) const {
    if (!Any()) return lot.Find(ChunkType, ChunkId) == nullptr ? lot : lot.WithoutChunk(ChunkType, ChunkId);
    Base::Bytes data(1 + TileCount * 10);
    data[0] = Version;
    std::copy(tiles_.begin(), tiles_.end(), data.begin() + 1);
    std::copy(units_.begin(), units_.end(), data.begin() + 1 + TileCount);
    for (int i = 0; i < TileCount * 4; i++)
        BinaryPrimitives::WriteUInt16LittleEndian(std::span<std::uint8_t>(data).subspan(1 + TileCount * 2 + i * 2, 2),
                                                  patterns_[i]);
    return lot.WithAddedOrReplacedChunk(ChunkType, ChunkId, std::move(data), 0, "foundation");
}

LotFoundation LotFoundation::Clone() const { return LotFoundation(tiles_, units_, patterns_); }

bool LotFoundation::Any() const {
    if (anyRevision_ != revision_) {
        any_ = std::any_of(tiles_.begin(), tiles_.end(), [](std::uint8_t value) { return value != 0; });
        anyRevision_ = revision_;
    }
    return any_;
}

LotFoundation LotFoundation::WithOverhangs(const RoomMap* groundRooms,
                                           const std::function<bool(int, int)>& builtAbove) const {
    struct Slab {
        int X;
        int Y;
        int Units;
    };
    std::vector<Slab> slabs;
    for (int x = 0; x < LotWalls::Size; x++)
        for (int y = 0; y < LotWalls::Size; y++)
            if (IsWholeFoundation(x, y)) slabs.push_back({x, y, units_[x * LotWalls::Size + y]});
    std::stable_sort(slabs.begin(), slabs.end(), [](const Slab& a, const Slab& b) { return a.Units > b.Units; });
    std::deque<Slab> spreading(slabs.begin(), slabs.end());
    std::optional<LotFoundation> lifted;
    std::set<std::pair<int, int>> reached;
    while (!spreading.empty()) {
        const Slab source = spreading.front();
        spreading.pop_front();
        for (int dx = -1; dx <= 1; dx++)
            for (int dy = -1; dy <= 1; dy++) {
                const int x = source.X + dx, y = source.Y + dy;
                if (!InBounds(x, y) || (Value(x, y) != 0 && !IsSteps(x, y)) || !reached.insert({x, y}).second) continue;
                if (groundRooms && FoundationTool::Indoor(*groundRooms, x, y)) continue;
                if (!lifted) lifted = Clone();
                lifted->Set(x, y, Raised, source.Units, DefaultPattern);
                if (builtAbove && builtAbove(x, y)) spreading.push_back({x, y, source.Units});
            }
    }
    return lifted ? *lifted : *this;
}

std::vector<std::uint16_t> LotFoundation::Patterns() const {
    std::unordered_set<std::uint16_t> seen;
    std::vector<std::uint16_t> result;
    for (int i = 0; i < TileCount * 4; i++)
        if (tiles_[i / 4] != 0 && seen.insert(patterns_[i]).second) result.push_back(patterns_[i]);
    return result;
}

std::uint16_t LotFoundation::Valid(std::uint16_t pattern) {
    return pattern == 0 || pattern >= 65534 ? DefaultPattern : pattern;
}

std::uint8_t LotFoundation::Value(int x, int y) const {
    return InBounds(x, y) ? tiles_[x * LotWalls::Size + y] : static_cast<std::uint8_t>(0);
}

bool LotFoundation::IsFoundation(int x, int y) const {
    const auto value = Value(x, y);
    return value == Raised || (value > HalfBase && value <= HalfBase + 4);
}

bool LotFoundation::IsWholeFoundation(int x, int y) const { return Value(x, y) == Raised; }

int LotFoundation::RaisedHalf(int x, int y) const {
    const auto value = Value(x, y);
    return value > HalfBase && value <= HalfBase + 4 ? value - HalfBase : 0;
}

int LotFoundation::Units(int x, int y) const {
    if (IsFoundation(x, y)) return units_[x * LotWalls::Size + y];
    const int direction = StepsDirection(x, y);
    if (direction < 0) return 0;
    const auto [dx, dy] = Directions[direction];
    return IsFoundation(x + dx, y + dy) ? units_[(x + dx) * LotWalls::Size + y + dy] : units_[x * LotWalls::Size + y];
}

std::uint16_t LotFoundation::Pattern(int x, int y) const { return SidePattern(x, y, 0); }

std::uint16_t LotFoundation::SidePattern(int x, int y, int side) const {
    if (!InBounds(x, y) || tiles_[x * LotWalls::Size + y] == 0 || side < 0 || side > 3) return DefaultPattern;
    return patterns_[(x * LotWalls::Size + y) * 4 + side];
}

bool LotFoundation::SetSidePattern(int x, int y, int side, std::uint16_t pattern) {
    if (!(IsFoundation(x, y) || IsSteps(x, y)) || side < 0 || side > 3) return false;
    const int index = (x * LotWalls::Size + y) * 4 + side;
    if (patterns_[index] == Valid(pattern)) return false;
    patterns_[index] = Valid(pattern);
    revision_++;
    return true;
}

int LotFoundation::DiagonalSide(int half) {
    switch (half) {
        case 1: return 3;
        case 2: return 1;
        case 3: return 2;
        default: return 0;
    }
}

bool LotFoundation::Matches(int x, int y, int height, std::uint16_t pattern) const {
    if (!IsFoundation(x, y) || units_[x * LotWalls::Size + y] != height) return false;
    for (int side = 0; side < 4; side++)
        if (patterns_[(x * LotWalls::Size + y) * 4 + side] != pattern) return false;
    return true;
}

float LotFoundation::TileHeight(int x, int y) const { return static_cast<float>(Units(x, y)) * UnitHeight; }

int LotFoundation::StepCount(int height) { return std::max(2, height - 1); }

bool LotFoundation::InHalf(int half, float fx, float fy) {
    switch (half) {
        case 1: return fx >= fy;
        case 2: return fx <= fy;
        case 3: return fx + fy <= 1.0f;
        case 4: return fx + fy >= 1.0f;
        default: return true;
    }
}

bool LotFoundation::HalfTouches(int half, int direction) {
    switch (half) {
        case 1: return direction == 1 || direction == 2;
        case 2: return direction == 0 || direction == 3;
        case 3: return direction == 0 || direction == 1;
        case 4: return direction == 2 || direction == 3;
        default: return true;
    }
}

bool LotFoundation::RaisedAtEdge(int x, int y, int direction) const {
    return IsFoundation(x, y) && HalfTouches(RaisedHalf(x, y), direction);
}

float LotFoundation::EdgeTop(int x, int y, int direction) const {
    return RaisedAtEdge(x, y, direction) ? TileHeight(x, y) : 0.0f;
}

float LotFoundation::HalfLift(int x, int y, int half) const {
    if (!IsFoundation(x, y)) return 0.0f;
    const int raised = RaisedHalf(x, y);
    return raised == 0 || half == 0 || half == raised ? TileHeight(x, y) : 0.0f;
}

bool LotFoundation::IsSteps(int x, int y) const { return StepsDirection(x, y) >= 0; }

bool LotFoundation::Occupies(int x, int y) const { return Value(x, y) != 0; }

int LotFoundation::StepsDirection(int x, int y) const {
    const auto value = Value(x, y);
    return value >= StepsBase && value < StepsBase + 4 ? value - StepsBase : -1;
}

void LotFoundation::SetFoundation(int x, int y, bool raised, int height, std::uint16_t pattern) {
    Set(x, y, raised ? Raised : static_cast<std::uint8_t>(0), height, pattern);
}

void LotFoundation::SetHalfFoundation(int x, int y, int half, int height, std::uint16_t pattern) {
    if (half >= 1 && half <= 4) Set(x, y, static_cast<std::uint8_t>(HalfBase + half), height, pattern);
}

void LotFoundation::SetSteps(int x, int y, int direction) {
    if (!InBounds(x, y)) return;
    if (direction < 0 || direction >= 4) {
        Set(x, y, 0, 0, 0);
        return;
    }
    const auto [dx, dy] = Directions[direction];
    const int target = (x + dx) * LotWalls::Size + y + dy;
    const bool leads = IsFoundation(x + dx, y + dy);
    const int height = leads ? units_[target] : DefaultUnits;
    const std::uint16_t pattern = leads ? SidePattern(x + dx, y + dy, (direction + 2) & 3) : DefaultPattern;
    Set(x, y, static_cast<std::uint8_t>(StepsBase + direction), height, pattern);
}

void LotFoundation::Set(int x, int y, std::uint8_t value, int height, std::uint16_t pattern) {
    if (!InBounds(x, y)) return;
    revision_++;
    const int index = x * LotWalls::Size + y;
    tiles_[index] = value;
    units_[index] = value == 0 ? static_cast<std::uint8_t>(0)
                               : static_cast<std::uint8_t>(IsHeightChoice(height) ? height : DefaultUnits);
    for (int side = 0; side < 4; side++)
        patterns_[index * 4 + side] = value == 0 ? static_cast<std::uint16_t>(0) : Valid(pattern);
}

float LotFoundation::TileLift(int x, int y, float fx, float fy) const {
    if (IsFoundation(x, y))
        return InHalf(RaisedHalf(x, y), std::clamp(fx, 0.0f, 1.0f), std::clamp(fy, 0.0f, 1.0f)) ? TileHeight(x, y) : 0.0f;
    const int direction = StepsDirection(x, y);
    if (direction < 0) return 0.0f;
    fx = std::clamp(fx, 0.0f, 1.0f);
    fy = std::clamp(fy, 0.0f, 1.0f);
    float rise = 0.0f;
    switch (direction) {
        case 0: rise = 1.0f - fx; break;
        case 1: rise = 1.0f - fy; break;
        case 2: rise = fx; break;
        default: rise = fy; break;
    }
    const int height = Units(x, y);
    return static_cast<float>(height) * UnitHeight * StepFraction(rise, height);
}

float LotFoundation::StepFraction(float rise, int height) {
    const int count = StepCount(height);
    return LotSupport::Min(1.0f, std::floor(rise * static_cast<float>(count) + 1.0f) / static_cast<float>(count));
}

float LotFoundation::PointLift(float x, float y) const {
    const int tx = LotSupport::ToInt32(std::floor(x));
    const int ty = LotSupport::ToInt32(std::floor(y));
    return TileLift(tx, ty, x - static_cast<float>(tx), y - static_cast<float>(ty));
}

float LotFoundation::TileTopLift(int x, int y) const { return IsFoundation(x, y) ? TileHeight(x, y) : 0.0f; }

float LotFoundation::VertexLift(int x, int y) const {
    return Max(Max(TileTopLift(x - 1, y - 1), TileTopLift(x, y - 1)), Max(TileTopLift(x - 1, y), TileTopLift(x, y)));
}

float LotFoundation::WallObjectLift(int x, int y, int direction, int placement) const {
    float lift = TileTopLift(x, y);
    const int facing = (direction & 7) >> 1;
    for (int bit = 0; bit < 4; bit++) {
        if ((placement & (1 << bit)) == 0) continue;
        const auto [dx, dy] = Directions[(facing + bit + 1) & 3];
        lift = Max(lift, TileTopLift(x + dx, y + dy));
    }
    return lift;
}

float LotFoundation::EdgeLift(int ax, int ay, int bx, int by) const {
    const int direction = DirectionBetween(ax, ay, bx, by);
    if (direction < 0) return Max(TileTopLift(ax, ay), TileTopLift(bx, by));
    return Max(EdgeTop(ax, ay, direction), EdgeTop(bx, by, (direction + 2) & 3));
}

int LotFoundation::DirectionBetween(int ax, int ay, int bx, int by) {
    const int dx = bx - ax;
    const int dy = by - ay;
    if (dx == -1 && dy == 0) return 0;
    if (dx == 0 && dy == -1) return 1;
    if (dx == 1 && dy == 0) return 2;
    if (dx == 0 && dy == 1) return 3;
    return -1;
}

bool LotFoundation::EdgeBlocked(int ax, int ay, int bx, int by) const {
    const int direction = DirectionBetween(ax, ay, bx, by);
    const bool raisedA = direction < 0 ? IsFoundation(ax, ay) : RaisedAtEdge(ax, ay, direction);
    const bool raisedB = direction < 0 ? IsFoundation(bx, by) : RaisedAtEdge(bx, by, (direction + 2) & 3);
    if (raisedA != raisedB) return raisedA ? !StepsLeadTo(bx, by, ax, ay) : !StepsLeadTo(ax, ay, bx, by);
    if (raisedA && Units(ax, ay) != Units(bx, by)) return true;
    return StepsSideBlocked(ax, ay, bx, by) || StepsSideBlocked(bx, by, ax, ay);
}

bool LotFoundation::StepsLeadTo(int sx, int sy, int fx, int fy) const {
    const int direction = StepsDirection(sx, sy);
    return direction >= 0 && sx + Directions[direction].first == fx && sy + Directions[direction].second == fy;
}

bool LotFoundation::StepsSideBlocked(int sx, int sy, int ox, int oy) const {
    const int direction = StepsDirection(sx, sy);
    if (direction < 0) return false;
    const auto [dx, dy] = Directions[direction];
    return !(ox == sx + dx && oy == sy + dy) && !(ox == sx - dx && oy == sy - dy);
}

bool LotFoundation::InBounds(int x, int y) { return x >= 0 && x < LotWalls::Size && y >= 0 && y < LotWalls::Size; }

}  // namespace SimsEngine::World
