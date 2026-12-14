#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"

namespace SimsEngine::Formats {

struct BudgetDay {
    bool Valid = false;
    std::vector<std::int32_t> Values;
};

class SimulationState {
public:
    int Version() const { return version_; }
    bool Swap() const { return swap_; }
    const std::vector<std::int16_t>& Globals() const { return globals_; }
    std::optional<int> StoredGlobal16() const { return storedGlobal16_; }
    int Field0x98() const { return field0x98_; }
    std::int16_t Field0x1A8() const { return field0x1A8_; }
    int Field0x90() const { return field0x90_; }
    int Field0xAC() const { return field0xAC_; }
    int StoredTime() const { return storedTime_; }
    int Field0x94() const { return field0x94_; }
    int Field0x9C() const { return field0x9C_; }
    int Field0xA0() const { return field0xA0_; }
    int Field0xA4() const { return field0xA4_; }
    const std::vector<BudgetDay>& BudgetDays() const { return budgetDays_; }

    SimulationState WithBudgetDays(std::vector<BudgetDay> budgetDays) const;
    SimulationState WithValuation(int fieldA0, int fieldA4) const;
    static SimulationState Read(const IffFile& file, const IffChunk& chunk);
    // An empty span keeps the stored globals.
    Base::Bytes WriteChunkData(std::optional<std::uint32_t> randomState = std::nullopt,
                               std::span<const std::int16_t> globals = {}) const;

private:
    SimulationState() = default;
    void WriteInt16(Base::Bytes& output, std::int16_t value) const;
    void WriteInt32(Base::Bytes& output, std::int32_t value) const;

    int version_ = 0;
    bool swap_ = false;
    std::vector<std::int16_t> globals_;
    std::optional<int> storedGlobal16_;
    int field0x98_ = 0;
    std::int16_t field0x1A8_ = 0;
    int field0x90_ = 0;
    int field0xAC_ = 0;
    int storedTime_ = 0;
    int field0x94_ = 0;
    int field0x9C_ = 0x1194;
    int field0xA0_ = 0;
    int field0xA4_ = 0;
    std::vector<BudgetDay> budgetDays_;
};

}  // namespace SimsEngine::Formats
