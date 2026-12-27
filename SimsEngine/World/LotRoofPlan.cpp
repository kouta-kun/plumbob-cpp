#include "Base/FloatClass.hpp"
#include "SimsEngine/World/LotRoofPlan.hpp"

#include <algorithm>
#include <cmath>
#include <span>

#include "Base/BinaryPrimitives.hpp"
#include "Base/Exceptions.hpp"
#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/World/LotRoof.hpp"
#include "SimsEngine/World/LotWalls.hpp"
#include "SimsEngine/World/RoofMath.hpp"

namespace SimsEngine::World {

using Formats::IffFile;

namespace {

std::uint8_t Byte(int value) { return static_cast<std::uint8_t>(value); }

// (byte) of a double that is in range or NaN, which .NET 9 makes 0.
std::uint8_t Byte(double value) { return Base::IsNaN(value) ? std::uint8_t{0} : static_cast<std::uint8_t>(value); }

void Append(Base::Bytes& data, const DrawnRoof& roof) {
    for (const int value : {roof.Level, roof.X, roof.Y, roof.Width, roof.Depth, static_cast<int>(roof.Shape), roof.Facing})
        data.push_back(Byte(value));
}

DrawnRoof Entry(std::span<const std::uint8_t> data) {
    return DrawnRoof{data[0], data[1], data[2], data[3], data[4], static_cast<RoofShape>(data[5]), data[6]};
}

}  // namespace

AutoRoofStyle LotRoofPlan::Shown() const {
    return auto__ == AutoRoofStyle::None &&
                   std::any_of(roofs.begin(), roofs.end(), [](const DrawnRoof& roof) { return roof.Baked; })
               ? AutoRoofStyle::Gable
               : auto__;
}

std::vector<DrawnRoof> LotRoofPlan::OnLevel(int level) const {
    std::vector<DrawnRoof> result;
    for (const auto& roof : roofs)
        if (roof.Level == level) result.push_back(roof);
    return result;
}

LotRoofPlan LotRoofPlan::Read(const IffFile& lot) {
    const auto* chunk = lot.Find(ChunkType, ChunkId);
    if (chunk == nullptr) return LotRoofPlan(AutoRoofStyle::Classic, DefaultTrim, RoofTrimColor::Matching, {});
    const auto memory = chunk->Data();
    const auto data = memory.Span();
    const int length = static_cast<int>(data.size());
    const int header = length > 0 && data[0] == Version ? 6 : 4;
    if (length < header || !(data[0] == 1 || data[0] == 2 || data[0] == Version))
        return LotRoofPlan(AutoRoofStyle::Classic, DefaultTrim, RoofTrimColor::Matching, {});
    const int entrySize = data[0] == 1 ? 8 : EntrySize;
    const auto auto_ = data[1] <= static_cast<std::uint8_t>(AutoRoofStyle::None) ? static_cast<AutoRoofStyle>(data[1])
                                                                                 : AutoRoofStyle::Classic;
    const auto trim = header == 6 && data[4] <= static_cast<std::uint8_t>(RoofTrim::Thick)
                          ? static_cast<RoofTrim>(data[4])
                          : DefaultTrim;
    const auto trimColor = header == 6 && data[5] <= static_cast<std::uint8_t>(RoofTrimColor::White)
                               ? static_cast<RoofTrimColor>(data[5])
                               : RoofTrimColor::Matching;
    const int count = std::min(data[2] | (data[3] << 8), MaxRoofs);
    std::vector<DrawnRoof> list;
    list.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count && header + (i + 1) * entrySize <= length; i++) {
        const auto entry = data.subspan(static_cast<std::size_t>(header + i * entrySize), static_cast<std::size_t>(entrySize));
        if (entry[5] > static_cast<std::uint8_t>(RoofShape::Dormer)) continue;
        const auto shape = static_cast<RoofShape>(entry[5]);
        std::optional<float> pitch;
        if (entry[7] != 0) pitch = RoofMath::Min(static_cast<float>(entry[7] - 1) / PitchSteps, LotRoof::MaxPitch);
        DrawnRoof roof{entry[0], entry[1], entry[2], entry[3], entry[4], shape, entry[6] % DrawnRoof::FacingCount(shape), pitch};
        if (entrySize == EntrySize && (entry[13] & 0x7f) > 0 &&
            (entry[13] & 0x7f) <= static_cast<int>(RoofEdge::White) + 1)
            roof.Edge = static_cast<RoofEdge>((entry[13] & 0x7f) - 1);
        if (entrySize == EntrySize && (entry[13] & BakedFlag) != 0) roof.Baked = true;
        if (entrySize == EntrySize && shape == RoofShape::Dormer) {
            roof.Window = Base::BinaryPrimitives::ReadUInt32LittleEndian(entry.subspan(8));
            roof.Rise = entry[12] == 0 ? std::nullopt : std::optional<float>(static_cast<float>(entry[12]) / RiseSteps);
        }
        if (IsValid(roof)) list.push_back(roof);
    }
    return LotRoofPlan(auto_, trim, trimColor, std::move(list));
}

