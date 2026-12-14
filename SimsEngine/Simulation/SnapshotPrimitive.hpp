#pragma once

#include "SimsEngine/Simulation/ObjectPosition.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class SnapshotPrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static constexpr std::int16_t StackObjectMode = 1;
    static constexpr std::int16_t FrontMode = 2;
    static constexpr std::uint8_t DifferenceFlag = 1;
    static constexpr std::uint8_t SlotFlag = 4;
    struct Displacements {
        int X = 0;
        int Y = 0;
        int Direction = 0;
    };
    struct SlotProjection {
        XObject* Target = nullptr;
        ObjectPosition Position{};
        int SnapTargetSlot = 0;
        bool SnapTargetFlag = false;
        int Direction = 0;
    };
    static Displacements ComputeAnimatorDisplacements(XObject* me, XObject* target, ObjectPosition position, int snapTargetSlot,
                                                      int directionMask, std::uint8_t flags);
    static PrimitiveResult ApplyFailureTail(SimulationWorld& world, XObject* me, std::uint8_t flags, PrimitiveResult result);
    static SlotProjection ProjectSlot(SimulationWorld& world, XObject* me, XObject* stackObject, const RoutingSlotRequest& slot);
};

}  // namespace SimsEngine::Simulation
