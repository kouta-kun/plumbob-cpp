#include "SimsEngine/Formats/SimulationState.hpp"

#include <string>

#include "Base/BinaryPrimitives.hpp"
#include "SimsEngine/Formats/PersistStream.hpp"

namespace SimsEngine::Formats {

namespace BinaryPrimitives = Base::BinaryPrimitives;

SimulationState SimulationState::WithBudgetDays(std::vector<BudgetDay> budgetDays) const {
    auto state = *this;
    state.budgetDays_ = std::move(budgetDays);
    return state;
}

SimulationState SimulationState::WithValuation(int fieldA0, int fieldA4) const {
    auto state = *this;
    state.field0xA0_ = fieldA0;
    state.field0xA4_ = fieldA4;
    return state;
}

SimulationState SimulationState::Read(const IffFile& file, const IffChunk& chunk) {
    PersistReader stream(file, chunk);
    SimulationState state;
    const auto data = chunk.Data();
    state.swap_ = data.Span()[0] != 0;
    const auto version = stream.Version();
    state.version_ = version;
    state.globals_ = stream.Int16s(version < 0x12 ? 0x10 : version < 0x41 ? 0x20 : 0x40);
    if (version < 0x12) state.storedGlobal16_ = stream.Int32();
    state.field0x98_ = stream.Int32();
    state.field0x1A8_ = stream.Int16();
    state.field0x90_ = version > 1 ? stream.Int32() : 0;
    if (version > 0xd) {
        state.field0xAC_ = stream.Int32();
        state.storedTime_ = stream.Int32();
    }
    state.field0x94_ = version >= 0xf ? stream.Int32() : 0;
    if (version >= 0x25) {
        state.field0x9C_ = stream.Int32();
        state.field0xA0_ = stream.Int32();
        state.field0xA4_ = stream.Int32();
    }
    if (version >= 0x26) {
        for (int day = 0; day < 6; day++) {
            const bool valid = stream.Int32() != 0;
            std::vector<std::int32_t> values(valid ? 8 : 7);
            for (auto& value : values) value = stream.Int32();
            state.budgetDays_.push_back(BudgetDay{valid, std::move(values)});
        }
    }
    return state;
}

Base::Bytes SimulationState::WriteChunkData(std::optional<std::uint32_t> randomState,
                                            std::span<const std::int16_t> globals) const {
    const auto name = "SIMI version " + std::to_string(version_);
    if (version_ < 0) throw Base::InvalidDataException("Invalid " + name + ".");
    const int globalCount = version_ < 0x12 ? 0x10 : version_ < 0x41 ? 0x20 : 0x40;
    if (static_cast<int>(globals_.size()) != globalCount)
        throw Base::InvalidDataException(name + " needs " + std::to_string(globalCount) + " globals, found " +
                                         std::to_string(globals_.size()) + ".");
    if (!globals.empty() && static_cast<int>(globals.size()) < globalCount)
        throw Base::InvalidDataException(name + " needs " + std::to_string(globalCount) + " globals, the replacement has " +
                                         std::to_string(globals.size()) + ".");
    if (version_ < 0x12 && !storedGlobal16_) throw Base::InvalidDataException(name + " needs its legacy global 16 value.");
    if (version_ >= 0x26 && budgetDays_.size() != 6)
        throw Base::InvalidDataException(name + " needs six budget days, found " + std::to_string(budgetDays_.size()) + ".");

    Base::Bytes output{static_cast<std::uint8_t>(swap_ ? 1 : 0), 0, 0, 0};
    // Persist header version is always little-endian even when Swap is true.
    output.resize(8);
    BinaryPrimitives::WriteInt32LittleEndian(std::span(output).subspan(4), version_);
    for (const char c : {'I', 'M', 'I', 'S'}) output.push_back(static_cast<std::uint8_t>(c));

    for (int index = 0; index < globalCount; index++)
        WriteInt16(output, globals.empty() ? globals_[index] : globals[index]);
    if (version_ < 0x12) WriteInt32(output, *storedGlobal16_);
    WriteInt32(output, field0x98_);
    WriteInt16(output, field0x1A8_);
    if (version_ > 1) WriteInt32(output, field0x90_);
    if (version_ > 0x0d) {
        WriteInt32(output, static_cast<std::int32_t>(randomState.value_or(static_cast<std::uint32_t>(field0xAC_))));
        WriteInt32(output, storedTime_);
    }
    if (version_ >= 0x0f) WriteInt32(output, field0x94_);
    if (version_ >= 0x25) {
        WriteInt32(output, field0x9C_);
        WriteInt32(output, field0xA0_);
        WriteInt32(output, field0xA4_);
    }
    if (version_ >= 0x26) {
        for (const auto& day : budgetDays_) {
            const int expected = day.Valid ? 8 : 7;
            if (static_cast<int>(day.Values.size()) != expected)
                throw Base::InvalidDataException("SIMI budget day needs " + std::to_string(expected) + " values, found " +
                                                 std::to_string(day.Values.size()) + ".");
            WriteInt32(output, day.Valid ? 1 : 0);
            for (const auto value : day.Values) WriteInt32(output, value);
        }
    }
    return output;
}

void SimulationState::WriteInt16(Base::Bytes& output, std::int16_t value) const {
    std::uint8_t bytes[2];
    if (swap_)
        BinaryPrimitives::WriteInt16BigEndian(bytes, value);
    else
        BinaryPrimitives::WriteInt16LittleEndian(bytes, value);
    output.insert(output.end(), bytes, bytes + 2);
}

void SimulationState::WriteInt32(Base::Bytes& output, std::int32_t value) const {
    std::uint8_t bytes[4];
    if (swap_)
        BinaryPrimitives::WriteInt32BigEndian(bytes, value);
    else
        BinaryPrimitives::WriteInt32LittleEndian(bytes, value);
    output.insert(output.end(), bytes, bytes + 4);
}

}  // namespace SimsEngine::Formats
