#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include <span>

namespace SimsEngine::Simulation {

class PersonInteractionStack {
public:
    static bool Push(XPerson* person, XObject* target, TreeStack& stack, const std::shared_ptr<const ITreeTable>& table,
                     std::int16_t treeId, std::int16_t stackObjectKey, bool flag = false, std::int16_t codeOwner = 0);
    static bool Push(XPerson* person, XObject* target, TreeStack& stack, const std::shared_ptr<const ITreeTable>& table,
                     std::int16_t treeId, std::int16_t stackObjectKey, std::span<const std::int16_t> parameters,
                     bool flag = false, std::int16_t codeOwner = 0);
    static void Register(XPerson* person, XObject* target, int depth, bool flag);
    static void Release(XPerson* person, int currentDepth);
};

}  // namespace SimsEngine::Simulation
