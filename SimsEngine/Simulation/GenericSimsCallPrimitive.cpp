#include "SimsEngine/Simulation/GenericSimsCallPrimitive.hpp"

#include <algorithm>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Formats/ObjectDefinition.hpp"
#include "SimsEngine/Simulation/FindLocationParams.hpp"
#include "SimsEngine/Simulation/IFamilyBudget.hpp"
#include "SimsEngine/Simulation/INeighborhoodFamilies.hpp"
#include "SimsEngine/Simulation/InteractionBehaviorScope.hpp"
#include "SimsEngine/Simulation/InteractionScopeTable.hpp"
#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"
#include "SimsEngine/Simulation/WardrobeSuitService.hpp"

namespace SimsEngine::Simulation {

const std::vector<std::uint32_t> GenericSimsCallPrimitive::CaseAddresses = {
    0x44f81a, 0x44f844, 0x44fb91, 0x44fb81, 0x44fc1d, 0x44fd26, 0x44fc93, InvalidCallAddress,
    0x44f81e, 0x44f821, 0x44fd69, 0x44fd7a, 0x44fd8b, 0x44fe16, 0x44fe62, 0x44fe7c,
    0x44fee8, 0x4506a0, 0x45073b, 0x4507c7, 0x4508bd, 0x4509ca, InvalidCallAddress, 0x450b6b,
    0x44ffae, 0x450c42, 0x450772, 0x450c85, 0x450ce2, 0x4501fd, 0x450568, 0x450432,
    0x450d32, 0x450fca, 0x451054, 0x451182, 0x4510e8, 0x4511e2, 0x451244, 0x45133f,
    0x45133f, 0x44f830, 0x4513e0, 0x451443,
};

PrimitiveResult GenericSimsCallPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    XObject* me = context.Me;
    const auto call = static_cast<std::int16_t>(operand[0] | operand[1] << 8);
    const std::uint32_t address =
        call >= 0 && call <= LastCall ? CaseAddresses[static_cast<std::size_t>(call)] : InvalidCallAddress;
    if (address == InvalidCallAddress) throw SimulationException(SimulationError::InvalidGlobalSimCall);
    switch (call) {
        case 0x00: return ExecuteCallInitialization(context, 0);
        case 0x01: return ExecuteCallOne(context, me);
        case 0x08: return ExecuteCallInitialization(context, 1);
        case 0x09: return ExecuteCallInitialization(context, 2);
        case 0x26: return ExecuteCallTwentySix(context, me);
        case 0x27: return ExecuteCallTwentySevenOrTwentyEight(context, me, GenericSimsCallRequestKind::First);
        case 0x28: return ExecuteCallTwentySevenOrTwentyEight(context, me, GenericSimsCallRequestKind::Second);
        case 0x02: {
            XObject* slot = me->ObjectTableEntry(context.Frame->StackObject);
            if (slot == nullptr)
                throw SimulationException(SimulationError::ReferenceToTreeParameterWhenNoParameterExists);
            auto* placed = dynamic_cast<XPerson*>(me);
            if (placed == nullptr) throw SimulationException(SimulationError::ObjectReferredToMustBeAPerson);
            if (placed->GenericSimsCall02GateWordA84() != 0) placed->SetCurrentActionSecondaryReference(slot);
            return PrimitiveResult::True;
        }
        case 0x0c: {
            XObject* item = me->ObjectTableEntry(context.Frame->StackObject);
            if (item == nullptr)
                throw SimulationException(SimulationError::ReferenceToTreeParameterWhenNoParameterExists);
            auto x = static_cast<std::int8_t>(item->Position.X >> 4);
            auto y = static_cast<std::int8_t>(item->Position.Y >> 4);
            const int parameter = context.World->LotTransformParameter;
            if (parameter != 0 && !LotGeometry::TryTransformTile(x, y, parameter, x, y)) {
                if (ISimulationHost* tileHost = context.World->Host) {
                    const int index = ((parameter * 0x40 - 0x40 + x) * 0x40 + y) * 2;
                    x = tileHost->TileTransformByte(index);
                    y = tileHost->TileTransformByte(index + 1);
                } else {
                    const int norm = parameter & 3;
                    const std::int8_t oldX = x;
                    const std::int8_t oldY = y;
                    if (norm == 1) {
                        x = static_cast<std::int8_t>(63 - oldY);
                        y = oldX;
                    } else if (norm == 2) {
                        x = static_cast<std::int8_t>(63 - oldX);
                        y = static_cast<std::int8_t>(63 - oldY);
                    } else if (norm == 3) {
                        x = oldY;
                        y = static_cast<std::int8_t>(63 - oldX);
                    }
                }
            }
            me->Temporaries.at(0) = static_cast<std::int16_t>(-(x + y));
            return PrimitiveResult::True;
        }
        case 0x0d: {
            XObject* subject = me->ObjectTableEntry(context.Frame->StackObject);
            if (subject == nullptr)
                throw SimulationException(SimulationError::ReferenceToTreeParameterWhenNoParameterExists);
            context.World->NotifyPersonObjectReferenceRecipients(subject);
            return PrimitiveResult::True;
        }
        case 0x04:
            return ExecuteAddToFamily(context, context.World->NeighborhoodFamilies != nullptr
                                                   ? context.World->NeighborhoodFamilies->ActiveFamilyNumber()
                                                   : static_cast<std::int16_t>(0));
        case 0x05: {
            int amount = 0;
            XObject* item = context.World->FindInteractionObjectByTableWord(me->Temporaries.at(0));
            if (item != nullptr) {
                amount = context.World->GenericSimsCall05Amount(item);
            } else if (!context.World->TryGetGenericSimsCall05FamilyAmount(me->Temporaries.at(0), amount)) {
                return PrimitiveResult::False;
            }
            context.World->RequireFamilyBudget().AlterFamilyBudget(2, -amount);
            return PrimitiveResult::True;
        }
        case 0x21: return ExecuteAddToFamily(context, me->Temporaries.at(0));
        case 0x22: return ExecuteCallTwentyTwo(context, me);
        case 0x24: return ExecuteCallTwentyFour(context, me);
        case 0x15: return ExecuteCallFifteen(context, me);
        case 0x13: return ExecuteCallThirteenOrFourteen(context, me, 1);
        case 0x14: return ExecuteCallThirteenOrFourteen(context, me, 3);
        case 0x11: return ExecuteCallEleven(context, me);
        case 0x10: return ExecuteCallTen(context, me);
        case 0x1b: {
            std::optional<std::vector<int>> occupied;
            if (context.World->OccupiedVacationHousesProvider)
                occupied = context.World->OccupiedVacationHousesProvider();
            int available = 9;
            for (int fieldValue = 40; fieldValue <= 48; fieldValue++) {
                bool matched = false;
                for (const XObject* item : context.World->InteractionLookupOrder) {
                    if (item->GenericSimsCall1BRawWord13C != fieldValue) continue;
                    matched = true;
                    break;
                }
                if (!matched && occupied) {
                    for (const int value : *occupied) {
                        if (value != fieldValue) continue;
                        matched = true;
                        break;
                    }
                }
                if (matched) available--;
            }
            me->Temporaries.at(0) = static_cast<std::int16_t>(available);
            return PrimitiveResult::True;
        }
        case 0x20: return ExecuteCallTwenty(context);
        case 0x06: return ExecuteCallSix(context);
        case 0x03: {
            GenericSimsCall03ManagerState& state = context.World->GenericSimsCall03State;
            ISimulationHost* host = context.World->Host;
            if (state.PrimaryHandle != 0) {
                if (host != nullptr)
                    host->ReleaseGenericSimsCall03PrimaryHandle(state.PrimaryHandle);
                else if (context.World->ReleaseGenericSimsCall03PrimaryHandle)
                    context.World->ReleaseGenericSimsCall03PrimaryHandle(state.PrimaryHandle);
                else
                    context.World->DismissVisibleDialogRecords();
                if (host != nullptr || !context.World->HasVisibleDialog()) {
                    state.PrimaryHandle = 0;
                    if (state.LinkedGlobalWord60) state.LinkedGlobalWord60 = 0;
                }
            }
            if (state.SecondaryHandle != 0) {
                if (host != nullptr)
                    host->ReleaseGenericSimsCall03SecondaryHandle(state.SecondaryHandle);
                else if (context.World->ReleaseGenericSimsCall03SecondaryHandle)
                    context.World->ReleaseGenericSimsCall03SecondaryHandle(state.SecondaryHandle);
                state.SecondaryHandle = 0;
            }
            return PrimitiveResult::True;
        }
        case 0x17: return ExecuteCallSeventeen(context, me);
        case 0x18:
            return ExecuteCallActionGroups(context, me, dynamic_cast<XPerson*>(me),
                                           InteractionBehaviorScope::ActionArrayCount);
        case 0x1d: {
            XPerson* resolved = ResolveActionGroupPerson(context, me);
            return ExecuteCallActionGroups(context, me, resolved, InteractionBehaviorScope::ActionArrayCount - 1);
        }
        case 0x1e: {
            XPerson* resolved = ResolveActionGroupPerson(context, me);
            return ExecuteCallActionGroupLookup(context, me, resolved, false);
        }
        case 0x1f: {
            XPerson* resolved = ResolveActionGroupPerson(context, me);
            return ExecuteCallActionGroupLookup(context, me, resolved, true);
        }
        case 0x23: {
            if (me->Definition.at(static_cast<std::size_t>(Formats::ObjdField::Type)) != XPerson::PersonType)
                throw SimulationException(SimulationError::ObjectReferredToMustBeAPerson);
            auto* self = dynamic_cast<XPerson*>(me);
            XObject* slotBase = context.World->GenericSimsCall23PersonSlotBase;
            if (self != nullptr && slotBase != nullptr) slotBase->StoredPersonPointer10C = self;
            return PrimitiveResult::True;
        }
        case 0x25: {
            XObject* entry = me->ObjectTableEntry(context.Frame->StackObject);
            if (dynamic_cast<XPerson*>(entry) == nullptr)
                throw SimulationException(SimulationError::ObjectReferredToMustBeAPerson);
            return PrimitiveResult::True;
        }
        case 0x12: {
            const int slot = context.World->ActivePersonIndex(0);
            if (slot != -1)
                me->Temporaries.at(0) =
                    context.World->ActivePersonRecordId(slot).value_or(static_cast<std::int16_t>(-1));
            return PrimitiveResult::True;
        }
        case 0x1a: {
            const int slot = context.World->ActivePersonIndex(0);
            if (slot == -1) return PrimitiveResult::True;
            const std::optional<std::int16_t> stored = context.World->StoredSlotPersonId;
            if (!stored) {
                me->Temporaries.at(0) =
                    context.World->ActivePersonRecordId(slot).value_or(static_cast<std::int16_t>(-1));
                me->Temporaries.at(1) = 0;
            } else {
                me->Temporaries.at(0) = *stored;
                me->Temporaries.at(1) = 1;
            }
            return PrimitiveResult::True;
        }
        case 0x0a:
            context.World->MaintainLotList(me);
            return PrimitiveResult::True;
        case 0x0b:
            context.World->RemoveFromLotList(me);
            return PrimitiveResult::True;
        case 0x0e:
            me->SetObjectTableEffectWord(31, me->Temporaries.at(0));
            (*context.World)[SimulationGlobal::HouseRadioStation] = me->Temporaries.at(0);
            return PrimitiveResult::True;
        case 0x0f: {
            auto* footprintOwner = dynamic_cast<XPerson*>(me);
            if (footprintOwner == nullptr)
                throw SimulationException(SimulationError::ObjectReferredToMustBeAPerson);
            (*footprintOwner)[PersonData::RouteFootprintMask] = me->Temporaries.at(0);
            (*footprintOwner)[PersonData::FootprintExtension] = 0;
            if (me->Temporaries.at(0) == 0) footprintOwner->RefreshFootprintBounds();
            return PrimitiveResult::True;
        }
        case 0x19: {
            auto* calledPerson = dynamic_cast<XPerson*>(me);
            if (calledPerson == nullptr) throw SimulationException(SimulationError::ObjectReferredToMustBeAPerson);
            context.World->SavePersonRecord(calledPerson);
            return PrimitiveResult::True;
        }
        case 0x1c: {
            const std::int16_t value = me->Temporaries.at(0);
            if (value >= 0x5a && value <= 0x5c) {
                me->Temporaries.at(0) = 0;
            } else if (value >= 0x5d && value <= 0x62) {
                me->Temporaries.at(0) = 1;
            } else {
                const int stateClass = context.World->StateClass(value);
                me->Temporaries.at(0) = static_cast<std::int16_t>(stateClass == 1 ? 0 : stateClass == 2 ? 1 : -1);
            }
            return PrimitiveResult::True;
        }
        case 0x29: return PrimitiveResult::True;
        case 0x2b: {
            context.World->RunLotUpkeep(me);
            return PrimitiveResult::True;
        }
        case 0x2a: {
            if (me->Temporaries.at(0) == 0) return PrimitiveResult::True;
            XObject* entry = me->ObjectTableEntry(me->Temporaries.at(0));
            if (auto* resolved = dynamic_cast<XPerson*>(entry)) {
                const auto selection =
                    context.World->EvaluatePersonRecordSelection(context.World->PersonRecordIndex(resolved));
                if (selection) context.World->ApplyPersonRecordSelection(selection->Person, context.World->Host);
            }
            return PrimitiveResult::True;
        }
        default: break;
    }
    throw SimulationException(SimulationError::InvalidGlobalSimCall);
}

