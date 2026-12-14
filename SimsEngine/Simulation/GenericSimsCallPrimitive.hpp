#pragma once

#include "SimsEngine/Simulation/GenericSimsCallRequestQueue.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class GenericSimsCallPrimitive {
public:
    static const std::vector<std::uint32_t> CaseAddresses;
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static constexpr std::int16_t LastCall = 0x2b;
    static constexpr std::uint32_t InvalidCallAddress = 0x45145f;
    static PrimitiveResult ExecuteCallFifteen(const TreeContext& context, XObject* me);
    static PrimitiveResult ExecuteCallSeventeen(const TreeContext& context, XObject* me);
    static PrimitiveResult ExecuteCallTen(const TreeContext& context, XObject* me);
    static PrimitiveResult ExecuteCallTwentyTwo(const TreeContext& context, XObject* me);
    static PrimitiveResult ExecuteCallOne(const TreeContext& context, XObject* me);
    static PrimitiveResult ExecuteCallTwentySix(const TreeContext& context, XObject* me);
    static PrimitiveResult ExecuteCallTwentyFour(const TreeContext& context, XObject* me);
    static PrimitiveResult ExecuteCallEleven(const TreeContext& context, XObject* me);
    static XPerson* ResolveActionGroupPerson(const TreeContext& context, XObject* me);
    static PrimitiveResult ExecuteCallActionGroups(const TreeContext& context, XObject* me, XPerson* resolvedPerson, int groupCount);
    static PrimitiveResult ExecuteCallActionGroupLookup(const TreeContext& context, XObject* me, XPerson* resolvedPerson, bool returnCount);
    static PrimitiveResult ExecuteCallTwenty(const TreeContext& context);
    static void PlaceCallTwentyFallbackPerson(const TreeContext& context, XPerson* person);
    static PrimitiveResult ExecuteCallThirteenOrFourteen(const TreeContext& context, XObject* me, int value);
    static PrimitiveResult ExecuteCallInitialization(const TreeContext& context, int mode);
    static PrimitiveResult ExecuteCallTwentySevenOrTwentyEight(const TreeContext& context, XObject* me,
                                                                GenericSimsCallRequestKind requestKind);
    static PrimitiveResult ExecuteCallSix(const TreeContext& context);
    static PrimitiveResult ExecuteAddToFamily(const TreeContext& context, std::int16_t familyNumber);
    static bool AddToFamily(SimulationWorld& world, NeighborState* neighbor, INeighborhoodFamilies& families, std::int16_t familyNumber);
    static bool RemoveFromFamily(SimulationWorld& world, NeighborState* neighbor);
};

}  // namespace SimsEngine::Simulation
