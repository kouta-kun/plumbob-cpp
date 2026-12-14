#include "SimsEngine/Formats/House.hpp"

#include "SimsEngine/Formats/PersistStream.hpp"

namespace SimsEngine::Formats {

House House::Read(const IffFile& file, const IffChunk& chunk) {
    PersistReader stream(file, chunk);
    House house;
    const auto version = stream.Version();
    house.version_ = version;
    house.storedFlags_ = static_cast<std::uint32_t>(stream.Int32());
    house.global6F0088_ = stream.Int32();
    house.global6F0080_ = stream.Int32();
    house.global6F0084_ = stream.Int32();
    if (version > 8) house.cameraRotation_ = stream.Int16();
    house.field0x18_ = version >= 0x1d ? stream.Int16() : 1;
    house.flag0x51_ = version > 0x29 && stream.Int16() != 0;
    house.roofOffset_ = stream.Position();
    if (version > 0x30) {
        house.roofPitch_ = stream.Single();
        house.roofName_ = stream.String();
    }
    return house;
}

}  // namespace SimsEngine::Formats
