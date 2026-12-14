#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "SimsEngine/Formats/Behavior.hpp"

namespace SimsEngine::Simulation {

// Declared in TreeStack.cs.
class ITreeTable {
public:
    virtual ~ITreeTable() = default;
    virtual std::shared_ptr<const Formats::Bhav> Find(std::int16_t id) const = 0;
    virtual std::shared_ptr<const std::vector<std::int16_t>> Constants(std::uint16_t id,
                                                                       bool allowTuningOverride = false) const {
        static_cast<void>(id);
        static_cast<void>(allowTuningOverride);
        return nullptr;
    }
};

}  // namespace SimsEngine::Simulation