bool LotRoofPlan::IsValid(const DrawnRoof& roof) {
    return roof.Level >= 1 && roof.Level <= Simulation::LotGeometry::MaxSupportedStories && roof.Width >= 1 &&
           roof.Depth >= 1 && roof.X >= 0 && roof.Y >= 0 && roof.Right() <= LotWalls::Size &&
           roof.Bottom() <= LotWalls::Size;
}

IffFile LotRoofPlan::WriteTo(const IffFile& lot) const {
    if (IsDefault()) return lot.Find(ChunkType, ChunkId) == nullptr ? lot : lot.WithoutChunk(ChunkType, ChunkId);
    Base::Bytes data(6 + roofs.size() * EntrySize);
    data[0] = Version;
    data[1] = static_cast<std::uint8_t>(auto__);
    data[2] = static_cast<std::uint8_t>(roofs.size());
    data[3] = static_cast<std::uint8_t>(roofs.size() >> 8);
    data[4] = static_cast<std::uint8_t>(trim_);
    data[5] = static_cast<std::uint8_t>(trimColor_);
    for (std::size_t i = 0; i < roofs.size(); i++) {
        const auto& roof = roofs[i];
        const std::size_t at = 6 + i * EntrySize;
        data[at] = Byte(roof.Level);
        data[at + 1] = Byte(roof.X);
        data[at + 2] = Byte(roof.Y);
        data[at + 3] = Byte(roof.Width);
        data[at + 4] = Byte(roof.Depth);
        data[at + 5] = static_cast<std::uint8_t>(roof.Shape);
        data[at + 6] = Byte(roof.Facing);
        data[at + 7] = roof.Pitch ? Byte(std::nearbyint(static_cast<double>(
                                             std::clamp(*roof.Pitch, 0.0f, LotRoof::MaxPitch) * PitchSteps)) +
                                         1)
                                  : std::uint8_t{0};
        Base::BinaryPrimitives::WriteUInt32LittleEndian(std::span<std::uint8_t>(data).subspan(at + 8), roof.Window);
        data[at + 12] = roof.Rise ? Byte(std::clamp(std::nearbyint(static_cast<double>(*roof.Rise * RiseSteps)), 1.0, 255.0))
                                  : std::uint8_t{0};
        data[at + 13] = static_cast<std::uint8_t>(
            (roof.Edge ? static_cast<std::uint8_t>(static_cast<int>(*roof.Edge) + 1) : std::uint8_t{0}) |
            (roof.Baked ? BakedFlag : 0));
    }
    return lot.WithAddedOrReplacedChunk(ChunkType, ChunkId, std::move(data));
}

bool LotRoofPlan::SetAuto(AutoRoofStyle style) {
    const bool cleared =
        style != AutoRoofStyle::Gable && std::erase_if(roofs, [](const DrawnRoof& roof) { return roof.Baked; }) > 0;
    if (auto__ == style) return cleared;
    auto__ = style;
    return true;
}

bool LotRoofPlan::SetTrim(RoofTrim trim) {
    if (trim_ == trim) return false;
    trim_ = trim;
    return true;
}

bool LotRoofPlan::SetTrimColor(RoofTrimColor color) {
    if (trimColor_ == color) return false;
    trimColor_ = color;
    return true;
}

bool LotRoofPlan::Add(const DrawnRoof& roof) {
    if (!IsValid(roof)) throw Base::ArgumentOutOfRangeException("roof");
    if (std::find(roofs.begin(), roofs.end(), roof) != roofs.end()) return false;
    if (static_cast<int>(roofs.size()) >= MaxRoofs)
        throw Base::InvalidOperationException("This lot cannot hold any more roofs");
    roofs.push_back(roof);
    return true;
}

bool LotRoofPlan::Remove(const DrawnRoof& roof) {
    const auto found = std::find(roofs.begin(), roofs.end(), roof);
    if (found == roofs.end()) return false;
    roofs.erase(found);
    return true;
}

