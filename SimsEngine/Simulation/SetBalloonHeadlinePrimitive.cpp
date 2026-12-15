#include "SimsEngine/Simulation/SetBalloonHeadlinePrimitive.hpp"

#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/Sprite.hpp"
#include "SimsEngine/Simulation/IconGroupSpriteIds.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult SetBalloonHeadlinePrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    StackFrame& frame = *context.Frame;
    ISimulationHost* host = world.Host;
    const auto word0 = static_cast<std::int16_t>(operand[0] | operand[1] << 8);
    XObject* owner = (word0 & 1) == 0 ? me : world.ObjectByStackObject(me, frame.StackObject);
    if (owner == nullptr) throw SimulationException(SimulationError::NoStackObjectPresentWhenRequired);
    const int priority = operand[3] == PriorityTwoTable ? 2 : 1;
    const auto value = static_cast<std::int16_t>(operand[4] | operand[5] << 8);
    const int flags = operand[6] | operand[7] << 8;
    if (value != 0 && operand[6] > 3) throw SimulationException(SimulationError::BalloonTypeIsInvalid);
    if (host == nullptr) {
        if (owner->RuntimeSlots.empty()) return PrimitiveResult::True;
        const std::shared_ptr<ObjectRuntimeSlot> slot = owner->RuntimeSlots[0];
        if (slot->ReadWord(0x10) != 0 && priority < slot->ReadWord(0x34)) return PrimitiveResult::True;
        slot->WriteWord(0x34, priority);
        if (value == 0) {
            slot->ActivateForTicks(0);
            return PrimitiveResult::True;
        }
        if (operand[3] == TypeBalloonTable) {
            int typeKey = 0;
            if (!TryGetHostlessTypeSelectorKey(world, me, frame, word0, operand[2], typeKey))
                return PrimitiveResult::True;
            slot->SetSelectorSprite(typeKey);
        } else {
            const int icon = operand[2] + ((flags & 0x1000) != 0 ? me->Temporaries.at(0) : 0);
            const std::int16_t spriteId = IconGroupSpriteIds::GetSpriteId(operand[3], icon);
            const auto file = world.GlobalSprites;
            const Formats::IffChunk* chunk =
                spriteId == 0 || file == nullptr
                    ? nullptr
                    : file->Find(Formats::ResourceType::Spr1, static_cast<std::uint16_t>(spriteId));
            if (chunk == nullptr) return PrimitiveResult::True;
            const int frameCount = static_cast<int>(Formats::Sprite::Read(*file, *chunk).Frames().size()) / 3;
            if (frameCount == 0) return PrimitiveResult::True;

            const bool backwards = (flags & 0x400) != 0;
            const std::int16_t labelSpriteId = (flags & 0x200) != 0
                                                   ? IconGroupSpriteIds::GetSpriteId(LabelTable, LabelIndex)
                                                   : static_cast<std::int16_t>(0);
            slot->SetRendererSprite(spriteId, frameCount, backwards, 0, 0, false);
            slot->WriteWord(0x2c, IconGroupSpriteIds::GetBalloonSpriteId(operand[6]));
            slot->WriteWord(0x30, labelSpriteId);
            slot->WriteWord(0x38, (flags & 0x100) != 0 ? 1 : 0);
        }

        if (operand[3] == TypeBalloonTable) {
            slot->WriteWord(0x2c, IconGroupSpriteIds::GetBalloonSpriteId(operand[6]));
            slot->WriteWord(0x30, (flags & 0x200) != 0 ? IconGroupSpriteIds::GetSpriteId(LabelTable, LabelIndex) : 0);
            slot->WriteWord(0x38, (flags & 0x100) != 0 ? 1 : 0);
        }
        if (value == Permanent)
            slot->ActivateForTicks(-1);
        else if ((flags & 0x800) != 0)
            slot->ActivateForLoops(value);
        else
            slot->ActivateForTicks(value);
        world.DisplayRefreshRequested = true;
        if (owner->ClockManagerIndex > 0)
            world.ClockManager.SetWaitTicksAt(owner->ClockManagerIndex, ClearIdleWaitTicks);
        return PrimitiveResult::True;
    }
    if (!host->HasBalloonEntries(owner)) return PrimitiveResult::True;
    if (!host->ClaimBalloon(owner, priority)) return PrimitiveResult::True;
    if (value == 0) {
        host->SetBalloonState(owner, 0);
        return PrimitiveResult::True;
    }
    const int text = operand[2] + ((flags & 0x1000) != 0 ? me->Temporaries.at(0) : 0);
    if (operand[3] == TypeBalloonTable) {
        if (!ShowTypeBalloon(context, *host, owner, word0, operand[2])) return PrimitiveResult::True;
    } else if (!host->ShowBalloonText(operand[3], text, (flags >> 10) & 0xff01)) {
        return PrimitiveResult::True;
    }
    const int duration = host->BalloonDuration(operand[6]);
    const std::int16_t label =
        (flags & 0x200) != 0 ? host->BalloonString(LabelTable, LabelIndex) : static_cast<std::int16_t>(0);
    host->SetBalloonFields(owner, duration, label, (flags & 0x100) != 0);
    if (value == Permanent)
        host->SetBalloonState(owner, value);
    else if ((flags & 0x800) == 0)
        host->SetBalloonState(owner, value);
    else
        host->SetBalloonStateTimed(owner, value);
    host->RefreshDisplay();
    host->NotifyObjectTable(owner);
    return PrimitiveResult::True;
}

