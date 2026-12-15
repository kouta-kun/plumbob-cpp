#include "SimsSimulation/AutonomyHost.hpp"

#include "Base/Exceptions.hpp"
#include "SimsEngine/Simulation/Labels.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Simulation;

AutonomyHost::AutonomyHost(SimulationWorld& world, int lotKey, std::function<bool()> paused, ScoreFunction scoreAutonomy,
                           DirectsFunction directsAutonomy, SelectFunction selectAutonomy)
    : world_(world),
      lotKey_(lotKey),
      paused_(std::move(paused)),
      scoreAutonomy_(std::move(scoreAutonomy)),
      directsAutonomy_(std::move(directsAutonomy)),
      selectAutonomy_(std::move(selectAutonomy)) {
    if (!paused_) throw Base::ArgumentNullException("paused");
}

float AutonomyHost::ScoreAutonomy(XPerson* person, XObject* target, std::int16_t actionIndex, const std::string& actionName,
                                  float score) {
    return scoreAutonomy_ ? scoreAutonomy_(person, target, actionIndex, actionName, score) : score;
}

bool AutonomyHost::DirectsAutonomy(XPerson* person) { return directsAutonomy_ && directsAutonomy_(person); }

std::optional<int> AutonomyHost::SelectAutonomyCandidate(const AutonomySelectionContext& context,
                                                         const std::vector<AutonomyCandidateSnapshot>& candidates) {
    return selectAutonomy_ ? selectAutonomy_(context, candidates) : std::nullopt;
}

AutonomyLot AutonomyHost::AutonomyLotState() {
    std::int16_t homeFamily = world_[SimulationGlobal::CurrentFamily];
    if (homeFamily == 0) {
        homeFamily = 0;
        for (XObject* object : world_.WalkOrder) {
            auto* person = dynamic_cast<XPerson*>(object);
            if (person && (*person)[PersonData::PersonType] == 0) {
                homeFamily = (*person)[PersonData::FamilyNumber];
                break;
            }
        }
    }
    XPerson* activePerson = world_.ActivePersonAt(0);
    if (!activePerson) {
        if (const auto activeId = world_.ActivePersonRecordId(0)) activePerson = dynamic_cast<XPerson*>(world_.ObjectById(*activeId));
    }
    if (!activePerson) {
        for (XObject* object : world_.WalkOrder) {
            auto* person = dynamic_cast<XPerson*>(object);
            if (person && person->SelectionWord5CC() != 0) {
                activePerson = person;
                break;
            }
        }
    }
    AutonomyLot lot;
    lot.Forced = world_.AutonomyForced().value_or(false);
    lot.Paused = paused_();
    lot.FlagB = false;
    lot.LotKey = homeFamily != 0 ? homeFamily : lotKey_;
    lot.LotId = homeFamily;
    lot.Rotation = world_.LotTransformParameter;
    lot.ActivePerson = activePerson;
    return lot;
}

}  // namespace SimsSimulation
