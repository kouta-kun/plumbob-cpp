#include "SimsEngine/Formats/InteractionTable.hpp"

#include <algorithm>
#include <map>

#include "Base/BinaryPrimitives.hpp"

namespace SimsEngine::Formats {

using Base::BinaryPrimitives::Int32BitsToSingle;

namespace {
constexpr std::uint8_t ShortWidths[] = {5, 8, 13, 16};
constexpr std::uint8_t IntWidths[] = {6, 11, 21, 32};
}  // namespace

InteractionTable InteractionTable::WithNames(
    const std::function<std::optional<std::string>(const Interaction&)>& resolve) const {
    auto interactions = interactions_;
    for (auto& entry : interactions) entry.Name = resolve(entry);
    return InteractionTable(version_, fieldEncoded_, std::move(interactions));
}

InteractionTable InteractionTable::Read(const IffFile& file, const IffChunk& chunk) {
    auto bytes = file.Reader(chunk);
    if (bytes.Remaining() < 4) return InteractionTable(0, false, {});
    const auto count = bytes.S16();
    const auto version = bytes.S16();
    const bool encoded = version > 8 && bytes.Remaining() > 0 && bytes.U8() != 0;
    FieldReader reader(chunk.Data(), bytes.Position, encoded, file.Source(), chunk.ToString());
    std::vector<Interaction> interactions;
    for (int index = 0; index < std::max<int>(count, 0); index++)
        interactions.push_back(version < 6 ? ReadOld(reader, version, index) : ReadCurrent(reader, version, index));
    return InteractionTable(version, encoded, std::move(interactions));
}

Interaction InteractionTable::ReadCurrent(FieldReader& reader, std::int16_t version, int index) {
    static_cast<void>(version);
    Interaction entry;
    entry.ActionTree = static_cast<std::uint16_t>(reader.Int16());
    entry.GuardTree = static_cast<std::uint16_t>(reader.Int16());
    const auto motiveCount = reader.Int32();
    if (motiveCount < 0 || motiveCount > 64)
        throw reader.Error("interaction " + std::to_string(index) + " has " + std::to_string(motiveCount) + " motives");
    entry.Flags = static_cast<std::uint32_t>(reader.Int32());
    entry.TtaIndex = reader.Int32();
    entry.AttenuationCode = static_cast<std::uint32_t>(reader.Int32());
    entry.AttenuationValue = Int32BitsToSingle(reader.Int32());
    entry.AutonomyThreshold = static_cast<std::uint32_t>(reader.Int32());
    entry.JoiningIndex = reader.Int32();
    entry.Motives.resize(motiveCount);
    for (auto& motive : entry.Motives) motive = MotiveAdvertisement{reader.Int16(), reader.Int16(), reader.Int16()};
    return entry;
}

Interaction InteractionTable::ReadOld(FieldReader& reader, std::int16_t version, int index) {
    Interaction entry;
    entry.ActionTree = static_cast<std::uint16_t>(reader.Int16());
    entry.GuardTree = version == 0 ? 0 : static_cast<std::uint16_t>(reader.Int16());
    const auto count = reader.Int16();
    entry.TtaIndex = index;
    switch (version) {
        case 2:
            entry.AttenuationValue = Int32BitsToSingle(reader.AlignedInt32());
            break;
        case 3:
            entry.Flags = static_cast<std::uint32_t>(reader.Int16());
            entry.AttenuationValue = Int32BitsToSingle(reader.AlignedInt32());
            break;
        case 4:
        case 5:
            entry.Flags = static_cast<std::uint32_t>(reader.AlignedInt32());
            entry.TtaIndex = reader.AlignedInt32();
            entry.AttenuationValue = Int32BitsToSingle(reader.AlignedInt32());
            entry.AutonomyThreshold = static_cast<std::uint32_t>(reader.AlignedInt32());
            if (version == 5) entry.JoiningIndex = reader.AlignedInt32();
            break;
    }
    std::map<int, std::int16_t> maxima;
    for (int motive = 0; motive < count; motive++) {
        if (version <= 1) {
            const auto number = reader.Int16();
            maxima[number] = reader.Int16();
        } else {
            maxima[motive] = reader.Int16();
        }
    }
    const int size = maxima.empty() ? 0 : maxima.rbegin()->first + 1;
    if (size < 0) throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
    entry.Motives.resize(size);
    for (const auto& [number, maximum] : maxima)
        if (number >= 0) entry.Motives[number] = MotiveAdvertisement{0, maximum, 0};
    return entry;
}

std::int16_t FieldReader::Int16() {
    if (encoded_) return static_cast<std::int16_t>(Encoded(ShortWidths));
    const auto low = Byte();
    const auto high = Byte();
    return static_cast<std::int16_t>(low | high << 8);
}

std::int32_t FieldReader::Int32() {
    if (encoded_) return Encoded(IntWidths);
    std::uint32_t value = 0;
    for (int shift = 0; shift < 32; shift += 8) value |= static_cast<std::uint32_t>(Byte()) << shift;
    return static_cast<std::int32_t>(value);
}

std::int32_t FieldReader::AlignedInt32() {
    position_ = (position_ + 3) & ~3;
    return Int32();
}

std::int32_t FieldReader::Byte() {
    if (position_ >= static_cast<int>(data_.Length())) throw Error("unexpected end of data");
    return data_.Span()[position_++];
}

std::int32_t FieldReader::Encoded(const std::uint8_t (&widths)[4]) {
    if (Bits(1) == 0) return 0;
    const int width = widths[Bits(2)];
    const auto value = Bits(width);
    return width == 32 ? static_cast<std::int32_t>(value)
                       : static_cast<std::int32_t>(value << (32 - width)) >> (32 - width);
}

std::uint32_t FieldReader::Bits(int count) {
    std::uint32_t value = 0;
    for (int index = 0; index < count; index++) {
        if (bit_ == 0) {
            if (position_ >= static_cast<int>(data_.Length())) throw Error("unexpected end of field-encoded data");
            position_++;
            bit_ = 0x80;
        }
        if ((data_.Span()[position_ - 1] & bit_) != 0) value |= 1u << (count - 1 - index);
        bit_ >>= 1;
    }
    return value;
}

}  // namespace SimsEngine::Formats