PrimitiveResult GenericSimsCallPrimitive::ExecuteCallFifteen(const TreeContext& context, XObject* me) {
    XObject* entry = me->ObjectTableEntry(me->Temporaries.at(0));
    auto* item = dynamic_cast<XPerson*>(entry);
    if (item == nullptr) throw SimulationException(SimulationError::ObjectReferredToMustBeAPerson);
    const std::shared_ptr<InteractionScopeTable> scope = context.World->InteractionExecutorScope(item);
    int remaining = scope->CountValue(2);
    if (remaining <= 0) return PrimitiveResult::True;

    std::int16_t cursor = -1;
    std::uint16_t found = 0;
    InteractionScopeEntry current;
    while (remaining-- > 0 && scope->TryFindNext(2, cursor, 0, found) && scope->TryGet(cursor, current)) {
        const int kind = current.Mode;
        bool removeEntry = false;
        if (static_cast<std::uint32_t>(kind) <= 6) {
            int selector = 14;
            switch (kind) {
                case 0: selector = 9; break;
                case 1: selector = 6; break;
                case 2: selector = 5; break;
                case 3: selector = 15; break;
                case 4: selector = 7; break;
                case 5: selector = 8; break;
                default: break;
            }
            item->SetInteractionExecutorFloat(selector, static_cast<std::int16_t>(current.Result));
            removeEntry = true;
        } else if (kind >= 9 && kind <= 12) {
            const int offset = kind == 9 ? 0x59c : kind == 10 ? 0x62c : kind == 11 ? 0x630 : 0x62e;
            item->SetInteractionExecutorWord(offset, static_cast<std::int16_t>(current.Result));
            removeEntry = true;
        }

        if (removeEntry) {
            const int before = scope->CountValue(2);
            scope->TryAdvance(cursor, -1);
            if (scope->CountValue(2) < before) cursor--;
        }
    }

    return PrimitiveResult::True;
}

