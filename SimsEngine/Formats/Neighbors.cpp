#include "SimsEngine/Formats/Neighbors.hpp"

#include <algorithm>
#include <cstring>
#include <unordered_map>

#include "Base/BinaryPrimitives.hpp"
#include "SimsEngine/Formats/PersistWriter.hpp"

namespace SimsEngine::Formats {

namespace BinaryPrimitives = Base::BinaryPrimitives;

Neighbors Neighbors::Read(const IffFile& file, const IffChunk& chunk) { return Read(file, chunk, false); }

Neighbors Neighbors::ReadRecoveringSupportedPrefix(const IffFile& file, const IffChunk& chunk) {
    return Read(file, chunk, true);
}

Neighbors Neighbors::Read(const IffFile& file, const IffChunk& chunk, bool recoverSupportedPrefix) {
    PersistReader stream(file, chunk);
    const auto version = stream.Version();
    const auto slots = stream.Count(4);
    std::vector<Neighbor> entries;
    for (int slot = 0; slot < slots; slot++) {
        if (stream.Int32() == 0) continue;
        int storedFormat = 0;
        int record = 0;
        if (version > 0x48) {
            storedFormat = stream.Int32();
            if (storedFormat != 10 && storedFormat != 4) {
                if (recoverSupportedPrefix) return Neighbors(version, slots, std::move(entries), false, slot);
                throw stream.Error("unsupported version-73 neighbour record format " + std::to_string(storedFormat));
            }
            record = storedFormat == 10 ? stream.Int32() : 4;
        } else if (version > 0x1e) {
            record = stream.Int32();
        }
        Neighbor entry;
        entry.Slot = slot;
        entry.RecordVersion = record;
        entry.StoredFormat = storedFormat;
        if (record > 1) {
            entry.Name = stream.String();
            entry.Field0x1C = stream.Int32();
        }
        if (record >= 1 && stream.Int32() != 0) {
            if (record < 3) {
                entry.PersonData = stream.Int16s(0x40);
                entry.PersonDataTrailingWord = stream.Int16();
            } else {
                const int count = (record >= 8 || storedFormat == 4) ? 0x100 : 0x50;
                entry.PersonData = stream.Int16s(count);
            }
        }
        entry.NeighborId = stream.Int16();
        entry.Guid = static_cast<std::uint32_t>(stream.Int32());
        entry.Relationships = ReadRelationships(stream, version);
        entries.push_back(std::move(entry));
    }
    return Neighbors(version, slots, std::move(entries));
}

Neighbors Neighbors::WithEntries(std::vector<Neighbor> entries) const {
    return Neighbors(version_, slotCount_, std::move(entries), isComplete_, completeSlotPrefix_);
}

Base::Bytes Neighbors::WriteChunkData(bool swap) const {
    auto writer = PersistWriter::Start(swap, version_, "SRBN");
    writer.Int32(slotCount_);
    std::unordered_map<int, const Neighbor*> entriesBySlot;
    for (const auto& entry : entries_) entriesBySlot.try_emplace(entry.Slot, &entry);
    for (int slot = 0; slot < slotCount_; slot++) {
        const auto found = entriesBySlot.find(slot);
        if (found == entriesBySlot.end()) {
            writer.Int32(0);
            continue;
        }
        const auto& entry = *found->second;

        writer.Int32(1);
        if (version_ > 0x48) {
            const int format = entry.StoredFormat == 4 || entry.StoredFormat == 10 ? entry.StoredFormat : 10;
            writer.Int32(format);
            if (format == 10) writer.Int32(entry.RecordVersion);
        } else if (version_ > 0x1e) {
            writer.Int32(entry.RecordVersion);
        }

        if (entry.RecordVersion > 1) {
            writer.String(entry.Name.value_or(""));
            writer.Int32(entry.Field0x1C);
        }
        if (entry.RecordVersion >= 1) {
            writer.Int32(entry.PersonData ? 1 : 0);
            if (entry.PersonData) {
                const auto& personData = *entry.PersonData;
                const int count = entry.RecordVersion < 3 ? 0x40
                                  : (entry.StoredFormat == 4 || entry.RecordVersion >= 8) ? 0x100
                                                                                         : 0x50;
                for (int index = 0; index < count; index++)
                    writer.Int16(index < static_cast<int>(personData.size()) ? personData[index] : std::int16_t{0});
                if (entry.RecordVersion < 3) writer.Int16(entry.PersonDataTrailingWord);
            }
        }
        writer.Int16(entry.NeighborId);
        writer.UInt32(entry.Guid);

        writer.Int32(SparseRelationshipTableMarker);
        writer.Int32(static_cast<int>(entry.Relationships.Count()));
        for (const auto& [target, values] : entry.Relationships) {
            writer.Int32(1);
            if (version_ > 0) writer.Int32(target);
            writer.Int32(static_cast<int>(values.size()));
            for (const auto value : values) writer.Int32(value);
        }
    }
    return writer.ToArray();
}

Neighbor::RelationshipMap Neighbors::ReadRelationships(PersistReader& stream, int version) {
    Neighbor::RelationshipMap relationships;
    const auto marker = stream.Int32();
    const bool slotted = marker < 0;
    const auto count = slotted ? stream.Count(4) : marker;
    if (!slotted && count > stream.Remaining() / 4)
        throw stream.Error(std::to_string(count) + " relationships do not fit the chunk");
    for (int index = 0; index < count; index++) {
        if (slotted && stream.Int32() == 0) continue;
        const auto other = version > 0 ? stream.Int32() : 0;
        std::vector<std::int32_t> values(stream.Count(4));
        for (auto& value : values) value = stream.Int32();
        relationships.Set(other, std::move(values));
    }
    return relationships;
}

NeighborhoodData NeighborhoodData::Read(const IffFile& file, const IffChunk& chunk) {
    PersistReader stream(file, chunk);
    auto data = stream.Int16s(stream.Version() < 0x14 ? 1 : 16);
    InventoryMap inventories;
    if (stream.Version() >= 0x40) {
        const auto entries = stream.Count(4);
        for (int entry = 0; entry < entries; entry++) {
            const auto present = stream.Int32();
            if (present == 0) continue;
            const auto neighbor = stream.Int16();
            const auto count = stream.Count(10);
            std::vector<InventoryItem> items;
            for (int item = 0; item < count; item++)
                items.push_back(InventoryItem{stream.Int32(), static_cast<std::uint32_t>(stream.Int32()),
                                              static_cast<std::uint16_t>(stream.Int16())});
            inventories.Set(neighbor, std::move(items));
        }
    }
    Base::Bytes trailing;
    if (stream.Remaining() > 0) {
        const auto bytes = stream.BytesTo(stream.Position() + stream.Remaining());
        trailing.assign(bytes.begin(), bytes.end());
    }
    return NeighborhoodData(stream.Version(), std::move(data), std::move(inventories), std::move(trailing));
}

NeighborhoodData NeighborhoodData::Read(const IffChunk& chunk) {
    const auto file = WrapSingleChunk(chunk);
    return Read(file, file.Chunks()[0]);
}

NeighborhoodData NeighborhoodData::Read(const Base::ReadOnlyMemory& chunkData) {
    return Read(IffChunk(ResourceType::Parse("NGBH"), 1, 0, "", 0, chunkData));
}

NeighborhoodData NeighborhoodData::WithData(std::vector<std::int16_t> data) const {
    return NeighborhoodData(version_, std::move(data), inventories_, trailingBytes_);
}

NeighborhoodData NeighborhoodData::WithInventories(InventoryMap inventories) const {
    return NeighborhoodData(version_, data_, std::move(inventories), trailingBytes_);
}

Base::Bytes NeighborhoodData::Write(bool swap) const {
    return Write(data_, inventories_, version_, swap, trailingBytes_);
}

Base::Bytes NeighborhoodData::Write(const std::vector<std::int16_t>& variables, const InventoryMap& inventories,
                                    int version, bool swap, Base::ByteSpan trailingBytes) {
    auto writer = PersistWriter::Start(swap, version, "HBGN");
    const int count = version < 0x14 ? 1 : 16;
    for (int index = 0; index < count; index++)
        writer.Int16(index < static_cast<int>(variables.size()) ? variables[index] : std::int16_t{0});

    if (version >= 0x40) {
        if (inventories.Count() == 0) {
            writer.Int32(0);
        } else {
            writer.Int32(static_cast<int>(inventories.Count()));
            for (const auto& [neighborId, items] : inventories) {
                writer.Int32(1);
                writer.Int16(neighborId);
                writer.Int32(static_cast<int>(items.size()));
                for (const auto& item : items) {
                    writer.Int32(item.Type);
                    writer.UInt32(item.GUID);
                    writer.Int16(static_cast<std::int16_t>(item.Count));
                }
            }
        }
    }

    if (!trailingBytes.empty()) {
        writer.Raw(trailingBytes);
    } else {
        if (version >= 0x42) {
            writer.Byte(0);
            writer.Byte(1);
        }
        if (version >= 0x44) {
            writer.Byte(0);
            writer.Byte(1);
        }
        if (version >= 0x45) writer.Byte(1);
        if (version >= 0x46) {
            writer.Byte(0);
            writer.Byte(1);
            writer.Byte(0);
            writer.Byte(1);
        }
        if (version >= 0x49) {
            writer.Byte(0);
            writer.Byte(1);
        }
    }

    return writer.ToArray();
}

IffFile NeighborhoodData::WrapSingleChunk(const IffChunk& chunk) {
    const auto data = chunk.Data();
    const auto body = data.Span();
    const auto totalChunkSize = IffFile::ChunkHeaderSize + body.size();
    Base::Bytes bytes(IffFile::HeaderSize + totalChunkSize);
    std::memcpy(bytes.data(), "IFF FILE 2.5:TYPE FOLLOWED BY SIZE\0", 35);
    const auto header = std::span(bytes).subspan(IffFile::HeaderSize, IffFile::ChunkHeaderSize);
    BinaryPrimitives::WriteUInt32BigEndian(header, chunk.Type.Code);
    BinaryPrimitives::WriteUInt32BigEndian(header.subspan(4), static_cast<std::uint32_t>(totalChunkSize));
    BinaryPrimitives::WriteUInt16BigEndian(header.subspan(8), chunk.Id);
    BinaryPrimitives::WriteUInt16BigEndian(header.subspan(10), chunk.Flags);
    std::copy(body.begin(), body.end(), bytes.begin() + IffFile::HeaderSize + IffFile::ChunkHeaderSize);
    return IffFile(std::move(bytes), chunk.Type.ToString());
}

std::vector<std::int16_t> NeighborhoodData::ToVariables() const {
    std::vector<std::int16_t> values(16);
    for (std::size_t index = 0; index < data_.size(); index++) values.at(index) = data_[index];
    return values;
}

}  // namespace SimsEngine::Formats
