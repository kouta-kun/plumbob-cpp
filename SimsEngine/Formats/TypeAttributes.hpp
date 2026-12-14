#pragma once

#include <cstdint>
#include <vector>

#include "Base/Collections.hpp"
#include "SimsEngine/Formats/IffFile.hpp"

namespace SimsEngine::Formats {

class TypeAttributes {
public:
    using Map = Base::Dictionary<std::uint32_t, std::vector<std::int16_t>>;

    TypeAttributes(int version, Map attributes) : version_(version), attributesByGuid_(std::move(attributes)) {}

    int Version() const { return version_; }
    const Map& AttributesByGuid() const { return attributesByGuid_; }

    static TypeAttributes Read(const IffFile& file, const IffChunk& chunk);
    static TypeAttributes Read(const IffChunk& chunk);
    static TypeAttributes Read(const Base::ReadOnlyMemory& chunkData);

    Base::Bytes Write(bool coded = true, bool swap = false) const;
    static Base::Bytes Write(const Map& entries, int version = 0x49, bool coded = true, bool swap = false);

private:
    int version_;
    Map attributesByGuid_;
};

}  // namespace SimsEngine::Formats