PrimitiveResult GenericSimsCallPrimitive::ExecuteCallSeventeen(const TreeContext& context, XObject* me) {
    auto* item = dynamic_cast<XPerson*>(me);
    if (item == nullptr) throw SimulationException(SimulationError::ObjectReferredToMustBeAPerson);
    const std::shared_ptr<InteractionScopeTable> scope = context.World->InteractionExecutorScope(item);

    std::int16_t cursor = -1;
    std::uint16_t found = 0;
    InteractionScopeEntry first;
    if (!scope->TryFindNext(2, cursor, 7, found) || !scope->TryGet(cursor, first)) return PrimitiveResult::True;

    me->Temporaries.at(0) = static_cast<std::int16_t>(first.Result);
    scope->TryAdvance(cursor, -1);

    cursor = -1;
    InteractionScopeEntry second;
    if (scope->TryFindNext(2, cursor, 8, found) && scope->TryGet(cursor, second)) {
        me->Temporaries.at(1) = static_cast<std::int16_t>(second.Result);
        scope->TryAdvance(cursor, -1);
    }

    return PrimitiveResult::True;
}

XPerson* GenericSimsCallPrimitive::ResolveActionGroupPerson(const TreeContext& context, XObject* me) {
    if (context.Frame->StackObject != 0) {
        XObject* entry = me->ObjectTableEntry(context.Frame->StackObject);
        if (entry == nullptr) entry = context.StackObject();
        return dynamic_cast<XPerson*>(entry);
    }
    return dynamic_cast<XPerson*>(me);
}

