#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "Base/Memory.hpp"
#include "SimsEngine/Formats/IffFile.hpp"

namespace SimsEngine::Content {
struct GuidTuningOverrideGroup;
}

namespace SimsEngine::Formats {

struct MotiveAdvertisement {
    std::int16_t Minimum = 0;
    std::int16_t Delta = 0;
    std::int16_t Personality = 0;
    friend bool operator==(const MotiveAdvertisement&, const MotiveAdvertisement&) = default;
};

struct Interaction {
    std::uint16_t ActionTree = 0;
    std::uint16_t GuardTree = 0;
    std::uint32_t Flags = 0;
    int TtaIndex = 0;
    std::uint32_t AttenuationCode = 0;
    float AttenuationValue = 0;
    std::uint32_t AutonomyThreshold = 0;
    int JoiningIndex = 0;
    std::vector<MotiveAdvertisement> Motives;
    std::optional<std::string> Name;
};

class FieldReader {
public:
    FieldReader(const Base::ReadOnlyMemory& data, int position, bool encoded, std::string source, std::string chunk)
        : data_(data), encoded_(encoded), source_(std::move(source)), chunk_(std::move(chunk)), position_(position) {}

    int Position() const { return position_; }
    ResourceFormatException Error(const std::string& problem) const {
        return ResourceFormatException(source_, chunk_, position_, problem);
    }
    std::int16_t Int16();
    std::int32_t Int32();
    std::int32_t AlignedInt32();

private:
    std::int32_t Byte();
    std::int32_t Encoded(const std::uint8_t (&widths)[4]);
    std::uint32_t Bits(int count);

    Base::ReadOnlyMemory data_;
    bool encoded_;
    std::string source_;
    std::string chunk_;
    int position_;
    int bit_ = 0;
};

class InteractionTable {
public:
    std::int16_t Version() const { return version_; }
    bool FieldEncoded() const { return fieldEncoded_; }
    const std::vector<Interaction>& Interactions() const { return interactions_; }

    InteractionTable WithNames(const std::function<std::optional<std::string>(const Interaction&)>& resolve) const;
    static InteractionTable Read(const IffFile& file, const IffChunk& chunk);

private:
    friend struct SimsEngine::Content::GuidTuningOverrideGroup;
    InteractionTable(std::int16_t version, bool fieldEncoded, std::vector<Interaction> interactions)
        : version_(version), fieldEncoded_(fieldEncoded), interactions_(std::move(interactions)) {}
    static Interaction ReadCurrent(FieldReader& reader, std::int16_t version, int index);
    static Interaction ReadOld(FieldReader& reader, std::int16_t version, int index);

    std::int16_t version_;
    bool fieldEncoded_;
    std::vector<Interaction> interactions_;
};

}  // namespace SimsEngine::Formats
