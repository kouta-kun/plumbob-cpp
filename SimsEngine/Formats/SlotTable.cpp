#include "SimsEngine/Formats/SlotTable.hpp"

#include <cstring>

#include "Base/BinaryPrimitives.hpp"

namespace SimsEngine::Formats {

SlotTable SlotTable::Read(const IffFile& file, const IffChunk& chunk) {
    auto reader = file.Reader(chunk);
    reader.U32();
    const auto version = reader.S32();
    if (std::memcmp(reader.Bytes(4).data(), "TOLS", 4) != 0) throw reader.Error("missing the TOLS tag");
    if (version < 3) throw reader.Error("version " + std::to_string(version) + " is not read");
    const auto count = reader.S32();
    if (count < 0 || count > reader.Remaining() / MinV3SlotEntryBytes)
        throw reader.Error(std::to_string(count) + " slots do not fit the chunk");
    std::vector<Slot> slots;
    slots.reserve(count);
    for (int index = 0; index < count; index++) slots.push_back(ReadSlot(reader, version));
    return SlotTable(version, std::move(slots));
}

Slot SlotTable::ReadSlot(ResourceReader& reader, int version) {
    const auto type = reader.U16();
    const auto x = Float(reader);
    const auto y = Float(reader);
    const auto z = Float(reader);
    const auto standing = reader.S32();
    const auto sitting = reader.S32();
    const auto ground = reader.S32();
    auto flags = reader.U32();
    int snapTarget = -1, minProximity = 16, maxProximity = 16, optimalProximity = 16;
    int maxSize = 0, reserved14 = 0, height = 0, facing = -2, resolution = 16;
    float gradient = 0.1875f;
    if (version >= 4) snapTarget = reader.S32();
    if (version >= 5) {
        minProximity = reader.S32();
        maxProximity = reader.S32();
        optimalProximity = reader.S32();
        maxSize = reader.S32();
        reserved14 = reader.S32();
    }
    if (version >= 7) gradient = Float(reader);
    if (version >= 8) height = reader.S32();
    if (version >= 9)
        facing = reader.S32();
    else if ((flags & 0x200) != 0) {
        facing = -3;
        flags &= ~0x200u;
    } else if ((flags & 0x400) != 0) {
        facing = -1;
        flags &= ~0x400u;
    }
    if (version >= 10)
        resolution = reader.S32();
    else {
        minProximity <<= 4;
        maxProximity <<= 4;
        optimalProximity <<= 4;
        gradient *= 0.0625f;
    }
    return Slot{type,         x,          y,       z,       standing,   sitting,      ground,
                flags,        snapTarget, minProximity,     maxProximity,
                optimalProximity,        maxSize, reserved14, gradient, height, facing, resolution};
}

float SlotTable::Float(ResourceReader& reader) { return Base::BinaryPrimitives::Int32BitsToSingle(reader.S32()); }

}  // namespace SimsEngine::Formats