PrimitiveResult GenericSimsCallPrimitive::ExecuteCallActionGroups(const TreeContext& context, XObject* me,
                                                                  XPerson* resolvedPerson, int groupCount) {
    XPerson* resolved = resolvedPerson;
    if (resolved == nullptr) throw SimulationException(SimulationError::ObjectReferredToMustBeAPerson);
    ISimulationHost* host = context.World->Host;
    const std::shared_ptr<InteractionBehaviorScope> scope = InteractionBehaviorScope::Initialize();
    const std::int16_t savedWord = resolved->InteractionBehaviorSavedWord;
    scope->TypeRecord = resolved->TypeRecord;
    scope->Mode = 0;
    scope->QueryContext = host != nullptr
                              ? host->BeginInteractionBehaviorScope(*scope)
                              : WardrobeSuitService::BeginPersonScope(*context.World, resolved, *scope);

    std::int16_t selectedIndex = me->Temporaries.at(1);
    const std::int16_t inputIndex = me->Temporaries.at(1);
    const std::int16_t mode = me->Temporaries.at(0);
    InteractionBehaviorActionGroup group;
    if (inputIndex >= 0 && mode >= 0 && mode < groupCount && InteractionBehaviorActionGroup::TryGet(mode, group)) {
        const std::shared_ptr<const InteractionBehaviorActionList> list =
            host != nullptr ? host->InteractionBehaviorActions(*scope, group.ListIndex)
                            : WardrobeSuitService::GetActionList(*context.World, resolved, scope->QueryContext,
                                                                 group.ListIndex);
        scope->SetActionList(group.ListIndex, list);
        if (inputIndex < (list != nullptr ? static_cast<int>(list->Entries.size()) : 0)) {
            std::optional<std::string> text;
            if (scope->QueryContext != nullptr) text = scope->QueryContext->StringAt(group.QueryId);
            selectedIndex =
                static_cast<std::int16_t>(InteractionBehaviorActionQueryBuilder::FindMatchingIndex(*list, text));
            if (scope->QueryContext != nullptr)
                scope->QueryContext->SetString(group.QueryId,
                                               InteractionBehaviorActionQueryBuilder::BuildSelectedActionUpdate(
                                                   *list->Entries.at(static_cast<std::size_t>(inputIndex))));
        }
    }

    if (host != nullptr) {
        host->EndInteractionBehaviorScope(*scope, true);
        host->FinalizeInteractionBehaviorTypeRecord(resolved->TypeRecord);
        host->NotifyInteractionBehaviorGlobal(0x20000000);
    } else {
        WardrobeSuitService::EndPersonScope(*context.World, resolved, *scope, true);
        context.World->DispatchNotice(0x20000000, 0);
    }
    scope->Close();
    resolved->InteractionBehaviorSavedWord = savedWord;
    me->Temporaries.at(1) = selectedIndex;
    return PrimitiveResult::True;
}

PrimitiveResult GenericSimsCallPrimitive::ExecuteCallActionGroupLookup(const TreeContext& context, XObject* me,
                                                                       XPerson* resolvedPerson, bool returnCount) {
    XPerson* resolved = resolvedPerson;
    if (resolved == nullptr) throw SimulationException(SimulationError::ObjectReferredToMustBeAPerson);
    ISimulationHost* host = context.World->Host;
    const std::shared_ptr<InteractionBehaviorScope> scope = InteractionBehaviorScope::Initialize();
    const std::int16_t savedWord = resolved->InteractionBehaviorSavedWord;
    scope->TypeRecord = resolved->TypeRecord;
    scope->Mode = 0;
    scope->QueryContext = host != nullptr
                              ? host->BeginInteractionBehaviorScope(*scope)
                              : WardrobeSuitService::BeginPersonScope(*context.World, resolved, *scope);

    const std::int16_t mode = me->Temporaries.at(0);
    std::int16_t result = -1;
    InteractionBehaviorActionGroup group;
    if (mode >= 0 && mode < InteractionBehaviorScope::ActionArrayCount - 1 &&
        InteractionBehaviorActionGroup::TryGet(mode, group)) {
        const std::shared_ptr<const InteractionBehaviorActionList> list =
            host != nullptr ? host->InteractionBehaviorActions(*scope, group.ListIndex)
                            : WardrobeSuitService::GetActionList(*context.World, resolved, scope->QueryContext,
                                                                 group.ListIndex);
        scope->SetActionList(group.ListIndex, list);
        if (returnCount) {
            result = static_cast<std::int16_t>(list != nullptr ? static_cast<int>(list->Entries.size()) : 0);
        } else if (list != nullptr) {
            std::optional<std::string> text;
            if (scope->QueryContext != nullptr) text = scope->QueryContext->StringAt(group.QueryId);
            result = static_cast<std::int16_t>(InteractionBehaviorActionQueryBuilder::FindMatchingIndex(*list, text));
        }
    }

    if (host != nullptr) {
        host->EndInteractionBehaviorScope(*scope, !returnCount);
        host->RefreshInteractionBehaviorTypeRecord(resolved->TypeRecord);
        host->NotifyInteractionBehaviorGlobal(0x20000000);
    } else {
        WardrobeSuitService::EndPersonScope(*context.World, resolved, *scope, !returnCount);
        context.World->DispatchNotice(0x20000000, 0);
    }
    scope->Close();
    resolved->InteractionBehaviorSavedWord = savedWord;
    me->Temporaries.at(1) = result;
    return PrimitiveResult::True;
}

