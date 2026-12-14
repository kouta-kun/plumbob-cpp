#pragma once

#include "SimsEngine/Simulation/WorldEntities.hpp"

namespace SimsEngine::Simulation {

struct HeadlessSpecialEffectDispatch {
    int CallerId = 0;
    int StackObjectId = 0;
    SpecialEffectRequest Request;
};

class HeadlessSpecialEffectService {
public:
    const std::vector<HeadlessSpecialEffectDispatch>& Dispatches() const { return dispatches_; }
    bool TryStart(XObject* caller, XObject* stackObject, const SpecialEffectRequest& request);

private:
    std::vector<HeadlessSpecialEffectDispatch> dispatches_;
};

}  // namespace SimsEngine::Simulation
