#include "SimsEngine/Formats/ResourceMap.hpp"

#include <cstring>

#include "Base/BinaryPrimitives.hpp"
#include "Base/Collections.hpp"
#include "Base/Text.hpp"

namespace SimsEngine::Formats::ResourceMap {

namespace BinaryPrimitives = Base::BinaryPrimitives;

std::vector<ResourceMapGroup> Read(const IffChunk& chunk) {
    const auto memory = chunk.Data();
    const auto data = memory.Span();
    const auto length = static_cast<int>(data.size());
    if (length < 20 || std::memcmp(data.data() + 8, "pmsr", 4) != 0)
        throw ResourceFormatException(chunk.ToString(), std::nullopt, 8, "the resource map has no pmsr tag");
    std::vector<ResourceMapGroup> groups;
    const auto count = static_cast<int>(BinaryPrimitives::ReadUInt32LittleEndian(data.subspan(16)));
    int at = 20;
    for (int group = 0; group < count; group++) {
        if (at + 8 > length)
            throw ResourceFormatException(chunk.ToString(), std::nullopt, at, "the resource map ends inside a group");
        const ResourceType type{BinaryPrimitives::ReadUInt32LittleEndian(data.subspan(at))};
        std::vector<ResourceMapEntry> entries;
        const auto entriesCount = static_cast<int>(BinaryPrimitives::ReadUInt32LittleEndian(data.subspan(at + 4)));
        at += 8;
        for (int index = 0; index < entriesCount; index++) {
            if (at + 8 > length)
                throw ResourceFormatException(chunk.ToString(), std::nullopt, at, "the resource map ends inside an entry");
            const auto offset = static_cast<int>(BinaryPrimitives::ReadUInt32LittleEndian(data.subspan(at)));
            const auto id = BinaryPrimitives::ReadUInt16LittleEndian(data.subspan(at + 4));
            const auto flags = BinaryPrimitives::ReadUInt16LittleEndian(data.subspan(at + 6));
            at += 8;
            int end = at;
            while (end < length && data[end] != 0) end++;
            if (end >= length)
                throw ResourceFormatException(chunk.ToString(), std::nullopt, at, "the resource map label is not terminated");
            auto label = ResourceReader::Latin1(data.subspan(at, end - at));
            at = end + 1;
            if ((at & 1) != 0) at++;
            entries.push_back({id, flags, offset, std::move(label)});
        }
        groups.push_back({type, std::move(entries)});
    }
    return groups;
}

Base::Bytes Write(const std::vector<IndexEntry>& chunks) {
    Base::Bytes output(8);
    for (const char c : {'p', 'm', 's', 'r'}) output.push_back(static_cast<std::uint8_t>(c));
    output.insert(output.end(), 4, 0);
    const auto word = [&](std::uint32_t value) {
        std::uint8_t bytes[4];
        BinaryPrimitives::WriteUInt32LittleEndian(bytes, value);
        output.insert(output.end(), bytes, bytes + 4);
    };
    const auto half = [&](std::uint16_t value) {
        std::uint8_t bytes[2];
        BinaryPrimitives::WriteUInt16LittleEndian(bytes, value);
        output.insert(output.end(), bytes, bytes + 2);
    };

    // GroupBy: groups in order of first appearance.
    Base::Dictionary<std::uint32_t, std::vector<const IndexEntry*>> groups;
    for (const auto& chunk : chunks) {
        if (!groups.ContainsKey(chunk.Type.Code)) groups.Add(chunk.Type.Code, {});
        groups.Find(chunk.Type.Code)->push_back(&chunk);
    }
    word(static_cast<std::uint32_t>(groups.Count()));
    for (const auto& [code, group] : groups) {
        word(code);
        word(static_cast<std::uint32_t>(group.size()));
        for (const auto* entry : group) {
            word(static_cast<std::uint32_t>(entry->Offset));
            half(entry->Id);
            half(entry->Flags);
            const auto label = Base::Encoding::Latin1().GetBytes(entry->Label);
            output.insert(output.end(), label.begin(), label.end());
            output.push_back(0);
            // Maxis rsmp uses 0xA3 for even-byte alignment padding.
            if ((output.size() & 1) != 0) output.push_back(0xA3);
        }
    }
    return output;
}

}  // namespace SimsEngine::Formats::ResourceMap
