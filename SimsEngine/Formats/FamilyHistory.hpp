#pragma once

#include <cstdint>
#include <vector>

#include "SimsEngine/Formats/PersistStream.hpp"

namespace SimsEngine::Formats {

struct FamilyHistoryEntry {
    std::vector<std::int16_t> Values0x00;
    std::vector<std::int32_t> Values0x10;
    std::vector<std::int16_t> Values0x18;
    std::vector<std::int32_t> Values0x28;
    std::vector<std::int32_t> Values0x40;
    std::vector<std::int16_t> Values0x48;
};

class FamilyHistory {
public:
    static FamilyHistory Read(const IffFile& file, const IffChunk& chunk);

    int Version() const { return version_; }
    const std::vector<FamilyHistoryEntry>& Entries() const { return entries_; }

private:
    FamilyHistory(int version, std::vector<FamilyHistoryEntry> entries) : version_(version), entries_(std::move(entries)) {}
    static std::vector<std::int32_t> Wide(PersistReader& stream, int count);

    int version_;
    std::vector<FamilyHistoryEntry> entries_;
};

}  // namespace SimsEngine::Formats
