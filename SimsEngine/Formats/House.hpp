#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "SimsEngine/Formats/IffFile.hpp"

namespace SimsEngine::Formats {

class House {
public:
    static House Read(const IffFile& file, const IffChunk& chunk);

    int Version() const { return version_; }
    std::uint32_t StoredFlags() const { return storedFlags_; }
    bool Flag0x48() const { return (storedFlags_ & 0xffffff00) != 0; }
    bool Flag0x49() const { return !Flag0x48() && (storedFlags_ & 0xff) != 0; }
    int Global6F0088() const { return global6F0088_; }
    int Global6F0080() const { return global6F0080_; }
    int Global6F0084() const { return global6F0084_; }
    std::optional<std::int16_t> CameraRotation() const { return cameraRotation_; }
    std::int16_t Field0x18() const { return field0x18_; }
    bool Flag0x51() const { return flag0x51_; }
    std::optional<float> RoofPitch() const { return roofPitch_; }
    const std::optional<std::string>& RoofName() const { return roofName_; }
    int RoofOffset() const { return roofOffset_; }

private:
    House() = default;

    int version_ = 0;
    std::uint32_t storedFlags_ = 0;
    int global6F0088_ = 0;
    int global6F0080_ = 0;
    int global6F0084_ = 0;
    std::optional<std::int16_t> cameraRotation_;
    std::int16_t field0x18_ = 0;
    bool flag0x51_ = false;
    std::optional<float> roofPitch_;
    std::optional<std::string> roofName_;
    int roofOffset_ = 0;
};

}  // namespace SimsEngine::Formats
