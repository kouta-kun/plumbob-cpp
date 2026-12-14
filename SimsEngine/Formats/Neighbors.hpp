#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "Base/Collections.hpp"
#include "Base/Memory.hpp"
#include "SimsEngine/Formats/PersistStream.hpp"

namespace SimsEngine::Formats {

struct Neighbor {
    using RelationshipMap = Base::Dictionary<int, std::vector<std::int32_t>>;

    int Slot = 0;
    int RecordVersion = 0;
    std::optional<std::string> Name;
    int Field0x1C = 0;
    std::optional<std::vector<std::int16_t>> PersonData;
    std::int16_t NeighborId = 0;
    std::uint32_t Guid = 0;
    RelationshipMap Relationships;
    int StoredFormat = 0;
    std::int16_t PersonDataTrailingWord = 0;
};

class Neighbors {
public:
    Neighbors(int version, int slotCount, std::vector<Neighbor> entries, bool isComplete = true,
              std::optional<int> completeSlotPrefix = std::nullopt)
        : version_(version), slotCount_(slotCount), isComplete_(isComplete),
          completeSlotPrefix_(completeSlotPrefix.value_or(slotCount)), entries_(std::move(entries)) {}

    int Version() const { return version_; }
    int SlotCount() const { return slotCount_; }
    bool IsComplete() const { return isComplete_; }
    int CompleteSlotPrefix() const { return completeSlotPrefix_; }
    const std::vector<Neighbor>& Entries() const { return entries_; }

    static Neighbors Read(const IffFile& file, const IffChunk& chunk);
    static Neighbors ReadRecoveringSupportedPrefix(const IffFile& file, const IffChunk& chunk);
    Neighbors WithEntries(std::vector<Neighbor> entries) const;
    Base::Bytes WriteChunkData(bool swap) const;

private:
    static constexpr int SparseRelationshipTableMarker = -1;
    static Neighbors Read(const IffFile& file, const IffChunk& chunk, bool recoverSupportedPrefix);
    static Neighbor::RelationshipMap ReadRelationships(PersistReader& stream, int version);

    int version_;
    int slotCount_;
    bool isComplete_;
    int completeSlotPrefix_;
    std::vector<Neighbor> entries_;
};

class NeighborhoodData {
public:
    struct InventoryItem {
        int Type = 0;
        std::uint32_t GUID = 0;
        std::uint16_t Count = 0;
        std::uint32_t Guid() const { return GUID; }
        friend bool operator==(const InventoryItem&, const InventoryItem&) = default;
    };
    using InventoryMap = Base::Dictionary<std::int16_t, std::vector<InventoryItem>>;

    NeighborhoodData(int version, std::vector<std::int16_t> data, InventoryMap inventories = {},
                     Base::Bytes trailingBytes = {})
        : version_(version), data_(std::move(data)), inventories_(std::move(inventories)),
          trailingBytes_(std::move(trailingBytes)) {}

    int Version() const { return version_; }
    const std::vector<std::int16_t>& Data() const { return data_; }
    bool HasUnparsedExtendedFields() const { return version_ >= 0x42; }
    bool HasUnparsedExtendedObjectList() const { return HasUnparsedExtendedFields(); }
    const InventoryMap& Inventories() const { return inventories_; }
    const Base::Bytes& TrailingBytes() const { return trailingBytes_; }

    static NeighborhoodData Read(const IffFile& file, const IffChunk& chunk);
    static NeighborhoodData Read(const IffChunk& chunk);
    static NeighborhoodData Read(const Base::ReadOnlyMemory& chunkData);
    NeighborhoodData WithData(std::vector<std::int16_t> data) const;
    NeighborhoodData WithInventories(InventoryMap inventories) const;
    Base::Bytes Write(bool swap = false) const;
    Base::Bytes WriteChunkData(bool swap = false) const { return Write(swap); }
    static Base::Bytes Write(const std::vector<std::int16_t>& variables, const InventoryMap& inventories = {},
                             int version = 0x49, bool swap = false, Base::ByteSpan trailingBytes = {});
    static IffFile WrapSingleChunk(const IffChunk& chunk);
    std::vector<std::int16_t> ToVariables() const;

private:
    int version_;
    std::vector<std::int16_t> data_;
    InventoryMap inventories_;
    Base::Bytes trailingBytes_;
};

}  // namespace SimsEngine::Formats
