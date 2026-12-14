#include "SimsEngine/Formats/TypeAttributes.hpp"

#include "SimsEngine/Formats/Neighbors.hpp"
#include "SimsEngine/Formats/PersistStream.hpp"
#include "SimsEngine/Formats/PersistWriter.hpp"

namespace SimsEngine::Formats {

TypeAttributes TypeAttributes::Read(const IffFile& file, const IffChunk& chunk) {
    PersistReader stream(file, chunk);
    stream.ReadCodingFlag();
    const auto count = stream.Count(8);
    Map attributes;
    for (int index = 0; index < count; index++) {
        const auto guid = static_cast<std::uint32_t>(stream.Int32());
        const auto length = stream.Count(2);
        attributes.Set(guid, stream.Int16s(length));
    }
    return TypeAttributes(stream.Version(), std::move(attributes));
}

TypeAttributes TypeAttributes::Read(const IffChunk& chunk) {
    const auto file = NeighborhoodData::WrapSingleChunk(chunk);
    return Read(file, file.Chunks()[0]);
}

TypeAttributes TypeAttributes::Read(const Base::ReadOnlyMemory& chunkData) {
    return Read(IffChunk(ResourceType::Parse("TATT"), 1, 0, "", 0, chunkData));
}

Base::Bytes TypeAttributes::Write(bool coded, bool swap) const { return Write(attributesByGuid_, version_, coded, swap); }

Base::Bytes TypeAttributes::Write(const Map& entries, int version, bool coded, bool swap) {
    auto writer = PersistWriter::Start(swap, version, "TTAT");
    writer.WriteCodingFlag(coded);
    writer.Int32(static_cast<int>(entries.Count()));
    for (const auto& [guid, values] : entries) {
        writer.UInt32(guid);
        writer.Int32(static_cast<int>(values.size()));
        writer.Int16s(values);
    }
    return writer.ToArray();
}

}  // namespace SimsEngine::Formats
