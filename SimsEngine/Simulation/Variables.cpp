#include "Base/FloatClass.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Simulation/FanSeasons.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"

namespace SimsEngine::Simulation {

XObject* TreeContext::StackObject() const { return World->ObjectByStackObject(Me, Frame->StackObject); }

std::int16_t Variable::Truncate(double value) {
    if (Base::IsNaN(value) || value >= 2147483648.0 || value < -2147483648.0) return 0;
    return static_cast<std::int16_t>(static_cast<std::int32_t>(value));
}

void Variables::Set(const TreeContext& context, DataOwner owner, std::int16_t data, std::int16_t value) {
    const auto variable = Reference(context, owner, data);
    if (variable.IsShort())
        variable.SetShort(value);
    else if (variable.IsFloat())
        variable.SetFloat(value);
    else
        throw SimulationException(SimulationError::ExpressionAttemptingToWriteInAReadOnlyArea);
}

XPerson* Variables::Person(XObject* item) {
    if (item->Definition.at(DefinitionTypeField) != XPerson::PersonType)
        throw Error(SimulationError::ObjectReferredToMustBeAPerson);
    auto* person = dynamic_cast<XPerson*>(item);
    if (!person)
        throw Base::InvalidOperationException("Object " + std::to_string(item->Id) +
                                              " has the person type but no person data.");
    return person;
}

Variable Variables::Element(std::vector<std::int16_t>& values, int index, bool reference, SimulationError error) {
    if (index < 0 || index >= static_cast<int>(values.size())) throw Error(error);
    return Variable::Of(values, index, reference);
}

// Slots[0] is reserved for overlap ancestry; containment slots start at index 1.
Variable Variables::Slot(XObject* item, std::int16_t data) {
    if (data < 0 || data + 1 >= static_cast<int>(item->Slots.size()))
        throw Error(SimulationError::SlotNumberOutOfRange);
    return Variable::ReadOnly(item->Slots[static_cast<std::size_t>(data) + 1]);
}

std::int16_t Variables::Temporary(XObject* me, std::int16_t data, SimulationError error) {
    if (data < 0 || data > 7) throw Error(error);
    return me->Temporaries[static_cast<std::size_t>(data)];
}

Variable Variables::Access(const TreeContext& context, DataOwner owner, std::int16_t data, bool reference) {
    auto& world = *context.World;
    auto* me = context.Me;
    auto& frame = *context.Frame;
    const auto stackObject = [&](SimulationError error) {
        auto* found = world.ObjectByStackObject(me, frame.StackObject);
        if (!found) throw Error(error);
        return found;
    };
    constexpr auto noStackObject = SimulationError::ReferenceToTreeParameterWhenNoParameterExists;
    constexpr auto required = SimulationError::NoStackObjectPresentWhenRequired;
    switch (owner) {
        case DataOwner::MyAttribute:
            return Element(me->Attributes, data, reference, SimulationError::AttributeNumberOutOfRange);
        case DataOwner::StackObjectAttribute:
            return Element(stackObject(noStackObject)->Attributes, data, reference,
                           SimulationError::AttributeNumberOutOfRange);
        case DataOwner::My: {
            if (data < 0 || data >= XObject::DataCount) throw Error(SimulationError::DataNumberOutOfRange);
            const auto variable = Variable::Of(me->Data, data, reference);
            if (data == static_cast<std::int16_t>(ObjectData::LockoutCount)) LockoutCountRead(context, me);
            return variable;
        }
        case DataOwner::StackObject: {
            if (data < 0 || data >= XObject::DataCount) throw Error(SimulationError::DataNumberOutOfRange);
            auto* target = stackObject(noStackObject);
            const auto variable = Variable::Of(target->Data, data, reference);
            if (data == static_cast<std::int16_t>(ObjectData::LockoutCount)) LockoutCountRead(context, target);
            return variable;
        }
        case DataOwner::Global: {
            if (data < 0 || data >= SimulationWorld::GlobalCount)
                throw Error(SimulationError::GlobalNumberOutOfRange);
            const bool writable =
                data == static_cast<std::int16_t>(SimulationGlobal::LotTransitInfo) ||
                data == static_cast<std::int16_t>(SimulationGlobal::EnableGrassSimulation) ||
                (world.FanSeasons && data >= FanSeasons::FirstGlobal && data <= FanSeasons::LastTreeWritableGlobal);
            return Variable::Of(world.Globals, data, reference && writable);
        }
        case DataOwner::Literal: return Variable::ReadOnly(data);
        case DataOwner::Temporary:
            return Element(me->Temporaries, data, reference, SimulationError::TemporaryReferenceOutOfRange);
        case DataOwner::Parameter:
            return Element(frame.Parameters, data, reference, SimulationError::StackNumberOutOfRange);
        case DataOwner::StackObjectId:
            if (data != 0) throw Error(SimulationError::ReferenceToStackObjectOutOfRange);
            return Variable::Of(frame.StackObject, reference);
        case DataOwner::TemporaryByTemporary:
            return Element(me->Temporaries, Temporary(me, data), reference,
                           SimulationError::TemporaryReferenceOutOfRange);
        case DataOwner::CheckTreeAdRange: return CheckTreeAd(world, data, 2, reference);
        case DataOwner::StackObjectTemporary:
            return Element(stackObject(noStackObject)->Temporaries, data, reference,
                           SimulationError::TemporaryReferenceOutOfRange);
        case DataOwner::MyMotive:
            if (data < 0 || data > 15) throw Error(SimulationError::MotiveNumberOutOfRange);
            return Variable::OfFloat(Person(me)->Motives, data, reference);
        case DataOwner::StackObjectMotive:
            if (data < 0 || data > 15) throw Error(SimulationError::MotiveNumberOutOfRange);
            return Variable::OfFloat(Person(stackObject(required))->Motives, data, reference);
        case DataOwner::StackObjectSlot: return Slot(stackObject(required), data);
        case DataOwner::StackObjectMotiveByTemporary: {
            const auto motive = Temporary(me, data);
            if (motive < 0 || motive > 15) throw Error(SimulationError::MotiveNumberOutOfRange);
            return Variable::OfFloat(Person(stackObject(required))->Motives, motive, reference);
        }
        case DataOwner::MyPersonData:
            return Element(Person(me)->PersonData, data, reference, SimulationError::PersonDataFieldIsOutOfRange);
        case DataOwner::StackObjectPersonData:
            if (data < 0 || data > 0xff) throw Error(SimulationError::PersonDataFieldIsOutOfRange);
            return Variable::Of(Person(stackObject(required))->PersonData, data, reference);
        case DataOwner::MySlot: return Slot(me, data);
        case DataOwner::StackObjectDefinition:
            if (static_cast<std::uint16_t>(data) >= XObject::DefinitionCount)
                throw Error(SimulationError::IndexIntoObjectDefinitionOutOfRange);
            return Variable::ReadOnly(stackObject(noStackObject)->Definition[static_cast<std::size_t>(data)]);
        case DataOwner::StackObjectAttributeByParameter: {
            if (data < 0 || data >= static_cast<int>(frame.Parameters.size()))
                throw Error(SimulationError::StackNumberOutOfRange);
            const auto attribute = frame.Parameters[static_cast<std::size_t>(data)];
            return Element(stackObject(noStackObject)->Attributes, attribute, reference,
                           SimulationError::AttributeNumberOutOfRange);
        }
        case DataOwner::RoomByTemporary0: return Variable::ReadOnly(Room(world, me->Temporaries[0], data));
        case DataOwner::NeighborInStackObject: {
            const auto neighbor = frame.StackObject;
            std::int16_t value = 0;
            if (data == 0) value = world.NeighborObjectKey(neighbor);
            if (data == 1) value = world.NeighborBelongsToHouse(neighbor);
            if (data == 2) value = world.NeighborWordE8(neighbor);
            if (data == 5) value = world.NeighborFriendCount(neighbor);
            if (data == 6) value = world.NeighborInteractionValue(neighbor);
            if (data == 7) value = world.NeighborInteractionFlag(neighbor, 0);
            if (data == 8) value = world.NeighborInteractionFlag(neighbor, 1);
            if (data == 9) value = world.NeighborInteractionCount(neighbor);
            return Variable::ReadOnly(value);
        }
        case DataOwner::Local:
            return Element(frame.Locals, data, reference, SimulationError::StackNumberOutOfRange);
        case DataOwner::Constant: return Variable::ReadOnly(Constant(world, frame, data));
        case DataOwner::StackObjectDynamicSpriteFlagByTemporary: {
            const auto index = Temporary(me, data);
            return Element(stackObject(noStackObject)->DynamicSpriteFlags, index, reference,
                           SimulationError::InvalidDynamicSpriteIndex);
        }
        case DataOwner::CheckTreeAdPersonalityVariable: return CheckTreeAd(world, data, 0, reference);
        case DataOwner::CheckTreeAdMin: return CheckTreeAd(world, data, 1, reference);
        case DataOwner::MyPersonDataByTemporary: {
            auto* person = Person(me);
            return Element(person->PersonData, Temporary(me, data), reference,
                           SimulationError::PersonDataFieldIsOutOfRange);
        }
        case DataOwner::StackObjectPersonDataByTemporary: {
            auto* person = Person(stackObject(required));
            return Element(person->PersonData, Temporary(me, data), reference,
                           SimulationError::PersonDataFieldIsOutOfRange);
        }
        case DataOwner::NeighborPersonData: {
            const auto neighbor = world.NeighborManagerEntry(frame.StackObject);
            if (!neighbor) {
                throw SimulationException(SimulationError::NeighborNotFound,
                                          "NeighborPersonData data " + std::to_string(data) + ", stack object " +
                                              std::to_string(frame.StackObject) + ", neighbor slots " +
                                              std::to_string(world.NeighborWalkOrder.size()));
            }
            if (data < 0 || data > 0xff) throw Error(SimulationError::PersonDataFieldIsOutOfRange);
            return Variable::ReadOnly(neighbor->PersonData[static_cast<std::size_t>(data)]);
        }
        case DataOwner::JobDataByTemporary0And1: {
            auto& host = world.RequireCareerHost("tree variable JobDataByTemporary0And1 data " + std::to_string(data));
            const auto career = me->Temporaries[0];
            if (!host.CareerExists(career)) throw Error(SimulationError::CareerIdNotFound);
            const std::int16_t level = career == -1 ? std::int16_t{0} : me->Temporaries[1];
            const auto value = host.JobData(career, level, data);
            if (!value) throw Error(SimulationError::JobDataNotFound);
            return Variable::ReadOnly(*value);
        }
        case DataOwner::NeighborhoodData:
            if (data < 1 || data > 15) throw Error(SimulationError::NeighborhoodDataIndexOutOfRange);
            return Variable::ReadOnly(world.NeighborhoodData[static_cast<std::size_t>(data)]);
        case DataOwner::StackObjectFunction:
            return Variable::ReadOnly(SimulationWorld::HasFunction(stackObject(noStackObject), data) ? 1 : 0);
        case DataOwner::MyTypeAttribute:
            return Element(*me->TypeAttributes, data, reference, SimulationError::TypeAttributeNumberOutOfRange);
        case DataOwner::StackObjectTypeAttribute:
            return Element(*stackObject(noStackObject)->TypeAttributes, data, reference,
                           SimulationError::TypeAttributeNumberOutOfRange);
        case DataOwner::NeighborObjectDefinition: {
            const auto neighbor = world.NeighborManagerEntry(frame.StackObject);
            if (!neighbor) {
                throw SimulationException(SimulationError::NeighborNotFound,
                                          "NeighborObjectDefinition data " + std::to_string(data) + ", stack object " +
                                              std::to_string(frame.StackObject) + ", neighbor slots " +
                                              std::to_string(world.NeighborWalkOrder.size()));
            }
            if (static_cast<std::uint16_t>(data) >= XObject::DefinitionCount)
                throw Error(SimulationError::IndexIntoObjectDefinitionOutOfRange);
            return Variable::ReadOnly(neighbor->Definition.at(static_cast<std::size_t>(data)));
        }
        default:
            throw SimulationException(SimulationError::IllegalOwnerFieldInDataReference,
                                      "owner " + std::to_string(static_cast<std::int16_t>(owner)) + ", data " +
                                          std::to_string(data) + ", reference " + (reference ? "True" : "False"));
    }
}

void Variables::LockoutCountRead(const TreeContext& context, XObject* item) {
    auto& world = *context.World;
    const auto managerIndex = item->ClockManagerIndex;
    if (managerIndex <= 0) return;

    const auto waitTicks = world.ClockManager.WaitTicksAt(managerIndex);
    if (waitTicks >= 0) {
        const auto* saved = world.SavedExecutionStacks.Find(item->Id);
        const TreeStack* stack = saved ? saved->get() : item == context.Me ? context.Stack : nullptr;
        auto* frame = stack ? stack->PrimitiveFrame() : nullptr;
        if (frame && frame->Tree && frame->Instruction >= 0 &&
            frame->Instruction < static_cast<int>(frame->Tree->Instructions().size()) &&
            frame->Tree->Instructions()[static_cast<std::size_t>(frame->Instruction)].Opcode == 0 &&
            !frame->Parameters.empty())
            frame->Parameters[0] = waitTicks;
    }
    const char* debugged = std::getenv("SIMS_DBG_LOCKOUT");
    if (debugged && debugged == std::to_string(item->Id))
        std::cerr << "LOCKOUT read obj=" << item->Id << " wait=" << waitTicks << " by " << context.Me->Id << " tree "
                  << context.Frame->TreeId << '.' << context.Frame->Instruction << '\n';
    world.ClockManager.SetWaitTicksAt(managerIndex, -2);
}

Variable Variables::CheckTreeAd(SimulationWorld& world, std::int16_t data, int field, bool reference) {
    if (data < 0 || data >= static_cast<int>(world.CheckTreeAds->size() / 3))
        throw Error(SimulationError::MotiveNumberOutOfRange);
    return Variable::Of(*world.CheckTreeAds, data * 3 + field, reference);
}

std::int16_t Variables::Room(SimulationWorld& world, std::int16_t room, std::int16_t field) {
    if (field < 0 || field > 3) throw Error(SimulationError::BadRoomValueRequested);
    if (room == OutsideRoom) return field == 1 ? 1 : 0;
    const auto level = static_cast<std::int16_t>(((room & 0x7c00) >> 10) + 1);
    if (world.RoomManagerRecordsLoaded) {
        if (!world.HasRoomRecord(room)) throw Error(SimulationError::BadRoomIdSpecified);
        if (field == 1) return world.RoomIsOutside(room) ? 1 : 0;
        if (field == 2) return level;
    }
    if (world.Host) {
        if (const auto value = world.Host->Room(room, field)) return *value;
    }
    if (!world.HasRoomRecord(room)) throw Error(SimulationError::BadRoomIdSpecified);
    switch (field) {
        case 0: {
            const auto* entry = world.PersonRoomMotiveEntries.Find(static_cast<std::uint16_t>(room));
            return static_cast<std::int16_t>(
                entry ? static_cast<int>(SimulationWorld::DisplayedRoomLight(*entry)) : 0);
        }
        case 1: return world.RoomIsOutside(room) ? 1 : 0;
        case 2: return level;
        case 3: return static_cast<std::int16_t>(world.RoomArea(room));
        default: return 0;
    }
}

std::optional<ConstantReference> Variables::DecodeConstant(std::int16_t data) {
    std::uint16_t base = 0;
    switch ((data >> 13) & 7) {
        case 0: base = 0x1000; break;
        case 1: base = 0x2000; break;
        case 2: base = 0x100; break;
        default: return std::nullopt;
    }
    return ConstantReference{static_cast<std::uint16_t>(base + ((data >> 7) & 0x3f)), data & 0x7f};
}

std::int16_t Variables::Constant(SimulationWorld& world, StackFrame& frame, std::int16_t data) {
    const auto decoded = DecodeConstant(data);
    if (!decoded) throw Error(SimulationError::InvalidConstant);
    auto values = frame.Table ? frame.Table->Constants(decoded->Bcon, true) : nullptr;
    if (!values && world.Host) values = world.Host->Constants(frame, decoded->Bcon);
    if (!values || decoded->Index >= static_cast<int>(values->size())) throw Error(SimulationError::InvalidConstant);
    return (*values)[static_cast<std::size_t>(decoded->Index)];
}

}  // namespace SimsEngine::Simulation
