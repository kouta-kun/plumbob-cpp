#include "SimsEngine/Simulation/SimulationWorld.hpp"

#include <algorithm>
#include <charconv>

#include "Base/Number.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Formats/InteractionTable.hpp"
#include "SimsEngine/Formats/ObjectDefinition.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "SimsEngine/Simulation/IdleForInputPrimitive.hpp"
#include "SimsEngine/Simulation/InteractionTestEvaluator.hpp"
#include "SimsEngine/Simulation/MenuTextSources.hpp"
#include "SimsEngine/Simulation/TreeRunner.hpp"
#include "SimsEngine/Simulation/WardrobeSuitService.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"
#include "SimsEngine/World/RoomMap.hpp"

namespace SimsEngine::Simulation {

namespace {

// short.TryParse with NumberStyles.None (digits) or AllowLeadingSign.
bool TryParseShort(const std::optional<std::string>& text, bool allowSign, std::int16_t& value) {
    value = 0;
    if (!text || text->empty()) return false;
    const char* first = text->data();
    const char* last = first + text->size();
    bool negative = false;
    if (allowSign && (*first == '+' || *first == '-')) negative = *first++ == '-';
    if (first == last) return false;
    int result = 0;
    for (; first != last; ++first) {
        if (*first < '0' || *first > '9') return false;
        result = result * 10 + (*first - '0');
        if (result > 32768) return false;
    }
    if (negative) result = -result;
    if (result > 32767) return false;
    value = static_cast<std::int16_t>(result);
    return true;
}

bool IsNullOrWhiteSpace(const std::optional<std::string>& text) { return !text || Base::Trim(*text).empty(); }

std::string NeedsMessage(const std::string& prefix, const std::optional<std::string>& location) {
    return location ? prefix + " (" + *location + ")." : prefix + ".";
}

}  // namespace

bool SimulationWorld::CancelInteractionAction(XPerson* person, int sequence) {
    if (sequence == person->GenericSimsCall02GateWordA84()) {
        if (!person->CurrentActionRecord || !person->CurrentActionRecord->Owner) return false;
        if (InteractionLifecycle.TryRequestGracefulExit(person, sequence)) return true;
        person->SetActivePriority(0);
        person->ActiveActionCancelRequested = true;
        const Formats::Interaction* cancelEntry = nullptr;
        const auto typeRecord = person->TypeRecord;
        const auto interactions = typeRecord ? typeRecord->Interactions : nullptr;
        if (!IdleForInputPrimitive::ShouldInterrupt(*this, person) && interactions) {
            for (const auto& entry : interactions->Interactions()) {
                if (entry.TtaIndex != 0x21) continue;
                cancelEntry = &entry;
                break;
            }
        }
        if (cancelEntry) {
            if ((cancelEntry->Flags & 4) == 0) {
                EnqueueInteractionAction(person, person, *cancelEntry, 0x21, 50, nullptr, true, 0);
            } else if (const auto scope = typeRecord->BehaviorScope; !ImmediateInteractionRunning && scope) {
                auto immediate = std::make_shared<ActionQueueSlot>();
                immediate->Person = person;
                immediate->Owner = person;
                immediate->RawDword10 = 0x21;
                immediate->ActionTree = cancelEntry->ActionTree;
                immediate->Threshold = 50;
                immediate->Flags = (cancelEntry->Flags & 0x100) != 0 ? 1 : 0;
                InteractionTestEvaluator::Evaluate(*this, person, {immediate}, false);
                if ((immediate->Flags & InteractionTestEvaluator::Passed) != 0) {
                    // The C# finally block.
                    struct Restore {
                        SimulationWorld& World;
                        XPerson* Person;
                        std::int16_t Priority;
                        std::shared_ptr<ActionQueueSlot> Action;
                        XPerson* ImmediatePerson;
                        ~Restore() {
                            Person->SetActivePriority(Priority);
                            World.ImmediateInteractionRunning = false;
                            World.ActiveImmediateAction = std::move(Action);
                            World.ActiveImmediatePerson = ImmediatePerson;
                        }
                    } restore{*this, person, person->ActivePriority(), ActiveImmediateAction, ActiveImmediatePerson};
                    ImmediateInteractionRunning = true;
                    ActiveImmediateAction = immediate;
                    ActiveImmediatePerson = person;
                    person->SetActivePriority(50);
                    TreeRunner::RunWithParameters(*this, person, scope,
                                                  static_cast<std::int16_t>(cancelEntry->ActionTree),
                                                  person->StackObjectKey(), immediate->Parameters);
                }
            }
        }
        return true;
    }

    const int count = person->ActionQueueEnd - person->ActionQueueCurrent;
    if (count < 0 || count > 8) return false;

    std::vector<std::shared_ptr<ActionQueueSlot>> survivors;
    survivors.reserve(static_cast<std::size_t>(count));
    bool removed = false;
    for (int index = 0; index < count; index++) {
        const auto action = person->ActionQueue[(person->ActionQueueCurrent + index) & 7];
        if (action->Sequence == sequence) {
            removed = true;
            if (action->Owner) ActionQueueRemovalNotices.push_back({person->RequestKey(), 0});
        } else {
            survivors.push_back(action->Copy());
        }
    }

    if (!removed) return false;
    for (auto& slot : person->ActionQueue) slot = ActionQueueSlot::EmptyRecord();
    for (std::size_t index = 0; index < survivors.size(); index++) person->ActionQueue[index] = survivors[index];
    person->ActionQueueCurrent = 0;
    person->ActionQueueEnd = static_cast<int>(survivors.size());
    return true;
}

void SimulationWorld::ApplyStartedInteractionAction(XPerson* person, const std::shared_ptr<ActionQueueSlot>& action) {
    if (const auto current = person->CurrentActionRecord; current && current->Owner)
        InteractionLifecycle.FinalizeAction(person, current->Sequence);
    std::optional<int> sequence;
    if (action->Owner && action->Sequence == 0) sequence = ++actionQueueSequence_;
    person->ApplyStartedActionState(*action, sequence);
    person->ActiveActionCancelRequested = false;
}

bool SimulationWorld::RequestInteractionExit(XPerson* person, int actionSequence) {
    const auto& current = person->CurrentActionRecord;
    if (!current || !current->Owner || current->Sequence != actionSequence) return false;
    return InteractionLifecycle.TryRequestGracefulExit(person, actionSequence);
}

void SimulationWorld::ApplyPersonObjectReferenceActionChanges(XPerson* person, XObject* subject) {
    if (const auto previous = person->PreviousActionRecord) {
        if (previous->Owner == subject)
            person->ClearPreviousActionRecord();
        else if (previous->Secondary == subject)
            previous->Secondary = nullptr;
    }

    if (const auto current = person->CurrentActionRecord) {
        if (current->Owner == subject)
            ApplyStartedInteractionAction(person, ActionQueueSlot::EmptyRecord());
        else if (current->Secondary == subject)
            current->Secondary = nullptr;
    }

    if (person->GenericSimsCall02ObjectA54 == subject) person->SetCurrentActionSecondaryReference(nullptr);
}

bool SimulationWorld::TryDequeueInteractionAction(XPerson* person, std::shared_ptr<ActionQueueSlot>& action) {
    const int current = person->ActionQueueCurrent;
    if (static_cast<std::uint32_t>(current) >= static_cast<std::uint32_t>(person->ActionQueueEnd)) {
        action = nullptr;
        return false;
    }

    action = person->ActionQueue[current & 7]->Copy();
    person->ActionQueueCurrent = current + 1;
    return true;
}

float SimulationWorld::InteractionAttenuation(XPerson* person, const Formats::Interaction& interaction) {
    const auto& tuning = SimulatorTuning;
    const bool visitor = person->SelectionWord5CC() != 0;
    switch (interaction.AttenuationCode) {
        case 0: return interaction.AttenuationValue;
        case 1: return 0.0f;
        case 2: return visitor ? tuning.VisitorLowAttenuation : tuning.FamilyLowAttenuation;
        case 3: return visitor ? tuning.VisitorModerateAttenuation : tuning.FamilyModerateAttenuation;
        case 4: return visitor ? tuning.VisitorHighAttenuation : tuning.FamilyHighAttenuation;
        default: return tuning.FallbackAttenuation;
    }
}

void SimulationWorld::AddObject(XObject* item) {
    // The table the object had before it joins the world's.
    const auto initialTable = item->ObjectTableEntries();
    NotePlacementMutation();
    XObject* previous = Objects.GetValueOrDefault(item->Id);
    if (previous) {
        if (previous != item) UnplaceObjectFromGridOrSlot(previous);
        const auto at = std::ranges::find(WalkOrder, previous);
        if (at == WalkOrder.end()) throw Base::ArgumentOutOfRangeException("index");
        *at = item;
        if (previous != item) {
            ClockManager.Remove(previous);
            SavedExecutionStacks.Remove(item->Id);
        }
    } else {
        WalkOrder.push_back(item);
    }
    Objects.Set(item->Id, item);
    const auto itemGuid = TypeAttributesGuid(item);
    if (itemGuid != 0) {
        const auto numTypeAttributes =
            item->Definition[static_cast<int>(Formats::ObjdField::NumTypeAttributes)];
        const int definitionAttributeCount =
            numTypeAttributes > 0 && numTypeAttributes <= 31999
                ? numTypeAttributes
                : static_cast<std::uint16_t>(item->Definition[static_cast<int>(Formats::ObjdField::NumAttributes)]);
        if (const auto* found = SharedTypeAttributes.Find(itemGuid)) {
            auto shared = *found;
            if (shared != item->TypeAttributes) {
                const int minLength =
                    std::max(definitionAttributeCount, static_cast<int>(item->TypeAttributes->size()));
                if (static_cast<int>(shared->size()) < minLength)
                    shared = GetOrCreateTypeAttributes(itemGuid, minLength);
                const auto nonZero = [](std::int16_t value) { return value != 0; };
                if (std::ranges::any_of(*item->TypeAttributes, nonZero) && std::ranges::none_of(*shared, nonZero))
                    std::ranges::copy(*item->TypeAttributes, shared->begin());
                item->TypeAttributes = shared;
            }
        } else if (!item->TypeAttributes->empty()) {
            SharedTypeAttributes.Set(itemGuid, item->TypeAttributes);
        } else {
            item->TypeAttributes = GetOrCreateTypeAttributes(
                itemGuid, definitionAttributeCount > 0 ? definitionAttributeCount : 8);
        }
    }
    if (!item->AssociatedPlacementHelper && item->TypeRecord && (item->TypeRecord->ExtensionFlagsCC & 1) != 0) {
        if (item->TypeRecord->ObjectType != XPerson::PersonType)
            item->TypeRecord->RuntimeExtension88Initialized = true;
        item->AssociatedPlacementHelper = std::make_shared<AssociatedPlacementHelper>();
        item->AssociatedPlacementHelper->Initialize(item);
        item->AssociatedPlacementExtensionFlag180 = true;
    }
    if (auto* person = dynamic_cast<XPerson*>(item)) InitializePersonTypeRecord(person);
    if (previous != item) {
        const int slot = ClockManager.Register(item);
        auto& table = *objectTableEntries_;
        while (static_cast<int>(table.size()) < slot) table.push_back(nullptr);
        table[static_cast<std::size_t>(slot) - 1] = item;
        for (auto* existing : WalkOrder) existing->AttachObjectTable(objectTableEntries_);
        InsertTileRoot(item);
        for (std::size_t index = 0; index < initialTable.size(); index++) {
            auto* entry = initialTable[index];
            if (entry && (index >= table.size() || !table[index])) {
                while (table.size() <= index) table.push_back(nullptr);
                table[index] = entry;
            }
        }
        for (auto* existing : WalkOrder) existing->AttachObjectTable(objectTableEntries_);
    }
}

bool SimulationWorld::Remove(std::int16_t id) {
    XObject* item = Objects.GetValueOrDefault(id);
    if (!Objects.Remove(id)) return false;
    if (auto* person = dynamic_cast<XPerson*>(item))
        InteractionLifecycle.FinalizeActor(person);
    else
        InteractionLifecycle.FinalizeRink(item);
    StopObjectSounds(id);
    UnplaceObjectFromGridOrSlot(item);
    const auto tableSlot = item->ClockManagerIndex;
    if (tableSlot > 0) {
        for (std::size_t i = 1; i < item->Slots.size(); i++) {
            const auto childKey = item->Slots[i];
            if (childKey <= 0) continue;
            auto* child = item->ObjectTableEntry(childKey);
            if (!child) child = ObjectTableEntry(childKey);
            if (!child) continue;
            if ((*child)[ObjectData::ParentId] == tableSlot) {
                (*child)[ObjectData::ParentId] = 0;
                (*child)[ObjectData::SlotHierNumber] = -1;
            }
        }
    }
    if (const auto at = std::ranges::find(WalkOrder, item); at != WalkOrder.end()) WalkOrder.erase(at);
    NotePlacementMutation();
    const bool hadLotListEntries = !WorldLotListEntries.empty();
    item->LotListEntries.clear();
    std::erase(WorldLotListEntries, item);
    ClockManager.Remove(item);
    auto& table = *objectTableEntries_;
    if (tableSlot > 0 && tableSlot <= static_cast<int>(table.size()) && table[tableSlot - 1] == item)
        table[tableSlot - 1] = nullptr;
    SavedExecutionStacks.Remove(id);
    DeferredDialogSounds.Remove(id);
    for (auto* existing : WalkOrder) {
        auto* existingPerson = dynamic_cast<XPerson*>(existing);
        if (!existingPerson) continue;
        std::erase_if(existingPerson->SavedPersonObjectReferences,
                      [item](const PersonObjectReference& reference) { return reference.Target == item; });
        if (existingPerson->GenericSimsCall02ObjectA54 == item)
            existingPerson->SetCurrentActionSecondaryReference(nullptr);
        existingPerson->InvalidateRuntimeObjectReferences(item);
    }
    if (hadLotListEntries && WorldLotListEntries.empty()) DispatchNotice(0x108, 0);
    return true;
}

bool SimulationWorld::KillObject(std::int16_t id) {
    auto* target = ObjectById(id);
    if (!target) return false;
    if ((target->MultiTileMasterId != 0 || target->MultiTileNextId != 0) && !HasFunction(target, 8)) {
        const auto members = MultiTileMembers(target);
        for (auto* member : members) member->Flags = (member->Flags & ~DyingObjectFlag) | DyingObjectFlag;
        bool removedAny = false;
        for (auto* member : members) {
            DispatchNotice(0x87, member->Id);
            NotifyPersonObjectReferenceRecipients(member);
            if (auto* killedMemberPerson = dynamic_cast<XPerson*>(member))
                ResetPersonForChangedCode(killedMemberPerson);
            DetachFromFootprintSlot(member);
            if (!Remove(member->Id)) continue;
            DispatchNotice(0x88, member->Id);
            removedAny = true;
        }
        return removedAny;
    }
    DispatchNotice(0x87, id);
    if (dynamic_cast<XPerson*>(target) &&
        ((target->Flags & 2u) != 0 || (*this)[SimulationGlobal::SelectedPersonID] == id)) {
        (*this)[SimulationGlobal::SelectedPersonID] = 0;
        if ((target->Flags & 2u) != 0)
            ApplyPersonRecordSelection(nullptr, Host);
        else
            DispatchNotice(0xe4, 0);
    }
    target->Flags = (target->Flags & ~DyingObjectFlag) | DyingObjectFlag;
    NotifyPersonObjectReferenceRecipients(target);
    if (auto* killedPerson = dynamic_cast<XPerson*>(target)) ResetPersonForChangedCode(killedPerson);
    DetachFromFootprintSlot(target);
    StopObjectSounds(id);
    if (!Remove(id)) return false;
    DispatchNotice(0x88, id);
    return true;
}

int SimulationWorld::RoomArea(std::int16_t roomId) {
    const auto room = static_cast<std::uint16_t>(roomId);
    const bool outside = RoomIsOutside(roomId);
    for (const auto& [level, map] : LotRoomMaps) {
        const int area = map->RoomHalfArea(room, outside);
        if (area > 0) return area;
    }
    return 0;
}

bool SimulationWorld::FacingClear(int tileX, int tileY, int level, int facing) {
    const auto* roomMap = LotRoomMaps.Find(level);
    return !roomMap || !BlocksRouteDirectionAt(**roomMap, tileX, tileY, facing);
}

std::shared_ptr<const InteractionBehaviorActionList> SimulationWorld::GetInteractionBehaviorActions(XObject* me,
                                                                                                    int listIndex) {
    auto* person = dynamic_cast<XPerson*>(me);
    return person ? WardrobeSuitService::GetActionList(*this, person, nullptr, listIndex) : nullptr;
}

ISimulationHost& SimulationWorld::RequireHost() {
    if (Host) return *Host;
    throw Base::InvalidOperationException(
        NeedsMessage("This variable needs a simulation host", CurrentExecutionLocation()));
}

ISimulationHost& SimulationWorld::RequireHost(const std::string& operation) {
    if (Host) return *Host;
    throw Base::InvalidOperationException(
        NeedsMessage("This operation needs a simulation host for " + operation, CurrentExecutionLocation()));
}

ISimulationCareerHost& SimulationWorld::RequireCareerHost(const std::string& operation) {
    if (CareerHost) return *CareerHost;
    if (Host) return *Host;
    throw Base::InvalidOperationException(
        NeedsMessage("This operation needs career data for " + operation, CurrentExecutionLocation()));
}

ISimulationAutonomyHost& SimulationWorld::RequireAutonomyHost() {
    if (AutonomyHost) return *AutonomyHost;
    if (Host) return *Host;
    throw Base::InvalidOperationException(
        NeedsMessage("This autonomy service needs a simulation host", CurrentExecutionLocation()));
}

IFamilyBudget& SimulationWorld::RequireFamilyBudget() {
    if (FamilyBudget) return *FamilyBudget;
    throw Base::InvalidOperationException("This primitive needs the family budget.");
}

std::optional<std::string> SimulationWorld::UiTextString(std::uint16_t tableId, int index) {
    if (UiTextFile) {
        if (const auto* chunk = UiTextFile->Find(Formats::ResourceType::Str, tableId)) {
            const auto strings = Formats::StringTable::Read(*UiTextFile, *chunk).ForLanguage(Language);
            if (index >= 0 && index < static_cast<int>(strings.size()) && !strings[index].empty())
                return strings[index];
        }
    }
    if (!ObjectRegistry) return std::nullopt;
    return ObjectRegistry->UiTextString(tableId, index, Language);
}

void SimulationWorld::SyncGenericSimsCall03DialogHandle() {
    if (Host) return;
    if (HasVisibleDialog()) {
        if (GenericSimsCall03State.PrimaryHandle == 0) {
            const int handle = static_cast<int>(std::max<std::int64_t>(1, dialogSequence_));
            GenericSimsCall03State.PrimaryHandle = handle;
            if (GenericSimsCall03State.LinkedGlobalWord60.value_or(0) == 0)
                GenericSimsCall03State.LinkedGlobalWord60 = 0xf;
            dialogOwnedGenericSimsCall03PrimaryHandle_ = handle;
        }
        return;
    }
    if (dialogOwnedGenericSimsCall03PrimaryHandle_ &&
        GenericSimsCall03State.PrimaryHandle == *dialogOwnedGenericSimsCall03PrimaryHandle_) {
        GenericSimsCall03State.PrimaryHandle = 0;
        if (GenericSimsCall03State.LinkedGlobalWord60 == 0xf) GenericSimsCall03State.LinkedGlobalWord60 = 0;
        dialogOwnedGenericSimsCall03PrimaryHandle_.reset();
    }
}

void SimulationWorld::DismissVisibleDialogRecords() {
    for (int i = static_cast<int>(DialogRecords.size()) - 1; i >= 0; i--) {
        const auto record = DialogRecords[i];
        if (!record->Visible) continue;
        record->State = record->AwaitsResponse ? 2 : 5;
        record->Visible = false;
        if (!record->AwaitsResponse) DialogRecords.erase(DialogRecords.begin() + i);
    }
    if (dialogOwnedGenericSimsCall03PrimaryHandle_ &&
        GenericSimsCall03State.PrimaryHandle == *dialogOwnedGenericSimsCall03PrimaryHandle_) {
        GenericSimsCall03State.PrimaryHandle = 0;
        if (GenericSimsCall03State.LinkedGlobalWord60 == 0xf) GenericSimsCall03State.LinkedGlobalWord60 = 0;
    }
    dialogOwnedGenericSimsCall03PrimaryHandle_.reset();
    ShowNextDialogRecord();
    SyncGenericSimsCall03DialogHandle();
}

std::shared_ptr<SimulationDialogRecord> SimulationWorld::DialogRecord(XObject* owner) {
    for (const auto& record : DialogRecords)
        if (record->Owner == owner) return record;
    return nullptr;
}

std::optional<int> SimulationWorld::DialogRecordState(XObject* owner) {
    const auto record = DialogRecord(owner);
    if (!record) return std::nullopt;
    return record->State;
}

bool SimulationWorld::HasVisibleBlockingDialog() const {
    return std::ranges::any_of(DialogRecords, [](const auto& record) {
        return record->Visible && record->Blocking && record->State < 2;
    });
}

bool SimulationWorld::HasVisibleDialog() const {
    return std::ranges::any_of(DialogRecords, [](const auto& record) { return record->Visible; });
}

void SimulationWorld::FlushDeferredDialogSounds(SimulationDialogRecord& record) {
    const auto id = record.Owner->Id;
    if (const auto* found = DeferredDialogSounds.Find(id)) {
        const auto ownerCues = *found;
        DeferredDialogSounds.Remove(id);
        for (const auto& cue : ownerCues)
            if (PlaySoundEvent) PlaySoundEvent(cue.Name, cue.OwnerId, cue.Pan, cue.Zoom);
    }
    if (record.DeferredSounds && !record.DeferredSounds->empty()) {
        const auto recordCues = std::move(*record.DeferredSounds);
        record.DeferredSounds.reset();
        for (const auto& cue : recordCues)
            if (PlaySoundEvent) PlaySoundEvent(cue.Name, cue.OwnerId, cue.Pan, cue.Zoom);
    }
}

std::shared_ptr<SimulationDialogRecord> SimulationWorld::CreateMessageDialog(
    XObject* owner, XObject* icon, const std::string& title, const std::string& message,
    const std::optional<std::string>& yes, const std::optional<std::string>& no,
    const std::optional<std::string>& cancel, std::uint8_t kind, bool blocking, bool awaitsResponse) {
    const auto token = "native-dialog-" + std::to_string(++dialogSequence_);
    auto record = std::make_shared<SimulationDialogRecord>(token, owner, icon, kind, title, message, yes, no, cancel,
                                                           blocking, awaitsResponse);
    record->Visible = blocking ? !HasVisibleBlockingDialog() : !HasVisibleDialog();
    record->State = !awaitsResponse && !blocking ? 1 : 0;
    if (!record->Visible && DeferringDialogSoundOwner == owner && !TransientSliceSounds.empty()) {
        record->DeferredSounds = TransientSliceSounds;
        TransientSliceSounds.clear();
    }
    DialogRecords.push_back(record);
    if (record->Visible) FlushDeferredDialogSounds(*record);
    SyncGenericSimsCall03DialogHandle();
    return record;
}

// style: 0 = Spellbook, 1 = Cookbook.
std::shared_ptr<SimulationDialogRecord> SimulationWorld::CreateBookDialog(XPerson* owner, std::uint8_t style) {
    if (style > 1) throw Base::ArgumentOutOfRangeException("style");
    if (HasVisibleDialog()) return nullptr;
    auto familyNumber = (*owner)[PersonData::FamilyNumber];
    if (familyNumber == 0) {
        if (const auto* neighbor = Neighbors.Find((*owner)[PersonData::NeighborId]))
            familyNumber = (*neighbor)->PersonData[static_cast<int>(PersonData::FamilyNumber)];
    }
    std::optional<std::string> familyName;
    if (familyNumber != 0 && MenuTextSources) familyName = MenuTextSources->FamilyName(familyNumber);
    if (IsNullOrWhiteSpace(familyName)) {
        if (!IsNullOrWhiteSpace(owner->Name))
            familyName = owner->Name;
        else if (owner->TypeRecord)
            familyName = owner->TypeRecord->CatalogName ? owner->TypeRecord->CatalogName : owner->TypeRecord->Name;
        else
            familyName.reset();
    }
    const auto token = "native-dialog-" + std::to_string(++dialogSequence_);
    auto record = std::make_shared<SimulationDialogRecord>(
        token, owner, nullptr, style == 0 ? std::uint8_t{12} : std::uint8_t{15},
        IsNullOrWhiteSpace(familyName) ? std::string("Family") : *familyName, "",
        UiTextString(142, 0).value_or("OK"), std::nullopt, std::nullopt, true, false);
    if (style == 0) {
        const auto age = (*owner)[PersonData::PersonAge];
        record->BookMode = static_cast<std::uint8_t>(age == 0 || age > 17 ? 1 : 0);
        record->BookAvailability = QuerySpellBookAvailability(owner, *record->BookMode);
    } else {
        record->BookMode = 2;
        const auto scope = std::dynamic_pointer_cast<const Content::BehaviorScope>(
            owner->TypeRecord ? owner->TypeRecord->BehaviorScope : nullptr);
        if (scope) {
            record->HideBookItem9 = !RunMagicMadeQuery(owner, scope, 3, 5);
            record->HideBookItem4 = !RunMagicMadeQuery(owner, scope, 4, 4);
        }
    }
    DialogRecords.push_back(record);
    SyncGenericSimsCall03DialogHandle();
    return record;
}

std::vector<SimulationBookAvailability> SimulationWorld::QuerySpellBookAvailability(XPerson* owner,
                                                                                    std::uint8_t mode) {
    const auto scope = std::dynamic_pointer_cast<const Content::BehaviorScope>(
        owner->TypeRecord ? owner->TypeRecord->BehaviorScope : nullptr);
    if (!scope) return {};
    // The C# finally block.
    struct Restore {
        XObject* Owner;
        std::vector<std::int16_t> Saved;
        ~Restore() { std::ranges::copy(Saved, Owner->Temporaries.begin()); }
    } restore{owner, owner->Temporaries};
    const auto& itemIds = MagicMasterSpellItemIds;
    std::vector<std::int16_t> contexts{0};
    if (mode != 1) contexts.insert(contexts.end(), itemIds.begin(), itemIds.end());
    std::vector<SimulationBookAvailability> result;
    result.reserve(contexts.size() * itemIds.size());
    for (const auto contextItemId : contexts) {
        for (const auto itemId : itemIds)
            result.push_back({contextItemId, itemId, RunMagicMadeQuery(owner, scope, contextItemId, itemId)});
    }
    return result;
}

bool SimulationWorld::RunMagicMadeQuery(XPerson* owner, const std::shared_ptr<const Content::BehaviorScope>& scope,
                                        std::int16_t contextItemId, std::int16_t itemId) {
    // The C# finally block.
    struct Restore {
        XObject* Owner;
        std::vector<std::int16_t> Saved;
        ~Restore() { std::ranges::copy(Saved, Owner->Temporaries.begin()); }
    } restore{owner, owner->Temporaries};
    const std::array<std::int16_t, 2> parameters{contextItemId, itemId};
    return TreeRunner::RunWithParameters(*this, owner, scope, 496, owner->StackObjectKey(), parameters);
}

void SimulationWorld::DismissDialogRecord(XObject* owner) {
    const auto record = DialogRecord(owner);
    if (!record) return;
    record->State = 5;
    record->Visible = false;
    ShowNextDialogRecord();
    SyncGenericSimsCall03DialogHandle();
}

void SimulationWorld::RespondMessageDialog(const std::string& token, std::uint8_t code,
                                           const std::optional<std::string>& responseText) {
    std::shared_ptr<SimulationDialogRecord> record;
    for (const auto& item : DialogRecords) {
        if (item->Token != token || !item->Visible) continue;
        record = item;
        break;
    }
    if (!record) throw Base::ArgumentException("Dialog is no longer active.");
    const int kind = record->Kind;
    if ((kind == 12 || kind == 15) && record->BookMode) {
        if (code != 0) throw Base::ArgumentException("Book dialog response code must be 0.");
        record->State = 2;
        record->Visible = false;
        if (!record->AwaitsResponse) std::erase(DialogRecords, record);
        ShowNextDialogRecord();
        SyncGenericSimsCall03DialogHandle();
        return;
    }
    if (kind == 2 || kind == 14) {
        const int max = kind == 2 ? 2 : 1;
        if (code > max) throw Base::ArgumentException("Invalid native dialog response.");
        record->State = code == 0 ? 2 : code == 1 ? 3 : 4;
    } else if (kind == 1) {
        if (code > 1) throw Base::ArgumentException("Invalid native dialog response.");
        record->State = code == 0 ? 2 : 3;
    } else if (kind == 6 || kind == 9) {
        if (code > 1) throw Base::ArgumentException("Invalid native selection response.");
        std::int16_t selection = -1;
        if (code == 1 && (!TryParseShort(responseText, false, selection) || selection < 0))
            throw Base::ArgumentException("A selected wardrobe or pet choice requires a nonnegative index.");
        if (kind == 6) {
            Dialog[0xf4] = code == 1 ? -2 : 0;
            Dialog[0xf6] = selection;
        } else {
            Dialog[0x100] = selection;
            Dialog[0x108] = code == 1 ? -2 : 0;
        }
        record->State = code == 1 ? 2 : 4;
    } else if (kind == 10) {
        auto* caller = dynamic_cast<XPerson*>(record->Owner);
        std::int16_t neighborId = 0;
        if (code > 1 || !caller || !TryParseShort(responseText, true, neighborId))
            throw Base::ArgumentException("Invalid native phone-book response.");
        if (code == 1) {
            const std::shared_ptr<NeighborState>* callerNeighbor = nullptr;
            if (neighborId > 0 && Neighbors.ContainsKey(neighborId))
                callerNeighbor = Neighbors.Find((*caller)[PersonData::NeighborId]);
            if (!callerNeighbor || (*callerNeighbor)->Relationships.Count(neighborId) == 0)
                throw Base::ArgumentException("The selected phone-book contact is no longer available.");
            Dialog[0xe8] = neighborId;
        } else {
            if (neighborId != -1) throw Base::ArgumentException("Phone-book cancellation must use -1.");
            Dialog[0xe8] = -9999;
        }
        record->State = code == 1 ? 2 : 3;
    } else if (kind == 5 || kind == 7 || kind == 8 || kind == 11 || kind == 13) {
        std::int16_t destination = 0;
        if (code > 1 || !TryParseShort(responseText, true, destination) || (code == 0 && destination != -1) ||
            (code == 1 && (destination < 1 || destination > 100)))
            throw Base::ArgumentException("Invalid native travel destination response.");
        // Maps destination dialog kinds to lot variable words for vacation, downtown, studio town,
        // community, and magic town destinations.
        const int offset = kind == 5 ? 0xea : kind == 7 ? 0xec : kind == 8 ? 0xf2 : kind == 11 ? 0xee : 0xf0;
        Dialog[offset] = destination;
        record->State = code == 1 ? 2 : 3;
    } else {
        if ((kind == 0 || kind == 3 || kind == 4 || kind == 12 || kind == 15) && code != 0)
            throw Base::ArgumentException("This native Dialog type accepts only its first button.");
        if (kind == 3 && responseText && Base::Utf16Length(*responseText) > 64)
            throw Base::ArgumentException("Text-entry response exceeds 64 characters.");
        if (kind == 3 && responseText &&
            responseText->find_first_of(std::string_view("\0\r\n", 3)) != std::string::npos)
            throw Base::ArgumentException("Text-entry response contains an unsupported character.");
        record->State = code == 0 ? 2 : code == 1 ? 3 : 4;
    }
    record->ResponseText = responseText;
    record->Visible = false;
    if (!record->AwaitsResponse || kind == 5 || kind == 6 || kind == 7 || kind == 8 || kind == 9 || kind == 10 ||
        kind == 11 || kind == 13)
        std::erase(DialogRecords, record);
    ShowNextDialogRecord();
    SyncGenericSimsCall03DialogHandle();
}

void SimulationWorld::CompleteDialogRecord(const std::shared_ptr<SimulationDialogRecord>& record) {
    // `record` may refer into DialogRecords.
    const auto completed = record;
    if (const auto at = std::ranges::find(DialogRecords, completed); at != DialogRecords.end())
        DialogRecords.erase(at);
    ShowNextDialogRecord();
    SyncGenericSimsCall03DialogHandle();
}

void SimulationWorld::ShowNextDialogRecord() {
    const auto show = [this](const auto& matches) {
        for (const auto& record : DialogRecords) {
            if (record->Visible || !matches(*record)) continue;
            const auto next = record;
            next->Visible = true;
            FlushDeferredDialogSounds(*next);
            return true;
        }
        return false;
    };
    if (!HasVisibleBlockingDialog() &&
        show([](const SimulationDialogRecord& record) { return record.Blocking && record.State < 2; }))
        return;
    if (HasVisibleDialog()) return;
    show([](const SimulationDialogRecord& record) { return record.State < 2; });
}

}  // namespace SimsEngine::Simulation
