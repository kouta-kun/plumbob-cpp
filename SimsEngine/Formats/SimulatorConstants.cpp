#include "SimsEngine/Formats/SimulatorConstants.hpp"

#include <cstring>

#include "Base/BinaryPrimitives.hpp"

namespace SimsEngine::Formats {

SimulatorConstants::SimulatorConstants(std::vector<SimulatorConstant> entries) : entries_(std::move(entries)) {
    for (const auto& entry : entries_) values_.try_emplace(entry.Name, entry.Value);
}

const SimulatorConstants& SimulatorConstants::Empty() {
    static const SimulatorConstants empty{{}};
    return empty;
}

SimulatorConstants SimulatorConstants::Read(const IffFile& file, const IffChunk& chunk) {
    if (chunk.Type != ResourceType::Fcns)
        throw Base::ArgumentException("Expected an FCNS chunk, got " + chunk.Type.ToString() + ".");

    auto reader = file.Reader(chunk);
    const auto reserved = reader.U32();
    if (reserved != 0) throw reader.Error("reserved header word is " + std::to_string(reserved) + ", expected 0");
    const auto version = reader.S32();
    if (version != 1)
        throw reader.Error("FCNS version " + std::to_string(version) +
                           " is not supported by the original Sims format reader");
    if (std::memcmp(reader.Bytes(4).data(), "SNCF", 4) != 0) throw reader.Error("missing the SNCF FCNS signature");
    const auto count = reader.S32();
    if (count < 0 || count > reader.Remaining() / 8)
        throw reader.Error("FCNS entry count " + std::to_string(count) + " cannot fit in " +
                           std::to_string(reader.Remaining()) + " bytes");

    std::vector<SimulatorConstant> entries(count);
    for (auto& entry : entries) {
        entry.Name = reader.EvenPaddedString();
        entry.Value = Base::BinaryPrimitives::Int32BitsToSingle(reader.S32());
        entry.Description = reader.EvenPaddedString();
    }
    if (reader.Remaining() != 0)
        throw reader.Error(std::to_string(reader.Remaining()) + " trailing bytes after " + std::to_string(count) +
                           " FCNS entries");
    return SimulatorConstants(std::move(entries));
}

float SimulatorConstants::Get(const std::string& name, float defaultValue) const {
    const auto found = values_.find(name);
    return found == values_.end() ? defaultValue : found->second;
}

}  // namespace SimsEngine::Formats
