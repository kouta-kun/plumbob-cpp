#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"

namespace SimsEngine::Simulation {

class INeighborhoodFamilies {
public:
    virtual ~INeighborhoodFamilies() = default;
    virtual bool HasMember(std::int16_t familyNumber, int guid) = 0;
    virtual std::int16_t ActiveFamilyNumber() = 0;
    virtual bool Exists(std::int16_t familyNumber) = 0;
    virtual void AddMember(std::int16_t familyNumber, int guid) = 0;
    virtual void RemoveMember(std::int16_t familyNumber, int guid) = 0;
    virtual std::int16_t HouseNumberForMember(int guid) {
        static_cast<void>(guid);
        return 0;
    }
    virtual int HouseNumber(std::int16_t familyNumber) {
        static_cast<void>(familyNumber);
        return 0;
    }
    virtual std::uint32_t Flags(std::int16_t familyNumber) {
        static_cast<void>(familyNumber);
        return 0;
    }
    virtual std::vector<int> MemberGuids(std::int16_t familyNumber) {
        static_cast<void>(familyNumber);
        return {};
    }
};

}  // namespace SimsEngine::Simulation
