#pragma once

#include "SimsEngine/Simulation/Labels.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class Find5WorstMotivesPrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static const std::array<Motive, 8> Candidates;
    static constexpr int TypeField = 9;
    static constexpr int Found = 5;
    static constexpr std::uint16_t MaximumSearchType = 2;
    static constexpr double Tolerance = 0.01;
    static XPerson* Subject(const TreeContext& context, std::int16_t subject);
    static std::vector<Motive> WorstFirst(XPerson* person);
    static int Compare(XPerson* person, Motive first, Motive second);
};

}  // namespace SimsEngine::Simulation
