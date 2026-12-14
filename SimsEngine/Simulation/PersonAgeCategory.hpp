#pragma once

#include "SimsEngine/Simulation/WorldEntities.hpp"

namespace SimsEngine::Simulation {

class PersonAgeCategory {
public:
    static bool IsChild(std::int16_t age) { return age != 0 && age < 18; }
    static bool IsAdult(std::int16_t age) { return age == 0 || age >= 18; }
    static bool IsPet(XPerson* person);
    static bool IsChild(XPerson* person) { return !IsPet(person) && IsChild((*person)[PersonData::PersonAge]); }
    static char VoiceCode(XPerson* person);
};

}  // namespace SimsEngine::Simulation
