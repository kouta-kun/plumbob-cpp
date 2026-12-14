#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"

namespace SimsEngine::Formats {

class Family {
public:
    int Version() const { return version_; }
    int HouseNumber() const { return houseNumber_; }
    const std::optional<std::string>& Name() const { return name_; }
    int FamilyNumber() const { return familyNumber_; }
    int Budget() const { return budget_; }
    int Value() const { return value_; }
    int Field0x120() const { return field0x120_; }
    std::uint32_t Flags() const { return flags_; }
    const std::vector<std::uint32_t>& Members() const { return members_; }
    int Field0x13C() const { return field0x13C_; }
    const std::vector<std::int16_t>& Field0x14E() const { return field0x14E_; }

    static Family Read(const IffFile& file, const IffChunk& chunk);
    Base::Bytes Write(std::uint16_t chunkId, bool swap = false) const;

    Family WithMembership(int familyNumber, const std::vector<std::uint32_t>& members) const;
    Family WithBudget(int budget) const;
    Family WithMember(std::uint32_t guid) const;
    Family WithoutMember(std::uint32_t guid) const;
    Family WithValue(int value) const;
    Family WithHouseNumber(int house) const;
    Family WithFields(std::optional<int> familyNumber = std::nullopt, std::optional<int> value = std::nullopt,
                      std::optional<int> field0x120 = std::nullopt, std::optional<std::uint32_t> flags = std::nullopt,
                      std::optional<int> field0x13C = std::nullopt) const;
    static Family CreateNew(int familyNumber, int houseNumber, const std::vector<std::uint32_t>& members,
                            int budget = 20'000, int value = 0, std::uint32_t flags = 0);

private:
    Family() = default;
    // A version 9 copy with no name, which every With method builds on.
    Family Upgraded() const;

    int version_ = 0;
    int houseNumber_ = 0;
    std::optional<std::string> name_;
    int familyNumber_ = 0;
    int budget_ = 0;
    int value_ = 0;
    int field0x120_ = 0;
    std::uint32_t flags_ = 0;
    std::vector<std::uint32_t> members_;
    int field0x13C_ = 0;
    std::vector<std::int16_t> field0x14E_;
};

}  // namespace SimsEngine::Formats
