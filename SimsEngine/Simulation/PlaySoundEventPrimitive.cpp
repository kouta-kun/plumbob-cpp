#include "SimsEngine/Simulation/PlaySoundEventPrimitive.hpp"

#include <string>
#include <utility>

#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/ResourceReader.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult PlaySoundEventPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    StackFrame& frame = *context.Frame;
    const auto eventId = static_cast<std::int16_t>(operand[0] | operand[1] << 8);
    const std::uint8_t flags = operand[FlagsField];
    const bool useMe = flags == AnyOwnerFlags || (flags & StackObjectOwnerMask) == 0;
    std::int16_t ownerId = 0;
    if (useMe) {
        ownerId = me->Id;
    } else if (XObject* stackObject = context.StackObject()) {
        ownerId = stackObject->Id;
    } else {
        ownerId = !me->HasRequestKey ? frame.StackObject : static_cast<std::int16_t>(0);
    }
    ISimulationHost* host = world.Host;
    if (host != nullptr) {
        if ((host->PlaySoundEvent(BankOne, eventId) || host->PlaySoundEvent(BankTwo, eventId)) && ownerId != 0)
            host->PlayPositionalSound(ownerId);
    } else if (const auto* scope = dynamic_cast<const Content::BehaviorScope*>(frame.Table.get());
               world.PlaySoundEvent && scope != nullptr) {
        const auto play = world.PlaySoundEvent;
        const auto id = static_cast<std::uint16_t>(eventId);
        std::shared_ptr<const Formats::IffFile> file;
        const Formats::IffChunk* chunk = nullptr;
        if (const auto* privateChunk = scope->Private->Find(Formats::ResourceType::Fwav, id)) {
            file = scope->Private;
            chunk = privateChunk;
        } else {
            const Formats::IffChunk* semiGlobalChunk =
                scope->SemiGlobal != nullptr ? scope->SemiGlobal->Find(Formats::ResourceType::Fwav, id) : nullptr;
            if (semiGlobalChunk != nullptr) {
                file = scope->SemiGlobal;
                chunk = semiGlobalChunk;
            } else {
                file = scope->Global;
                chunk = scope->Global->Find(Formats::ResourceType::Fwav, id);
            }
        }
        if (chunk != nullptr) {
            Formats::ResourceReader reader = file->Reader(*chunk);
            const std::string name = reader.CString();
            const bool pan = flags == AnyOwnerFlags || (flags & 8) == 0;
            const bool zoom = flags == AnyOwnerFlags || (flags & 4) == 0;
            if (world.DeferringDialogSoundOwner == me)
                world.TransientSliceSounds.push_back(DeferredDialogSoundCue{name, ownerId, pan, zoom});
            else
                play(name, ownerId, pan, zoom);
        }
    }
    return PrimitiveResult::True;
}

}  // namespace SimsEngine::Simulation
