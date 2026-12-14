#include "SimsEngine/Formats/ObjectTypeTable.hpp"

#include "SimsEngine/Formats/PersistStream.hpp"
#include "SimsEngine/Formats/PersistWriter.hpp"

namespace SimsEngine::Formats {

namespace {
constexpr auto GuidTableType = ResourceType::Parse("Gtab");
}

ObjectTypeTable::GuidTable ObjectTypeTable::ReadGuidTable(const IffFile& file) {
    const auto* chunk = file.Find(GuidTableType, 1);
    if (!chunk) return {};
    PersistReader stream(file, *chunk);
    const auto count = stream.Int32();
    if (count <= 0) return {};
    GuidTable entries;
    for (int i = 0; i < count; i++) {
        const auto oldGuid = static_cast<std::uint32_t>(stream.Int32());
        const auto newGuid = static_cast<std::uint32_t>(stream.Int32());
        entries.emplace_back(oldGuid, newGuid);
    }
    return entries;
}

Base::Bytes ObjectTypeTable::WriteGuidTable(bool swap, const GuidTable& entries) {
    auto stream = PersistWriter::Start(swap, 0, "batG");
    stream.Int32(static_cast<int>(entries.size()));
    for (const auto& [oldGuid, newGuid] : entries) {
        stream.Int32(static_cast<std::int32_t>(oldGuid));
        stream.Int32(static_cast<std::int32_t>(newGuid));
    }
    return stream.ToArray();
}

std::uint32_t ObjectTypeTable::TranslateGuid(std::uint32_t guid, const GuidTable& guidTable) {
    if (guidTable.empty()) return guid;
    std::vector<bool> used(guidTable.size());
    while (true) {
        bool matched = false;
        for (std::size_t i = 0; i < guidTable.size(); i++) {
            if (guidTable[i].first == guid && !used[i]) {
                guid = guidTable[i].second;
                used[i] = true;
                matched = true;
                break;
            }
        }
        if (!matched) return guid;
    }
}

Base::Bytes ObjectTypeTable::Write(bool swap, const std::string& tag, const std::vector<ObjectTypeEntry>* entries) const {
    auto stream = PersistWriter::Start(swap, version_, tag);
    for (const auto& entry : entries ? *entries : entries_) {
        stream.Int32(static_cast<std::int32_t>(entry.Guid));
        if (version_ > 0) {
            stream.Int32(static_cast<std::int32_t>(entry.TreeValue0));
            stream.Int32(static_cast<std::int32_t>(entry.TreeValue1));
        }
        stream.Int16(entry.TypeIndex);
        if (version_ >= 2) stream.Int16(entry.ObjectType);
        stream.String(entry.Name);
        if (version_ >= 3) stream.Int32(entry.Field0x8C);
    }
    stream.Int32(0);
    return stream.ToArray();
}

ObjectTypeTable ObjectTypeTable::Read(const IffFile& file, const IffChunk& chunk) {
    const auto guidTable = ReadGuidTable(file);
    PersistReader stream(file, chunk);
    const auto version = stream.Version();
    std::vector<ObjectTypeEntry> entries;
    for (auto guid = static_cast<std::uint32_t>(stream.Int32()); guid != 0;
         guid = static_cast<std::uint32_t>(stream.Int32())) {
        std::uint32_t tree0 = 0, tree1 = 0;
        if (version > 0) {
            tree0 = static_cast<std::uint32_t>(stream.Int32());
            tree1 = static_cast<std::uint32_t>(stream.Int32());
        }
        const auto typeIndex = stream.Int16();
        const std::int16_t objectType = version >= 2 ? stream.Int16() : -1;
        auto name = stream.String();
        const auto field8C = version >= 3 ? stream.Int32() : 0;
        guid = TranslateGuid(guid, guidTable);
        entries.push_back({guid, tree0, tree1, typeIndex, objectType, std::move(name), field8C});
    }
    return ObjectTypeTable(version, std::move(entries));
}

}  // namespace SimsEngine::Formats
