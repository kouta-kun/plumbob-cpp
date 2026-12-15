#include "SimsEngine/Simulation/TutorialPrimitive.hpp"

#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult TutorialPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    switch (operand[0]) {
        case ClaimMode:
            if (world.TutorialOwner != nullptr) return PrimitiveResult::False;
            SetOwner(world, me);
            return PrimitiveResult::True;
        case ReleaseMode:
            if (world.TutorialOwner != me) return PrimitiveResult::False;
            SetOwner(world, nullptr);
            return PrimitiveResult::True;
        default:
            throw SimulationException(SimulationError::InvalidActionInTutorialPrimitive);
    }
}

void TutorialPrimitive::SetOwner(SimulationWorld& world, XObject* owner) {
    XObject* previous = world.TutorialOwner;
    if (previous != nullptr) {
        if (ISimulationHost* host = world.Host) {
            if (host->DialogRecordState(previous)) host->DismissDialogRecords(previous);
        } else {
            for (const auto& record : world.DialogRecords) {
                if (record->Owner != previous) continue;
                record->State = 5;
                record->Visible = false;
            }
            world.SyncGenericSimsCall03DialogHandle();
        }
    }
    world.TutorialOwner = owner;
    world.DispatchNotice(TutorialNotice, 0);
}

}  // namespace SimsEngine::Simulation
