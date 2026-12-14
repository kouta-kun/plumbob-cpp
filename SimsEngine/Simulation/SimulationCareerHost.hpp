#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace SimsEngine::Simulation {

// Declared in WorldEntities.cs.
class ISimulationCareerHost {
public:
    virtual ~ISimulationCareerHost() = default;
    virtual std::vector<int> CareerTable() const = 0;
    virtual bool CareerExists(std::int16_t career) const = 0;
    virtual std::optional<std::int16_t> JobData(std::int16_t career, std::int16_t level, std::int16_t field) const = 0;
    virtual bool TryGetCareerUniform(std::int16_t career, std::int16_t level, bool female, std::string& meshTemplate,
                                     std::string& skinTemplate) const {
        static_cast<void>(career);
        static_cast<void>(level);
        static_cast<void>(female);
        meshTemplate.clear();
        skinTemplate.clear();
        return false;
    }
};

}  // namespace SimsEngine::Simulation