bool SetBalloonHeadlinePrimitive::TryGetHostlessTypeSelectorKey(SimulationWorld& world, XObject* me, StackFrame& frame,
                                                                std::int16_t word0, std::uint8_t selector,
                                                                int& typeKey) {
    typeKey = 0;
    switch (selector) {
        case 0: {
            XObject* entry = me->ObjectTableEntry(frame.StackObject);
            return MasterTypeKey(world, entry != nullptr ? entry->TypeRecord.get() : nullptr, typeKey);
        }
        case 1: {
            const auto* neighbor = world.Neighbors.Find(frame.StackObject);
            if (neighbor == nullptr || (*neighbor)->TypeRecordKey == 0) return false;
            typeKey = MasterTypeKey(world, (*neighbor)->TypeRecordKey);
            return true;
        }
        case 2: {
            const int index = word0 >> 1;
            if (index < 0 || index >= static_cast<int>(frame.Locals.size()))
                throw SimulationException(SimulationError::LocalOutOfRange);
            XObject* entry = me->ObjectTableEntry(frame.Locals[static_cast<std::size_t>(index)]);
            return MasterTypeKey(world, entry != nullptr ? entry->TypeRecord.get() : nullptr, typeKey);
        }
        default:
            return false;
    }
}

bool SetBalloonHeadlinePrimitive::MasterTypeKey(SimulationWorld& world, const TypeRecord* type, int& typeKey) {
    if (type == nullptr) {
        typeKey = 0;
        return false;
    }
    typeKey = type->AlternativeTypeKey ? *type->AlternativeTypeKey : MasterTypeKey(world, type->Key);
    return true;
}

int SetBalloonHeadlinePrimitive::MasterTypeKey(SimulationWorld& world, int typeKey) {
    const TypeRecord* loadedType = nullptr;
    for (const XObject* item : world.WalkOrder) {
        if (item->TypeRecord != nullptr && item->TypeRecord->Key == typeKey) {
            loadedType = item->TypeRecord.get();
            break;
        }
    }
    if (loadedType != nullptr && loadedType->AlternativeTypeKey) return *loadedType->AlternativeTypeKey;
    const auto& registry = world.ObjectRegistry;
    const auto entry = registry != nullptr ? registry->Find(static_cast<std::uint32_t>(typeKey)) : nullptr;
    const auto alternative = entry == nullptr ? nullptr : registry->FindAlternativeType(*entry);
    return alternative == nullptr ? typeKey : static_cast<int>(alternative->Guid());
}

bool SetBalloonHeadlinePrimitive::ShowTypeBalloon(const TreeContext& context, ISimulationHost& host, XObject* owner,
                                                  std::int16_t word0, std::uint8_t selector) {
    XObject* me = context.Me;
    StackFrame& frame = *context.Frame;
    switch (selector) {
        case 0:
            return ShowAlternative(host, owner, me->ObjectTableEntry(frame.StackObject));
        case 1: {
            const int value = host.ListEntryValue(frame.StackObject);
            if (value == 0) return false;
            host.ShowBalloonForValue(owner, value);
            return true;
        }
        case 2: {
            const int index = word0 >> 1;
            if (index < 0 || index >= static_cast<int>(frame.Locals.size()))
                throw SimulationException(SimulationError::LocalOutOfRange);
            return ShowAlternative(host, owner,
                                   me->ObjectTableEntry(frame.Locals[static_cast<std::size_t>(index)]));
        }
        default:
            return false;
    }
}

bool SetBalloonHeadlinePrimitive::ShowAlternative(ISimulationHost& host, XObject* owner, XObject* entry) {
    if (entry == nullptr) return false;
    const auto type = entry->TypeRecord;
    if (type == nullptr) return false;
    host.ShowBalloonForType(owner, host.AlternativeObjectType(type));
    return true;
}

}  // namespace SimsEngine::Simulation