std::optional<DrawnRoof> LotRoofPlan::Find(const DrawnRoof& place) const {
    std::optional<DrawnRoof> result;
    for (const auto& roof : roofs)
        if (roof.SamePlace(place)) result = roof;
    return result;
}

int LotRoofPlan::Bake(const std::vector<DrawnRoof>& generated) {
    const int removed = static_cast<int>(std::erase_if(roofs, [&generated](const DrawnRoof& roof) {
        return roof.Shape != RoofShape::Dormer &&
               std::any_of(generated.begin(), generated.end(), [&roof](const DrawnRoof& piece) {
                   return piece.Level == roof.Level && piece.Overlaps(roof.X, roof.Y, roof.Width, roof.Depth);
               });
    }));
    int added = 0;
    for (const auto& source : generated) {
        DrawnRoof piece = source;
        piece.Baked = true;
        if (static_cast<int>(roofs.size()) >= MaxRoofs) break;
        if (!IsValid(piece) || std::find(roofs.begin(), roofs.end(), piece) != roofs.end()) continue;
        roofs.push_back(piece);
        added++;
    }
    return removed + added;
}

IffFile LotRoofPlan::WithSelection(const IffFile& lot, const DrawnRoof& roof) {
    Base::Bytes data;
    Append(data, roof);
    return lot.WithAddedOrReplacedChunk(SelectionChunkType, ChunkId, std::move(data));
}

IffFile LotRoofPlan::WithGhost(const IffFile& lot, const DrawnRoof& roof) {
    Base::Bytes data;
    Append(data, roof);
    return lot.WithAddedOrReplacedChunk(GhostChunkType, ChunkId, std::move(data));
}

std::optional<DrawnRoof> LotRoofPlan::Ghost(const IffFile& lot) {
    const auto* chunk = lot.Find(GhostChunkType, ChunkId);
    if (chunk == nullptr) return std::nullopt;
    const auto data = chunk->Data();
    if (data.Length() != 7) return std::nullopt;
    return Entry(data.Span());
}

IffFile LotRoofPlan::WithErasing(const IffFile& lot, const std::vector<DrawnRoof>& doomed) {
    Base::Bytes data;
    for (const auto& roof : doomed) Append(data, roof);
    return lot.WithAddedOrReplacedChunk(ErasingChunkType, ChunkId, std::move(data));
}

std::vector<DrawnRoof> LotRoofPlan::Erasing(const IffFile& lot) {
    const auto* chunk = lot.Find(ErasingChunkType, ChunkId);
    if (chunk == nullptr) return {};
    const auto memory = chunk->Data();
    const auto data = memory.Span();
    std::vector<DrawnRoof> result(data.size() / 7);
    for (std::size_t i = 0; i < result.size(); i++) result[i] = Entry(data.subspan(i * 7, 7));
    return result;
}

std::optional<DrawnRoof> LotRoofPlan::Selection(const IffFile& lot) {
    const auto* chunk = lot.Find(SelectionChunkType, ChunkId);
    if (chunk == nullptr) return std::nullopt;
    const auto data = chunk->Data();
    if (data.Length() != 7) return std::nullopt;
    return Entry(data.Span());
}

int LotRoofPlan::Erase(int level, int x, int y, int width, int depth) {
    return static_cast<int>(std::erase_if(roofs, [=](const DrawnRoof& roof) {
        return roof.Level == level && roof.Overlaps(x, y, width, depth);
    }));
}

std::vector<DrawnRoof> LotRoofPlan::Overlapping(int level, int x, int y, int width, int depth) const {
    std::vector<DrawnRoof> result;
    for (const auto& roof : roofs)
        if (roof.Level == level && roof.Overlaps(x, y, width, depth)) result.push_back(roof);
    return result;
}

std::optional<DrawnRoof> LotRoofPlan::DormerAt(int level, int x, int y) const {
    std::optional<DrawnRoof> result;
    for (const auto& roof : roofs)
        if (roof.Shape == RoofShape::Dormer && roof.Level == level && roof.Covers(x, y)) result = roof;
    return result;
}

bool LotRoofPlan::Replace(const DrawnRoof& old, const DrawnRoof& updated) {
    const auto found = std::find(roofs.begin(), roofs.end(), old);
    if (found == roofs.end() || old == updated) return false;
    *found = updated;
    return true;
}

}  // namespace SimsEngine::World