PrimitiveResult GenericSimsCallPrimitive::ExecuteCallTen(const TreeContext& context, XObject* me) {
    auto* resolved = dynamic_cast<XPerson*>(me);
    if (resolved == nullptr) throw SimulationException(SimulationError::ObjectReferredToMustBeAPerson);
    ISimulationHost* host = context.World->Host;
    const std::shared_ptr<InteractionBehaviorScope> scope = InteractionBehaviorScope::Initialize();
    const std::int16_t savedWord = resolved->InteractionBehaviorSavedWord;
    scope->TypeRecord = resolved->TypeRecord;
    scope->Mode = 0;
    scope->QueryContext = host != nullptr
                              ? host->BeginInteractionBehaviorScope(*scope)
                              : WardrobeSuitService::BeginPersonScope(*context.World, resolved, *scope);

    const std::shared_ptr<const InteractionBehaviorActionList> actions =
        host != nullptr
            ? host->InteractionBehaviorActions(*scope, 0)
            : WardrobeSuitService::GetActionList(*context.World, resolved, scope->QueryContext, 0);
    scope->SetActionList(0, actions);
    const int count = actions != nullptr ? static_cast<int>(actions->Entries.size()) : 0;
    if (count != 0) {
        std::optional<std::string> text;
        if (scope->QueryContext != nullptr) text = scope->QueryContext->StringAt(0x02);
        const int matchIndex = InteractionBehaviorActionQueryBuilder::FindMatchingIndex(*actions, text);
        const int updateIndex = (matchIndex + 1) % count;
        if (scope->QueryContext != nullptr)
            scope->QueryContext->SetString(0x02, InteractionBehaviorActionQueryBuilder::BuildSelectedActionUpdate(
                                                     *actions->Entries.at(static_cast<std::size_t>(updateIndex))));
    }

    if (host != nullptr) {
        host->EndInteractionBehaviorScope(*scope, count != 0);
        host->RefreshInteractionBehaviorTypeRecord(resolved->TypeRecord);
        host->NotifyInteractionBehaviorGlobal(0x20000000);
    } else {
        WardrobeSuitService::EndPersonScope(*context.World, resolved, *scope, count != 0);
        context.World->DispatchNotice(0x20000000, 0);
    }
    scope->Close();
    resolved->InteractionBehaviorSavedWord = savedWord;
    return PrimitiveResult::True;
}

PrimitiveResult GenericSimsCallPrimitive::ExecuteCallTwenty(const TreeContext& context) {
    const int personCount = context.World->ActivePersonCount();
    for (int position = 0; position < personCount; position++) {
        XPerson* person = context.World->ActivePersonAt(position);
        if (person != nullptr) continue;

        ISimulationHost* host = context.World->Host;
        person = host == nullptr ? context.World->ResolveOrCreateActivePerson(position)
                                 : host->GenericSimsCall20FallbackPerson(position);
        if (person == nullptr)
            throw Base::InvalidOperationException("GenericSimsCall 0x20 could not resolve person at position " +
                                                  std::to_string(position) + ".");
        const std::shared_ptr<InteractionScopeTable> scope = context.World->InteractionExecutorScope(person);
        const int remaining = scope->CountValue(2);
        std::int16_t cursor = -1;
        for (int iteration = 0; iteration < remaining; iteration++) {
            std::uint16_t found = 0;
            InteractionScopeEntry entry;
            if (!scope->TryFindNext(2, cursor, 0, found) || !scope->TryGet(cursor, entry)) break;

            const auto payload = static_cast<std::int16_t>(entry.Result);
            bool removeEntry = true;
            switch (entry.Mode) {
                case 0: person->SetInteractionExecutorFloat(9, payload); break;
                case 1: person->SetInteractionExecutorFloat(6, payload); break;
                case 2: person->SetInteractionExecutorFloat(5, payload); break;
                case 3: person->SetInteractionExecutorFloat(15, payload); break;
                case 4: person->SetInteractionExecutorFloat(7, payload); break;
                case 5: person->SetInteractionExecutorFloat(8, payload); break;
                case 6: person->SetInteractionExecutorFloat(14, payload); break;
                case 9: person->InteractionBehaviorSavedWord = payload; break;
                case 10: person->SetInteractionExecutorWord(0x62c, payload); break;
                case 11: person->SetInteractionExecutorWord(0x630, payload); break;
                case 12: person->SetInteractionExecutorWord(0x62e, payload); break;
                case 7:
                case 8:
                default: removeEntry = false; break;
            }
            if (removeEntry) {
                const int before = scope->CountValue(2);
                scope->TryAdvance(cursor, -1);
                if (scope->CountValue(2) < before) cursor--;
            }
        }

        if (host == nullptr)
            PlaceCallTwentyFallbackPerson(context, person);
        else
            host->GenericSimsCall20FinalizePerson(person);
    }
    return PrimitiveResult::True;
}

void GenericSimsCallPrimitive::PlaceCallTwentyFallbackPerson(const TreeContext& context, XPerson* person) {
    const ObjectPosition center = context.Me->Position;
    FindLocationParams parameters;
    parameters.UseCenter = true;
    parameters.CenterX = center.X;
    parameters.CenterY = center.Y;
    parameters.Height = center.Height;
    parameters.Direction = -1;
    parameters.ContinueFlag = 1;
    parameters.FlagB = 1;
    parameters.FlagC = 1;

    for (int attempt = 0; attempt < 2; attempt++) {
        ObjectPosition found{};
        if (context.World->FindLocation(person, parameters, found, context.Stack)) {
            const ObjectPosition destination{found.X, found.Y, center.Height};
            if (context.World->CanPlaceObject(person, destination, context.Stack)) {
                context.World->PlaceObject(person, destination, context.Stack);
                context.World->RefreshPersonPlacementCallbacksAfterMovement(person);
            }
            return;
        }
        parameters.ContinueFlag = 0;
    }
}

