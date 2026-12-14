#include "SimsEngine/Formats/Family.hpp"

#include <algorithm>

#include "SimsEngine/Formats/PersistStream.hpp"
#include "SimsEngine/Formats/PersistWriter.hpp"

namespace SimsEngine::Formats {

Family Family::Read(const IffFile& file, const IffChunk& chunk) {
    PersistReader stream(file, chunk);
    Family family;
    const auto version = stream.Version();
    family.version_ = version;
    family.houseNumber_ = stream.Int32();
    if (version < 5) family.name_ = stream.String();
    family.familyNumber_ = version > 0 ? stream.Int32() : 0;
    if (version > 1) {
        family.budget_ = stream.Int32();
        family.value_ = stream.Int32();
        family.field0x120_ = stream.Int32();
    }
    std::uint32_t flags;
    if (version >= 7) {
        flags = static_cast<std::uint32_t>(stream.Int32());
    } else {
        flags = version < 3 || stream.Bool() ? 1u : 0u;
        if (version > 3 && stream.Bool()) flags |= 2;
        if (version > 5) flags = (flags & ~2u) | (stream.Bool() ? 2u : 0u);
    }
    family.flags_ = flags;
    if (chunk.Id != 0) {
        family.members_.resize(stream.Count(4));
        for (auto& member : family.members_) member = static_cast<std::uint32_t>(stream.Int32());
    }
    family.field0x13C_ = version > 7 ? stream.Int32() : 0;
    if (version > 8) family.field0x14E_ = stream.Int16s(6);
    return family;
}

Base::Bytes Family::Write(std::uint16_t chunkId, bool swap) const {
    if (!field0x14E_.empty() && field0x14E_.size() != 6)
        throw Base::InvalidDataException("FAMI version 9 requires six 0x14e values, found " +
                                         std::to_string(field0x14E_.size()) + ".");
    if (chunkId == 0 && !members_.empty())
        throw Base::InvalidDataException("FAMI chunk 0 is the neighborhood sentinel and cannot contain members.");

    auto writer = PersistWriter::Start(swap, 9, "IMAF");
    writer.Int32(houseNumber_);
    writer.Int32(familyNumber_);
    writer.Int32(budget_);
    writer.Int32(value_);
    writer.Int32(field0x120_);
    writer.UInt32(flags_);
    if (chunkId != 0) {
        writer.Int32(static_cast<int>(members_.size()));
        for (const auto member : members_) writer.UInt32(member);
    }
    writer.Int32(field0x13C_);
    if (field0x14E_.size() == 6)
        writer.Int16s(field0x14E_);
    else
        writer.Int16s(std::vector<std::int16_t>(6));
    return writer.ToArray();
}

Family Family::Upgraded() const {
    Family family = *this;
    family.version_ = 9;
    family.name_.reset();
    if (family.field0x14E_.size() != 6) family.field0x14E_.assign(6, 0);
    return family;
}

Family Family::WithMembership(int familyNumber, const std::vector<std::uint32_t>& members) const {
    auto family = Upgraded();
    family.familyNumber_ = familyNumber;
    family.members_ = members;
    return family;
}

Family Family::WithBudget(int budget) const {
    auto family = Upgraded();
    family.budget_ = budget;
    return family;
}

Family Family::WithMember(std::uint32_t guid) const {
    auto family = Upgraded();
    family.flags_ &= ~8u;
    if (std::find(family.members_.begin(), family.members_.end(), guid) == family.members_.end())
        family.members_.push_back(guid);
    return family;
}

Family Family::WithoutMember(std::uint32_t guid) const {
    auto family = Upgraded();
    family.flags_ &= ~8u;
    std::erase(family.members_, guid);
    return family;
}

Family Family::WithValue(int value) const {
    auto family = Upgraded();
    family.value_ = value;
    return family;
}

Family Family::WithHouseNumber(int house) const {
    auto family = Upgraded();
    family.houseNumber_ = house;
    return family;
}

Family Family::WithFields(std::optional<int> familyNumber, std::optional<int> value, std::optional<int> field0x120,
                          std::optional<std::uint32_t> flags, std::optional<int> field0x13C) const {
    auto family = Upgraded();
    family.familyNumber_ = familyNumber.value_or(familyNumber_);
    family.value_ = value.value_or(value_);
    family.field0x120_ = field0x120.value_or(field0x120_);
    family.flags_ = flags.value_or(flags_);
    family.field0x13C_ = field0x13C.value_or(field0x13C_);
    return family;
}

Family Family::CreateNew(int familyNumber, int houseNumber, const std::vector<std::uint32_t>& members, int budget,
                         int value, std::uint32_t flags) {
    Family family;
    family.version_ = 9;
    family.houseNumber_ = houseNumber;
    family.familyNumber_ = familyNumber;
    family.budget_ = budget;
    family.value_ = value;
    family.flags_ = flags;
    family.members_ = members;
    family.field0x14E_.assign(6, 0);
    return family;
}

}  // namespace SimsEngine::Formats
