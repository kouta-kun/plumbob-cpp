#include "SimsEngine/Simulation/SpecialEffectPrimitive.hpp"

#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult SpecialEffectPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    StackFrame& frame = *context.Frame;
    ISimulationHost* host = world.Host;
    auto& ticks = world.PrimitiveTicks;
    const std::shared_ptr<StackFrame> frameKey = frame.shared_from_this();
    const int* entry = ticks.Find(frameKey);
    if (entry == nullptr) {
        if (host == nullptr) {
            world.Globals.at(StartIndex) = StartValue;
            world.GlobalObjectTableEffectWords.Set(StartIndex, StartValue);
        } else {
            host->SetEffectWord(StartIndex, StartValue);
        }
        ticks.Set(frameKey, Starting);
        return PrimitiveResult::Stop;
    }
    const int tick = *entry;
    if (tick == Starting) {
        ticks.Set(frameKey, Starting + 1);
        XObject* stackObject = context.StackObject();
        if (stackObject == nullptr) throw SimulationException(SimulationError::CouldNotFindObjectReference);
        const DataOwner owner = (operand[4] & LocalValueFlag) != 0 ? DataOwner::Local : DataOwner::Literal;
        const std::int16_t value =
            Variables::Get(context, owner, static_cast<std::int16_t>(operand[0] | operand[1] << 8));
        const SpecialEffectRequest request{value * MillisecondsPerUnit, operand[2], operand[3], operand[4], operand[5]};
        const bool started =
            host == nullptr
                ? StartHeadless(world, me, stackObject, request,
                                dynamic_cast<const Content::BehaviorScope*>(frame.Table.get()), frame.TreeId)
                : host->PlaySpecialEffect(me, stackObject, request);
        if (started) return PrimitiveResult::Stop;
    }
    ticks.Remove(frameKey);
    return PrimitiveResult::True;
}

bool SpecialEffectPrimitive::StartHeadless(SimulationWorld& world, XObject* me, XObject* stackObject,
                                           const SpecialEffectRequest& request, const Content::BehaviorScope* scope,
                                           std::int16_t treeId) {
    if (!world.AllowsPictureInPicture(me, request.Byte4)) return false;
    if ((request.Byte4 & 0x40) == 0) world.DispatchNotice(0x10c, 0);
    world.RecordPictureInPicture(me, stackObject, request, scope, treeId);
    return world.HeadlessSpecialEffects.TryStart(me, stackObject, request);
}

}  // namespace SimsEngine::Simulation
