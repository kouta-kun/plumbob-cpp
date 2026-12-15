#include "SimsEngine/Simulation/PersonAgeCategory.hpp"

#include "SimsEngine/Simulation/WorldEntities.hpp"

namespace SimsEngine::Simulation {

bool PersonAgeCategory::IsPet(XPerson* person) {
    return person->AnimatorBodyStringMode >= 2 || ((*person)[PersonData::Gender] & 6) != 0;
}

char PersonAgeCategory::VoiceCode(XPerson* person) {
    return IsChild(person) ? 'k' : ((*person)[PersonData::Gender] & 1) != 0 ? 'f' : 'm';
}

}  // namespace SimsEngine::Simulation
