#include "SimsEngine/World/LotTiles.hpp"

#include <algorithm>
#include <set>
#include <string>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"
#include "SimsEngine/World/LotFloors.hpp"
#include "SimsEngine/World/LotWalls.hpp"
#include "SimsEngine/World/RoomMap.hpp"

namespace SimsEngine::World {

using namespace Formats;
using Simulation::LotGeometry;

namespace {
constexpr int Size = LotWalls::Size;

bool IsFlagGrid(const LotArray& array) { return array.Rows() == Size && array.Width() == Size && array.ElementSize() == 1; }

bool IsColumn(const Simulation::XObject& item) {
    const auto field = static_cast<std::size_t>(ObjdField::BuildModeType);
    return (item.Definition.size() > field && item.Definition[field] == 6) ||
           (item.TypeRecord && item.TypeRecord->AutonomyAlternativeTypeFlag == 6);
}

bool SameBytes(const Base::ReadOnlyMemory& data, const Base::Bytes& body) { return std::ranges::equal(data.Span(), body); }
}  // namespace

std::uint16_t LotTiles::FlagsChunkId(int level) {
    const int id = (level - 1) * 100 + 8;
    if (id < 0 || id > 0xFFFF) throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
    return static_cast<std::uint16_t>(id);
}

LotTiles LotTiles::Read(const IffFile& lot) {
    const auto arryType = ResourceType::Parse("Arry");
    Grids list;
    for (int level = 1; level <= LotGeometry::MaxSupportedStories; level++) {
        const auto* chunk = lot.Find(arryType, FlagsChunkId(level));
        if (!chunk) continue;
        auto array = LotArray::Read(lot, *chunk);
        if (IsFlagGrid(array)) list[level - 1] = std::move(array);
    }
    return LotTiles(std::move(list));
}

bool LotTiles::InsideLot(int x, int y) const { return !grids_[0] || (grids_[0]->Element(x, y)[0] & 0x20) == 0; }

bool LotTiles::Buildable(int x, int y, int level) const {
    return level < 1 || level > static_cast<int>(grids_.size()) || !grids_[level - 1] ||
           (grids_[level - 1]->Element(x, y)[0] & 1) != 0;
}

bool LotTiles::HasAnyBuildableTile(int level) const {
    if (level < 1 || level > static_cast<int>(grids_.size())) return false;
    const auto& grid = grids_[level - 1];
    if (!grid) return level == 1;
    for (int x = 0; x < Size; x++)
        for (int y = 0; y < Size; y++)
            if (InsideLot(x, y) && (grid->Element(x, y)[0] & 1) != 0) return true;
    return false;
}

bool LotTiles::HasBasement(const IffFile& lot) {
    const auto* chunk = lot.Find(ResourceType::Parse("Arry"), FlagsChunkId(LotGeometry::BasementLevel));
    if (!chunk) return false;
    const auto array = LotArray::Read(lot, *chunk);
    if (!IsFlagGrid(array)) return false;
    return std::ranges::any_of(array.Data(), [](std::uint8_t value) { return (value & DugFlag) != 0; });
}

bool LotTiles::AnyDug() const {
    const auto& grid = grids_[LotGeometry::BasementLevel - 1];
    if (!grid) return false;
    for (int x = 0; x < Size; x++)
        for (int y = 0; y < Size; y++)
            if ((grid->Element(x, y)[0] & DugFlag) != 0) return true;
    return false;
}

bool LotTiles::Dug(int x, int y) const {
    const auto& grid = grids_[LotGeometry::BasementLevel - 1];
    return x >= 0 && x < Size && y >= 0 && y < Size && grid && (grid->Element(x, y)[0] & DugFlag) != 0;
}

int LotTiles::BuiltStories(const IffFile& lot, const Objects* objects) {
    const auto arryType = ResourceType::Parse("Arry");
    int stories = lot.Find(arryType, 101) || lot.Find(arryType, 102) || lot.Find(arryType, 108) ||
                          lot.Find(arryType, 111) || lot.Find(arryType, 112)
                      ? 2
                      : 1;

    for (int level = 3; level <= LotGeometry::MaxAboveGroundStories; level++) {
        if (LotFloors::HasNonEmptyFloor(lot, level) || LotWalls::HasNonEmptyWalls(lot, level)) stories = level;
    }

    if (objects) {
        for (const auto* item : *objects) {
            const int level = item->Position.Height;
            if (level <= stories || level > LotGeometry::MaxAboveGroundStories) continue;
            if (item->Position.X < 0 || item->Position.Y < 0) continue;
            if (item->SavedMultiTileState && item->SavedMultiTileState->Value0x1A8.value_or(0) > 0) continue;
            stories = level;
        }
    }

    return stories;
}

IffFile LotTiles::RefreshStructuralFlags(const IffFile& lot, const Objects* objects) {
    const auto arryType = ResourceType::Parse("Arry");
    if (!lot.Find(arryType, 2) && !lot.Find(arryType, 12)) return lot;

    const auto itemList = objects ? *objects : Objects{};
    const int builtStories = BuiltStories(lot, &itemList);
    const int maxEvalLevel = std::min(LotGeometry::MaxAboveGroundStories, builtStories + 1);

    const auto* templateChunk = lot.Find(arryType, 8);
    if (!templateChunk) templateChunk = lot.Find(arryType, 2);
    auto templateShape = templateChunk ? LotArray::Read(lot, *templateChunk) : LotArray::CreateEmpty(Size, Size, 1);
    if (templateShape.OldLayout() || templateShape.Rows() != Size || templateShape.Width() != Size)
        templateShape = LotArray::CreateEmpty(Size, Size, 1);

    std::optional<LotArray> existingFlag1;
    if (const auto* chunk8 = lot.Find(arryType, 8)) {
        auto array = LotArray::Read(lot, *chunk8);
        if (IsFlagGrid(array)) existingFlag1 = std::move(array);
    }

    const auto inactiveVoid = [&](int x, int y) { return existingFlag1 && (existingFlag1->Element(x, y)[0] & ~0x20) == 0; };
    const auto offLotAt = [&](int x, int y) { return existingFlag1 && (existingFlag1->Element(x, y)[0] & 0x20) != 0; };
    const auto groundBuildable = [&](int x, int y) { return !existingFlag1 || (existingFlag1->Element(x, y)[0] & 0x01) != 0; };

    std::vector<std::optional<LotWalls>> wallsByLevel(maxEvalLevel + 1);
    std::vector<std::optional<LotFloors>> floorsByLevel(maxEvalLevel + 1);
    std::vector<std::vector<bool>> outsideByLevel(maxEvalLevel + 1);
    std::vector<std::set<std::pair<int, int>>> columnsByLevel(maxEvalLevel + 1);

    for (int level = 1; level <= maxEvalLevel; level++) {
        wallsByLevel[level] = LotWalls::Read(lot, level);
        floorsByLevel[level] = LotFloors::Read(lot, level);
        outsideByLevel[level] = RoomMap::ComputeWallOutsideMask(*wallsByLevel[level]);
    }

    for (const auto* item : itemList) {
        const int level = item->Position.Height;
        if (level < 1 || level > maxEvalLevel) continue;
        const int tx = item->Position.X >> 4;
        const int ty = item->Position.Y >> 4;
        if (tx <= 0 || ty <= 0 || tx >= Size - 1 || ty >= Size - 1) continue;
        if (IsColumn(*item)) columnsByLevel[level].insert({tx, ty});
    }

    auto updated = lot;
    int highestMaterialized = builtStories;

    for (int level = 1; level <= maxEvalLevel; level++) {
        Base::Bytes data(Size * Size);
        bool anyBuildable = false;

        for (int x = 0; x < Size; x++)
            for (int y = 0; y < Size; y++) {
                const int cellIdx = x * Size + y;
                if (inactiveVoid(x, y)) {
                    data[cellIdx] = level == 1 ? existingFlag1->Element(x, y)[0] : std::uint8_t{0};
                    continue;
                }

                const bool offLot = offLotAt(x, y);
                const bool outside = outsideByLevel[level][y * Size + x];
                const bool hasCol = !offLot && columnsByLevel[level].contains({x, y});

                if (level == 1) {
                    auto flags = existingFlag1
                                     ? static_cast<std::uint8_t>(existingFlag1->Element(x, y)[0] & ~(0x02 | 0x04 | 0x08))
                                     : static_cast<std::uint8_t>(groundBuildable(x, y) ? 0x01 : 0x00);
                    if (offLot) flags |= 0x20;
                    if (outside) flags |= 0x06;
                    if (hasCol) flags |= 0x08;
                    data[cellIdx] = flags;
                    if (!offLot && (flags & 0x01) != 0) anyBuildable = true;
                } else {
                    bool supported = false;
                    if (!offLot) {
                        if (!outsideByLevel[level - 1][y * Size + x]) {
                            supported = true;
                        } else if (floorsByLevel[level]->At(x, y) != 0 || wallsByLevel[level]->At(x, y)[0] != 0) {
                            supported = true;
                        } else {
                            for (int dx = -1; dx <= 1 && !supported; dx++)
                                for (int dy = -1; dy <= 1 && !supported; dy++)
                                    if (columnsByLevel[level - 1].contains({x + dx, y + dy})) supported = true;
                        }
                    }

                    std::uint8_t flags = 0;
                    if (outside) flags |= 0x06;
                    if (supported) {
                        flags |= 0x01;
                        anyBuildable = true;
                    }
                    if (hasCol) flags |= 0x08;
                    data[cellIdx] = flags;
                }
            }

        if (level > builtStories && !anyBuildable) break;

        highestMaterialized = std::max(highestMaterialized, level);
        const auto chunkId = FlagsChunkId(level);
        auto body = templateShape.ToChunkData(data, 1);
        if (const auto* prevChunk = updated.Find(arryType, chunkId); prevChunk && SameBytes(prevChunk->Data(), body)) continue;
        updated = updated.WithAddedOrReplacedChunk(arryType, chunkId, Base::ReadOnlyMemory(std::move(body)), 0,
                                                   "flags" + std::to_string(level));
    }

    updated = RefreshBasementFlags(updated, templateShape, itemList);

    for (int level = std::max(3, builtStories + 1); level <= LotGeometry::MaxAboveGroundStories; level++) {
        if (level > highestMaterialized) {
            const auto flagsId = FlagsChunkId(level);
            if (updated.Find(arryType, flagsId)) updated = updated.WithoutChunk(arryType, flagsId);
        }
        if (!LotFloors::HasNonEmptyFloor(updated, level)) {
            for (const auto fid : {LotFloors::LegacyChunkId(level), LotFloors::AdvancedChunkId(level)})
                if (updated.Find(arryType, fid)) updated = updated.WithoutChunk(arryType, fid);
        }
        if (!LotWalls::HasNonEmptyWalls(updated, level)) {
            for (const auto wid : {LotWalls::LegacyChunkId(level), LotWalls::AdvancedChunkId(level)})
                if (updated.Find(arryType, wid)) updated = updated.WithoutChunk(arryType, wid);
        }
    }

    return updated;
}

IffFile LotTiles::RefreshBasementFlags(const IffFile& lot, const LotArray& templateShape, const Objects& items) {
    constexpr int level = LotGeometry::BasementLevel;
    const auto arryType = ResourceType::Parse("Arry");
    const auto flagsId = FlagsChunkId(level);
    const auto* chunk = lot.Find(arryType, flagsId);
    if (!chunk) return lot;
    const auto existing = LotArray::Read(lot, *chunk);
    if (!IsFlagGrid(existing) || !HasBasement(lot)) {
        auto cleared = lot.WithoutChunk(arryType, flagsId);
        for (const auto id : {LotFloors::LegacyChunkId(level), LotFloors::AdvancedChunkId(level),
                              LotWalls::LegacyChunkId(level), LotWalls::AdvancedChunkId(level)})
            if (cleared.Find(arryType, id)) cleared = cleared.WithoutChunk(arryType, id);
        return cleared;
    }

    std::set<std::pair<int, int>> columns;
    for (const auto* item : items) {
        if (item->Position.Height != level) continue;
        if (IsColumn(*item)) columns.insert({item->Position.X >> 4, item->Position.Y >> 4});
    }

    Base::Bytes data(Size * Size);
    for (int x = 0; x < Size; x++)
        for (int y = 0; y < Size; y++) {
            if ((existing.Element(x, y)[0] & DugFlag) == 0) continue;
            data[x * Size + y] = static_cast<std::uint8_t>(DugFlag | (columns.contains({x, y}) ? 0x09 : 0x01));
        }
    auto body = templateShape.ToChunkData(data, 1);
    if (SameBytes(chunk->Data(), body)) return lot;
    return lot.WithAddedOrReplacedChunk(arryType, flagsId, Base::ReadOnlyMemory(std::move(body)), 0, "flags-basement");
}

IffFile LotTiles::WithDug(const IffFile& lot, const std::vector<std::pair<int, int>>& tiles, bool dug) {
    const auto arryType = ResourceType::Parse("Arry");
    const auto flagsId = FlagsChunkId(LotGeometry::BasementLevel);
    Base::Bytes data(Size * Size);
    if (const auto* chunk = lot.Find(arryType, flagsId)) {
        const auto existing = LotArray::Read(lot, *chunk);
        if (IsFlagGrid(existing))
            for (int x = 0; x < Size; x++)
                for (int y = 0; y < Size; y++) data[x * Size + y] = existing.Element(x, y)[0];
    }
    for (const auto& [x, y] : tiles) {
        if (x < 0 || x >= Size || y < 0 || y >= Size) continue;
        data[x * Size + y] = dug ? static_cast<std::uint8_t>(data[x * Size + y] | DugFlag | 1) : std::uint8_t{0};
    }
    auto body = LotArray::CreateEmpty(Size, Size, 1).ToChunkData(data, 1);
    return lot.WithAddedOrReplacedChunk(arryType, flagsId, Base::ReadOnlyMemory(std::move(body)), 0, "flags-basement");
}

}  // namespace SimsEngine::World