PrimitiveResult GenericSimsCallPrimitive::ExecuteCallThirteenOrFourteen(const TreeContext& context, XObject* me,
                                                                        int value) {
    SimulationWorld& world = *context.World;
    ISimulationHost* host = world.Host;
    XObject* entry = me->ObjectTableEntry(me->Temporaries.at(0));
    auto* item = dynamic_cast<XPerson*>(entry);
    if (item == nullptr) throw SimulationException(SimulationError::ObjectReferredToMustBeAPerson);
    const std::shared_ptr<InteractionScopeTable> scope = context.World->InteractionExecutorScope(item);

    std::int16_t cursor = -1;
    std::uint16_t found = 0;
    InteractionScopeEntry fetched;
    if (!scope->TryFindNext(value, cursor, 0, found) || !scope->TryGet(cursor, fetched)) {
        me->Temporaries.at(0) = -1;
        return PrimitiveResult::True;
    }

    const int personRecordKey = fetched.Mode;
    const std::optional<std::int16_t> recordId = host == nullptr
                                                     ? world.ScopedNeighborPersonRecordId(personRecordKey)
                                                     : host->ScopedNeighborPersonRecordId(personRecordKey);
    me->Temporaries.at(0) = recordId.value_or(static_cast<std::int16_t>(-1));
    scope->TryAdvance(cursor, 1);
    world.PersistNeighborhoodState();
    return PrimitiveResult::True;
}

PrimitiveResult GenericSimsCallPrimitive::ExecuteCallTwentyTwo(const TreeContext& context, XObject* me) {
    XObject* entry = me->ObjectTableEntry(context.Frame->StackObject);
    auto* resolved = dynamic_cast<XPerson*>(entry);
    if (resolved == nullptr) throw SimulationException(SimulationError::ObjectReferredToMustBeAPerson);
    if (!context.World->GenericSimsCallRecordCallbackTarget) return PrimitiveResult::False;
    const GenericSimsCallRecordTarget& target = *context.World->GenericSimsCallRecordCallbackTarget;

    ISimulationHost* host = context.World->Host;
    if (resolved->TypeRecord == nullptr) {
        if (host != nullptr) host->GenericSimsCall22Finalize(resolved);
        return PrimitiveResult::False;
    }

    const int personRecordIndex = context.World->PersonRecordIndex(resolved);
    if (personRecordIndex < 0) {
        if (host != nullptr) host->GenericSimsCall22Finalize(resolved);
        return PrimitiveResult::False;
    }
    const std::optional<FamePromotionCandidate> candidate =
        context.World->EvaluateFamePromotion(personRecordIndex, target);
    const bool result =
        candidate && context.World->MeetsFameFriendPowerGate(personRecordIndex, candidate->FriendPowerThreshold);
    if (result) {
        const std::int16_t oldStars = candidate->CurrentStarPower;
        SimulationWorld::ApplyFamePromotion(*candidate);
        const std::int16_t newStars =
            candidate->PersonData->at(static_cast<std::size_t>(PersonData::FameStarPower09));
        context.World->OnStarPowerChange(resolved->Id, oldStars, newStars);
    }
    if (host != nullptr)
        host->GenericSimsCall22Finalize(resolved);
    else
        context.World->DispatchNotice(0x110, resolved->Id);
    return result ? PrimitiveResult::True : PrimitiveResult::False;
}

PrimitiveResult GenericSimsCallPrimitive::ExecuteCallOne(const TreeContext& context, XObject* me) {
    ISimulationHost* host = context.World->Host;
    auto* runner = dynamic_cast<XPerson*>(me);
    if (runner == nullptr) throw SimulationException(SimulationError::ObjectReferredToMustBeAPerson);
    XObject* stackEntry = me->ObjectTableEntry(context.Frame->StackObject);
    if (stackEntry == nullptr) throw SimulationException(SimulationError::ReferenceToStackObjectOutOfRange);
    auto* stackObject = dynamic_cast<XPerson*>(stackEntry);
    if (stackObject == nullptr) throw SimulationException(SimulationError::ObjectReferredToMustBeAPerson);

    XObject* runnerContainer = me->ObjectTableEntry((*me)[ObjectData::ContainerId]);
    if (runnerContainer == nullptr) throw SimulationException(SimulationError::ReferenceToStackObjectOutOfRange);
    XObject* stackContainer = me->ObjectTableEntry((*stackObject)[ObjectData::ContainerId]);

    const std::int16_t runnerWord4C = runner->Data.at(1);
    const std::int16_t stackWord4C = stackObject->Data.at(1);
    if (host != nullptr) {
        host->RunGenericSimsCall01InteractionPhase(runner, stackObject, runnerContainer, stackContainer);
    } else {
        if (stackContainer != nullptr &&
            context.World->CanPlaceRelativeObject(runner, runner->Position, stackContainer, 0)) {
            context.World->PlaceObject(runner, runner->Position, context.Stack, stackContainer, 0);
        }
        if (runnerContainer != nullptr &&
            context.World->CanPlaceRelativeObject(stackObject, stackObject->Position, runnerContainer, 0)) {
            context.World->PlaceObject(stackObject, stackObject->Position, context.Stack, runnerContainer, 0);
        }
    }

    runner->Data.at(1) = stackWord4C;
    stackObject->Data.at(1) = runnerWord4C;
    (*runner)[ObjectData::Direction] = stackWord4C;
    (*stackObject)[ObjectData::Direction] = runnerWord4C;

    if (host != nullptr) {
        host->RunGenericSimsCall01RoutePhase(runner, stackObject, runnerContainer, stackContainer);
    } else {
        if (stackContainer != nullptr && !stackContainer->RoutingSlots.empty()) {
            const auto slot = stackContainer->RoutingSlots[0];
            runner->Position = LotGeometry::SlotPosition(stackContainer->Position, stackContainer->Data.at(1), slot->X,
                                                         slot->Y);
        }
        if (runnerContainer != nullptr && !runnerContainer->RoutingSlots.empty()) {
            const auto slot = runnerContainer->RoutingSlots[0];
            stackObject->Position = LotGeometry::SlotPosition(runnerContainer->Position,
                                                              runnerContainer->Data.at(1), slot->X, slot->Y);
        }
    }
    return PrimitiveResult::True;
}

