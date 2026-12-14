#include "SimsEngine/Formats/FamilyHistory.hpp"

namespace SimsEngine::Formats {

FamilyHistory FamilyHistory::Read(const IffFile& file, const IffChunk& chunk) {
    PersistReader stream(file, chunk);
    stream.ReadCodingFlag();
    const auto count = stream.Count(64);
    std::vector<FamilyHistoryEntry> entries(count);
    for (auto& entry : entries) {
        // Braces: the reads must happen in this order.
        entry = FamilyHistoryEntry{stream.Int16s(8),
                                   Wide(stream, 2),
                                   stream.Int16s(7),
                                   Wide(stream, 6),
                                   std::vector<std::int32_t>{stream.Int32(), stream.Int32()},
                                   stream.Int16s(5)};
    }
    return FamilyHistory(stream.Version(), std::move(entries));
}

std::vector<std::int32_t> FamilyHistory::Wide(PersistReader& stream, int count) {
    std::vector<std::int32_t> values(count);
    for (auto& value : values) value = stream.Version() < 1 ? stream.Int16() : stream.Int32();
    return values;
}

}  // namespace SimsEngine::Formats
