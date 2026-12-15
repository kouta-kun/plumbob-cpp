#include "SimsEngine/Simulation/RemoveObjectInstancePrimitive.hpp"

#include <algorithm>

#include "SimsEngine/Formats/ObjectDefinition.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult RemoveObjectInstancePrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    const auto selector = static_cast<std::int16_t>(operand[0] | operand[1] << 8);
    const std::uint8_t flags = operand[2];
    std::int16_t id = 0;
    switch (selector) {
        case 0: id = context.Me->Id; break;
        case 1: id = context.Frame->StackObject; break;
        case 2: id = 0; break;
        default: throw SimulationException(SimulationError::IllegalOwnerFieldInDataReference);
    }
    SimulationWorld& world = *context.World;
    const std::int16_t runningObjectId = context.Me->Id;
    XObject* item = world.ObjectById(id);
    if (world.CaptureExecutionTrace && item != nullptr)
        world.ObjectRemovalTrace.push_back(
            ObjectRemovalDiagnostic{context.Me->Id, id, item->Id, world.CurrentExecutionLocation()});
    if (item == nullptr) return PrimitiveResult::False;
    XObject* selected = item;

    if (item->Definition.at(static_cast<std::size_t>(Formats::ObjdField::MasterId)) != 0 &&
        !SimulationWorld::HasFunction(item, 8)) {
        if (item->MultiTileMasterId != 0) {
            if (XObject* master = world.ObjectById(item->MultiTileMasterId)) item = master;
        }
    }

    const auto pending = [&world](std::int16_t objectId) {
        return std::find(world.PendingRemovals.begin(), world.PendingRemovals.end(), objectId) !=
               world.PendingRemovals.end();
    };
    const std::vector<XObject*> parents = world.RemovalGroupParents(item);
    const bool groupAlreadyPending = std::any_of(parents.begin(), parents.end(),
                                                 [&pending](const XObject* member) { return pending(member->Id); });
    if (!groupAlreadyPending && !pending(item->Id)) {
        if (item == selected && SimulationWorld::HasFunction(selected, 8)) {
            world.BeginObjectRemoval(item, 1);
        } else {
            for (XObject* member : world.MultiTileMembers(item)) world.BeginObjectRemoval(member, 1);
        }
        item->Flags &= ~PendingRemovalFlag;
        if ((flags & 2) != 0) item->Flags |= PendingRemovalFlag;
        world.PendingRemovals.push_back(item->Id);
    }
    if (auto* person = dynamic_cast<XPerson*>(selected)) world.SavePersonRecord(person);
    return id == runningObjectId && world.SelfRemovalEndsRun && (flags & 1) == 0 ? PrimitiveResult::Stop
                                                                                 : PrimitiveResult::True;
}

}  // namespace SimsEngine::Simulation