PrimitiveResult GenericSimsCallPrimitive::ExecuteCallInitialization(const TreeContext& context, int mode) {
    if (ISimulationHost* host = context.World->Host)
        host->RunGenericSimsCallInitialization(mode);
    else
        context.World->RunGenericSimsCallInitialization(mode);
    return PrimitiveResult::True;
}

PrimitiveResult GenericSimsCallPrimitive::ExecuteCallTwentySix(const TreeContext& context, XObject* me) {
    const std::int16_t selector = me->Temporaries.at(0);
    const auto index = static_cast<std::int16_t>(me->Temporaries.at(1) + 1);
    me->Temporaries.at(0) = 0;
    if (selector == 0) return PrimitiveResult::True;

    std::optional<Base::Bytes> bytes;
    if (const auto* scope = dynamic_cast<const Content::BehaviorScope*>(context.Frame->Table.get())) {
        bytes = scope->StringTableBytes(context.Frame->TreeId, static_cast<std::uint16_t>(selector), index,
                                        context.World->Language);
    } else if (ISimulationHost* host = context.World->Host) {
        bytes = host->GenericSimsCall26StringBytes(*context.Frame, selector, index);
    } else {
        const Content::BehaviorScope* fallbackScope =
            me->TypeRecord != nullptr ? dynamic_cast<const Content::BehaviorScope*>(me->TypeRecord->BehaviorScope.get())
                                      : nullptr;
        if (fallbackScope == nullptr) {
            XObject* stackObject = context.StackObject();
            if (stackObject != nullptr && stackObject->TypeRecord != nullptr)
                fallbackScope =
                    dynamic_cast<const Content::BehaviorScope*>(stackObject->TypeRecord->BehaviorScope.get());
        }
        if (fallbackScope != nullptr)
            bytes = fallbackScope->StringTableBytes(context.Frame->TreeId, static_cast<std::uint16_t>(selector), index,
                                                    context.World->Language);
    }
    if (!bytes) {
        me->Temporaries.at(0) = -1;
        return PrimitiveResult::False;
    }

    const Base::Bytes& text = *bytes;
    std::size_t position = 0;
    int count = 0;
    while (position < text.size() && text[position] != 0 && count < 7) {
        int value = 0;
        while (position < text.size() && text[position] >= '0' && text[position] <= '9') {
            value = value * 10 + text[position] - '0';
            position++;
        }

        count++;
        me->Temporaries.at(static_cast<std::size_t>(count)) = static_cast<std::int16_t>(value);
        if (position < text.size() && text[position] != 0) position++;
    }

    me->Temporaries.at(0) = static_cast<std::int16_t>(count);
    return PrimitiveResult::True;
}

PrimitiveResult GenericSimsCallPrimitive::ExecuteCallTwentySevenOrTwentyEight(
    const TreeContext& context, XObject* me, GenericSimsCallRequestKind requestKind) {
    if (context.Frame->WaitState == 0 || !context.World->GenericSimsCallRequests.HasPending(me)) {
        context.World->GenericSimsCallRequests.Start(me, me->Temporaries.at(0), requestKind);
        context.Frame->WaitState = 1;
        return PrimitiveResult::Stop;
    }

    const std::optional<GenericSimsCallRequestResult> result = context.World->GenericSimsCallRequests.Poll(me);
    if (!result) return PrimitiveResult::Stop;

    me->Temporaries.at(0) = result->Temporary0;
    me->Temporaries.at(1) = result->Status == 2 ? result->Temporary1 : static_cast<std::int16_t>(0);
    return PrimitiveResult::True;
}

PrimitiveResult GenericSimsCallPrimitive::ExecuteCallTwentyFour(const TreeContext& context, XObject* me) {
    XObject* entry = me->ObjectTableEntry(context.Frame->StackObject);
    auto* resolved = dynamic_cast<XPerson*>(entry);
    if (resolved == nullptr) throw SimulationException(SimulationError::ObjectReferredToMustBeAPerson);
    if (!context.World->GenericSimsCallRecordCallbackTarget) return PrimitiveResult::False;
    const GenericSimsCallRecordTarget& target = *context.World->GenericSimsCallRecordCallbackTarget;

    ISimulationHost* host = context.World->Host;
    if (resolved->TypeRecord == nullptr) {
        if (host != nullptr) host->GenericSimsCall22Finalize(resolved);
        return PrimitiveResult::False;
    }

    const int personRecordIndex = context.World->PersonRecordIndex(resolved);
    if (personRecordIndex < 0) {
        if (host != nullptr) host->GenericSimsCall22Finalize(resolved);
        return PrimitiveResult::False;
    }
    const std::vector<std::int16_t>* personData = context.World->PersonRecordData(personRecordIndex);
    const std::int16_t oldStars =
        personData != nullptr ? personData->at(static_cast<std::size_t>(PersonData::FameStarPower09))
                              : static_cast<std::int16_t>(0);
    const bool result = context.World->TryDecrementFameStarPower(personRecordIndex, target.FameStarThresholds);
    if (result && personData != nullptr) {
        const std::int16_t newStars = personData->at(static_cast<std::size_t>(PersonData::FameStarPower09));
        context.World->OnStarPowerChange(resolved->Id, oldStars, newStars);
    }
    if (host != nullptr)
        host->GenericSimsCall22Finalize(resolved);
    else
        context.World->DispatchNotice(0x110, resolved->Id);
    return result ? PrimitiveResult::True : PrimitiveResult::False;
}

