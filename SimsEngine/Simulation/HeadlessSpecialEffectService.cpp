#include "SimsEngine/Simulation/HeadlessSpecialEffectService.hpp"

#include "Base/Exceptions.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"

namespace SimsEngine::Simulation {

bool HeadlessSpecialEffectService::TryStart(XObject* caller, XObject* stackObject,
                                            const SpecialEffectRequest& request) {
    if (!caller) throw Base::ArgumentNullException("caller");
    if (!stackObject) throw Base::ArgumentNullException("stackObject");
    dispatches_.push_back({caller->Id, stackObject->Id, request});
    return true;
}

}  // namespace SimsEngine::Simulation
