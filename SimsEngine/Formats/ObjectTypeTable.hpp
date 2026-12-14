#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"

namespace SimsEngine::Formats {

struct ObjectTypeEntry {
    std::uint32_t Guid = 0;
    std::uint32_t TreeValue0 = 0;
    std::uint32_t TreeValue1 = 0;
    std::int16_t TypeIndex = 0;
    std::int16_t ObjectType = 0;
    std::string Name;
    int Field0x8C = 0;
    friend bool operator==(const ObjectTypeEntry&, const ObjectTypeEntry&) = default;
};

class ObjectTypeTable {
public:
    using GuidTable = std::vector<std::pair<std::uint32_t, std::uint32_t>>;  // (OldGuid, NewGuid)

    int Version() const { return version_; }
    const std::vector<ObjectTypeEntry>& Entries() const { return entries_; }

    static GuidTable ReadGuidTable(const IffFile& file);
    static Base::Bytes WriteGuidTable(bool swap, const GuidTable& entries);
    static std::uint32_t TranslateGuid(std::uint32_t guid, const GuidTable& guidTable);
    Base::Bytes Write(bool swap, const std::string& tag, const std::vector<ObjectTypeEntry>* entries = nullptr) const;
    static ObjectTypeTable Read(const IffFile& file, const IffChunk& chunk);

private:
    ObjectTypeTable(int version, std::vector<ObjectTypeEntry> entries) : version_(version), entries_(std::move(entries)) {}

    int version_;
    std::vector<ObjectTypeEntry> entries_;
};

}  // namespace SimsEngine::Formats