PrimitiveResult GenericSimsCallPrimitive::ExecuteCallEleven(const TreeContext& context, XObject* me) {
    auto* resolved = dynamic_cast<XPerson*>(me);
    if (resolved == nullptr) throw SimulationException(SimulationError::ObjectReferredToMustBeAPerson);
    SimulationWorld& world = *context.World;
    ISimulationHost* host = world.Host;
    if (host == nullptr) {
        world.RunGenericSimsCall11Native(resolved, me->Temporaries.at(0), me->Temporaries.at(1),
                                         me->Temporaries.at(2), me->Temporaries.at(3));
    } else {
        XObject* target = host->GenericSimsCall11CallbackTarget();
        if (target != nullptr && host->PassesAutonomyCallbackGate(target))
            host->InvokeGatedObjectCallback(target, GatedObjectCallbackRequest{3, 0x10, 0, 0});

        host->RunGenericSimsCall11Finalize(resolved, me->Temporaries.at(0), me->Temporaries.at(1),
                                           me->Temporaries.at(2), me->Temporaries.at(3));
    }
    context.World->GlobalPerson.ByteE1 = 1;
    return PrimitiveResult::True;
}

PrimitiveResult GenericSimsCallPrimitive::ExecuteCallSix(const TreeContext& context) {
    const std::shared_ptr<NeighborState> neighbor =
        context.World->Neighbors.GetValueOrDefault(context.Frame->StackObject);
    if (neighbor == nullptr) throw SimulationException(SimulationError::NeighborNotFound);
    ISimulationHost* host = context.World->Host;
    XObject* target = host != nullptr ? host->GenericSimsCall06CallbackTarget() : nullptr;
    if (host != nullptr && target != nullptr && host->PassesAutonomyCallbackGate(target))
        host->InvokeGatedObjectCallback(target, GatedObjectCallbackRequest{3, 0x10, 0x1b, 0});

    return RemoveFromFamily(*context.World, neighbor.get()) ? PrimitiveResult::True : PrimitiveResult::False;
}

PrimitiveResult GenericSimsCallPrimitive::ExecuteAddToFamily(const TreeContext& context, std::int16_t familyNumber) {
    SimulationWorld& world = *context.World;
    const std::shared_ptr<NeighborState> neighbor = world.Neighbors.GetValueOrDefault(context.Frame->StackObject);
    if (neighbor == nullptr) throw SimulationException(SimulationError::NeighborNotFound);
    INeighborhoodFamilies* families = world.NeighborhoodFamilies;
    if (families == nullptr || familyNumber == 0 || !families->Exists(familyNumber)) return PrimitiveResult::False;
    if (neighbor->PersonData.at(static_cast<std::size_t>(PersonData::FamilyNumber)) != 0 &&
        !RemoveFromFamily(world, neighbor.get()))
        return PrimitiveResult::False;
    return AddToFamily(world, neighbor.get(), *families, familyNumber) ? PrimitiveResult::True : PrimitiveResult::False;
}

bool GenericSimsCallPrimitive::AddToFamily(SimulationWorld& world, NeighborState* neighbor,
                                           INeighborhoodFamilies& families, std::int16_t familyNumber) {
    const int guid = neighbor->TypeRecordKey;
    if (families.HasMember(familyNumber, guid)) return false;
    families.AddMember(familyNumber, guid);
    world.RefreshNeighborInteractionManager();
    for (XObject* item : world.WalkOrder) {
        auto* person = dynamic_cast<XPerson*>(item);
        if (person == nullptr || person->TypeRecord == nullptr || person->TypeRecord->Key != guid) continue;
        (*person)[PersonData::FamilyNumber] = familyNumber;
        (*person)[PersonData::LingeringHouseNumber] = 0;
        break;
    }
    neighbor->PersonData.at(static_cast<std::size_t>(PersonData::FamilyNumber)) = familyNumber;
    neighbor->PersonData.at(static_cast<std::size_t>(PersonData::LingeringHouseNumber)) = 0;
    world.DirtyRelationshipFamilies.Add(familyNumber);
    world.DispatchNotice(0xe8, 0);
    return true;
}

bool GenericSimsCallPrimitive::RemoveFromFamily(SimulationWorld& world, NeighborState* neighbor) {
    const std::int16_t familyNumber =
        neighbor->PersonData.at(static_cast<std::size_t>(PersonData::FamilyNumber));
    if (familyNumber == 0) return false;
    INeighborhoodFamilies* families = world.NeighborhoodFamilies;
    const int guid = neighbor->TypeRecordKey;
    if (families == nullptr || !families->HasMember(familyNumber, guid)) return false;

    for (XObject* item : world.WalkOrder) {
        auto* person = dynamic_cast<XPerson*>(item);
        if (person == nullptr || person->TypeRecord == nullptr || person->TypeRecord->Key != guid) continue;
        (*person)[PersonData::FamilyNumber] = 0;
        break;
    }
    neighbor->PersonData.at(static_cast<std::size_t>(PersonData::FamilyNumber)) = 0;
    families->RemoveMember(familyNumber, guid);
    world.RefreshNeighborInteractionManager();
    world.DirtyRelationshipFamilies.Add(familyNumber);
    world.DispatchNotice(0xe8, 0);
    return true;
}

}  // namespace SimsEngine::Simulation
