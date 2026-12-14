#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include "Base/Text.hpp"
#include "SimsEngine/Formats/IffFile.hpp"

namespace SimsEngine::Formats {

struct SimulatorConstant {
    std::string Name;
    float Value = 0;
    std::string Description;
    friend bool operator==(const SimulatorConstant&, const SimulatorConstant&) = default;
};

// Loaded from Global.iff FCNS chunks.
class SimulatorConstants {
public:
    static const SimulatorConstants& Empty();
    const std::vector<SimulatorConstant>& Entries() const { return entries_; }

    static SimulatorConstants Read(const IffFile& file, const IffChunk& chunk);
    float Get(const std::string& name, float defaultValue) const;

private:
    explicit SimulatorConstants(std::vector<SimulatorConstant> entries);

    std::unordered_map<std::string, float, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual> values_;
    std::vector<SimulatorConstant> entries_;
};

}  // namespace SimsEngine::Formats
