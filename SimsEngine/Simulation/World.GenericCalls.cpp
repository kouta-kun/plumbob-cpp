#include "Base/FloatClass.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_set>

#include "Base/BinaryPrimitives.hpp"
#include "SimsEngine/Formats/Neighbors.hpp"
#include "SimsEngine/Formats/ObjectDefinition.hpp"
#include "SimsEngine/Formats/SimulationState.hpp"
#include "SimsEngine/Formats/SimulatorConstants.hpp"
#include "SimsEngine/Simulation/AutonomyCandidateEligibility.hpp"
#include "SimsEngine/Simulation/FanSeasons.hpp"
#include "SimsEngine/Simulation/FindLocationParams.hpp"
#include "SimsEngine/Simulation/GenericSimsCallRequestQueue.hpp"
#include "SimsEngine/Simulation/IFamilyBudget.hpp"
#include "SimsEngine/Simulation/InteractionScopeTable.hpp"
#include "SimsEngine/Simulation/Names.hpp"
#include "SimsEngine/Simulation/PersonMotiveDecay.hpp"
#include "SimsEngine/Simulation/TreeRunner.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"
#include "SimsEngine/World/RoomMap.hpp"

namespace SimsEngine::Simulation {

namespace {

// (int)float on .NET 9: saturates, and NaN becomes 0.
int ToInt32(float value) {
    if (Base::IsNaN(value)) return 0;
    if (value >= 2147483648.0f) return std::numeric_limits<int>::max();
    if (value <= -2147483648.0f) return std::numeric_limits<int>::min();
    return static_cast<int>(value);
}

template <typename TContainer, typename TValue>
int IndexOf(const TContainer& container, const TValue& value) {
    const auto found = std::ranges::find(container, value);
    return found == container.end() ? -1 : static_cast<int>(found - container.begin());
}

XPerson* PersonByTypeRecordKey(const std::vector<XObject*>& walkOrder, int key) {
    for (auto* item : walkOrder)
        if (auto* person = dynamic_cast<XPerson*>(item);
            person && person->TypeRecord && person->TypeRecord->Key == key)
            return person;
    return nullptr;
}

XPerson* PersonByStackObjectKey(const std::vector<XObject*>& walkOrder, std::int16_t key) {
    for (auto* item : walkOrder)
        if (auto* person = dynamic_cast<XPerson*>(item); person && person->StackObjectKey() == key) return person;
    return nullptr;
}

}  // namespace

void SimulationWorld::RunGenericSimsCall11Native(XObject* me, std::int16_t temporary0, std::int16_t temporary1,
                                                 std::int16_t temporary2, std::int16_t temporary3) {
    if (!me) throw Base::ArgumentNullException("me");
    if (!me->TypeRecord) return;

    std::shared_ptr<InteractionScopeTable> timeScope;
    XObject* companion = nullptr;
    bool wroteState = false;
    if (temporary3 == 1) {
        for (int index = 0; index < ActivePersonCount(); index++) {
            auto* person = ActivePersonAt(index);
            if (!person) continue;
            SavePersonRecord(person);
            const auto scope = InteractionExecutorScope(person);
            StoreGenericSimsCall11State(*scope, person);
            if (!timeScope) timeScope = scope;
            wroteState = true;
        }
        if (!wroteState && ActivePersonCount() == 0) {
            timeScope = InteractionExecutorScope(me);
            StoreGenericSimsCall11State(*timeScope, me);
            wroteState = true;
        }
    } else if (temporary3 == 0) {
        const auto sourceScope = InteractionExecutorScope(me);
        const int selector = temporary0 == -1 ? 3 : 1;
        std::int16_t cursor = -1;
        std::uint16_t ignored = 0;
        InteractionScopeEntry entry;
        if (sourceScope->TryFindNext(selector, cursor, 0, ignored) && sourceScope->TryGet(cursor, entry)) {
            XObject* selected = nullptr;
            if (entry.Mode != 0 && IndexOf(PersonRecordKeys, entry.Mode) >= 0) {
                for (auto* item : WalkOrder) {
                    if (!item->TypeRecord || item->TypeRecord->Key != entry.Mode) continue;
                    selected = item;
                    break;
                }
            }
            if (selected) {
                companion = selected;
                const auto selectedScope = InteractionExecutorScope(selected);
                if (selectedScope != sourceScope) StoreGenericSimsCall11State(*selectedScope, selected);
            }
        }
        StoreGenericSimsCall11State(*sourceScope, me);
        timeScope = sourceScope;
    } else {
        timeScope = InteractionExecutorScope(me);
        StoreGenericSimsCall11State(*timeScope, me);
    }

    if (timeScope) {
        int hour;
        int minute;
        if (StateClass(static_cast<std::int16_t>(ActiveLotNumber)) == 1 && temporary0 >= 0x28 && temporary0 < 0x32) {
            hour = temporary1;
            minute = temporary2;
        } else {
            hour = Clock.Hour + temporary1;
            minute = Clock.Minute + temporary2;
            if (minute > 59) {
                hour++;
                minute %= 60;
            }
            if (hour > 23) hour %= 24;
        }
        timeScope->AddOrIncrement(2, 7, hour);
        timeScope->AddOrIncrement(2, 8, minute);
    }

    PersistNeighborhoodState();
    if (temporary3 == 0 || temporary3 == 1) {
        auto* self = dynamic_cast<XPerson*>(me);
        const std::int16_t selfFamily = self ? (*self)[PersonData::FamilyNumber] : std::int16_t{0};
        auto* firstActive = ActivePersonCount() > 0 ? ActivePersonAt(0) : nullptr;
        const std::int16_t familyNumber =
            temporary3 == 1 && firstActive ? (*firstActive)[PersonData::FamilyNumber] : selfFamily;
        const int personGuid = temporary3 == 1 || !me->TypeRecord ? 0 : me->TypeRecord->Key;
        const int companionGuid =
            temporary3 == 0 && companion && companion != me && companion->TypeRecord ? companion->TypeRecord->Key : 0;
        PendingLotSwitch = LotSwitchRequest{temporary0, personGuid, familyNumber, companionGuid};
    }
}

void SimulationWorld::StoreGenericSimsCall11State(InteractionScopeTable& scope, XObject* source) {
    scope.RemoveEntriesWithKey(2);
    static constexpr std::pair<int, int> floatFields[] = {{9, 0}, {6, 1}, {5, 2}, {15, 3}, {7, 4}, {8, 5}, {14, 6}};
    auto* person = dynamic_cast<XPerson*>(source);
    for (const auto& [selector, mode] : floatFields) {
        const float value = person && static_cast<std::size_t>(selector) < person->Motives.size()
                                ? person->Motives[selector]
                                : source->InteractionExecutorFloats.GetValueOrDefault(selector);
        scope.AddOrIncrement(2, mode, ToInt32(std::trunc(value)));
    }
    scope.AddOrIncrement(2, 9, source->InteractionBehaviorSavedWord);
    scope.AddOrIncrement(2, 10, person ? person->PersonData.at(80)
                                       : source->InteractionExecutorWords.GetValueOrDefault(0x62c));
    scope.AddOrIncrement(2, 11, person ? person->PersonData.at(82)
                                       : source->InteractionExecutorWords.GetValueOrDefault(0x630));
    scope.AddOrIncrement(2, 12, person ? person->PersonData.at(81)
                                       : source->InteractionExecutorWords.GetValueOrDefault(0x62e));
}

bool SimulationWorld::HasVisitorInventoryEntry(XPerson* person) {
    const auto scope = InteractionExecutorScope(person);
    if (visitorAvatarAnimationKey_ == 0)
        for (const auto& avatar : scope->AvatarObjects)
            if (avatar->ObjectType == 13) visitorAvatarAnimationKey_ = avatar->AnimationKey;
    return scope->HasVisitorInventoryEntry(visitorAvatarAnimationKey_);
}

void SimulationWorld::InitializePersonTypeRecord(XPerson* person) {
    if (!person) throw Base::ArgumentNullException("person");
    const auto& typeRecord = person->TypeRecord;
    if (!typeRecord) return;
    std::int16_t slot = 0;
    if (const auto* found = PersonTypeRecordSlots.Find(typeRecord->Key)) {
        slot = *found;
    } else {
        std::int16_t candidate = 1;
        const auto taken = [this](std::int16_t value) {
            for (const auto& [key, existing] : PersonTypeRecordSlots)
                if (existing == value) return true;
            return false;
        };
        while (taken(candidate)) {
            if (candidate == std::numeric_limits<std::int16_t>::max())
                throw Base::InvalidOperationException(
                    "The person type-record manager exhausted its one-based short slots.");
            candidate++;
        }
        slot = candidate;
        PersonTypeRecordSlots.Add(typeRecord->Key, slot);
    }
    person->InteractionScopeKey5CA = slot;
}

std::optional<std::int16_t> SimulationWorld::ActivePersonRecordId(int index) {
    if (index < 0 || index >= static_cast<int>(PersonRecordKeys.size())) return std::nullopt;
    const int key = PersonRecordKeys[index];
    if (key == 0) return std::nullopt;
    if (auto* person = PersonByTypeRecordKey(WalkOrder, key)) return person->Id;
    return std::nullopt;
}

std::vector<GenericSimsCallChooserCandidate> SimulationWorld::GenericSimsCallChooserCandidates(
    XPerson* requestOwner, std::optional<int> viewerCenterX, std::optional<int> viewerCenterY) {
    if (!requestOwner) throw Base::ArgumentNullException("requestOwner");
    if (viewerCenterX.has_value() != viewerCenterY.has_value())
        throw Base::ArgumentException("GenericSimsCall chooser viewer center requires both coordinates.");
    std::vector<GenericSimsCallChooserCandidate> candidates;
    const auto typeRecords = requestOwner->GenericSimsCallPersonTypeRecords;  // held: materializing may rebuild it
    if (!typeRecords) return candidates;
    for (const auto& typeRecord : *typeRecords) {
        if (typeRecord.ObjectType != XPerson::PersonType) continue;
        const int rowIndex = IndexOf(PersonRecordKeys, typeRecord.TypeRecordKey);
        if (rowIndex < 0) continue;

        auto livePersonId = ActivePersonRecordId(rowIndex);
        if (!livePersonId && viewerCenterX && viewerCenterY)
            livePersonId = TryMaterializeGenericSimsCallPerson(typeRecord.TypeRecordKey, *viewerCenterX,
                                                               *viewerCenterY);
        const auto neighbor = PersonRecordNeighbor(rowIndex);
        auto* personData = PersonRecordData(rowIndex);
        GenericSimsCallChooserCandidate candidate;
        candidate.RegistryIndex = typeRecord.RegistryIndex;
        candidate.PersonTypeRecordIndex = typeRecord.Index;
        candidate.TypeRecordKey = typeRecord.TypeRecordKey;
        candidate.PersonRecordIndex = rowIndex;
        candidate.LivePersonId = livePersonId;
        if (neighbor) candidate.NeighborName = neighbor->Name;
        if (personData) candidate.PersonData = *personData;
        candidate.CatalogName = typeRecord.CatalogName;
        candidate.TypeName = typeRecord.TypeName;
        candidates.push_back(std::move(candidate));
    }

    return candidates;
}

std::optional<std::int16_t> SimulationWorld::TryMaterializeGenericSimsCallPerson(int typeRecordKey, int centerX,
                                                                                 int centerY) {
    if (IndexOf(PersonRecordKeys, typeRecordKey) < 0 || !ScopedNeighborPersonRecordId(typeRecordKey))
        return std::nullopt;
    auto* person = PersonByTypeRecordKey(WalkOrder, typeRecordKey);
    if (!person) return std::nullopt;

    FindLocationParams parameters;
    parameters.UseCenter = false;
    parameters.CenterX = centerX;
    parameters.CenterY = centerY;
    parameters.Height = 1;
    parameters.Direction = -1;
    parameters.ContinueFlag = 1;
    parameters.FlagB = 1;
    const auto checkStack = TreeRunner::CreateTransientStack(*this, person);
    ObjectPosition found;
    if (!FindLocation(person, parameters, found, checkStack.get())) {
        KillObject(person->Id);
        return std::nullopt;
    }

    PlaceObject(person, found, checkStack.get());
    RefreshPersonPlacementCallbacksAfterMovement(person);
    return person->Id;
}

bool SimulationWorld::TryChooseGenericSimsCallPerson(std::int64_t requestId, int personRecordIndex) {
    const auto requests = GenericSimsCallRequests.Snapshot();
    const auto request = std::ranges::find(requests, requestId, &GenericSimsCallPendingRequest::Id);
    if (request == requests.end() || request->Status != 0 ||
        request->Kind != GenericSimsCallRequestKind::Second)
        return false;
    if (std::ranges::find(requests, request->PersonKey, &GenericSimsCallPendingRequest::PersonKey)->Id != requestId)
        return false;

    auto* owner = PersonByStackObjectKey(WalkOrder, request->Temporary0);
    if (!owner) return false;
    std::optional<std::int16_t> livePersonId;
    int typeRecordKey = 0;
    for (const auto& row : GenericSimsCallChooserCandidates(owner)) {
        if (row.PersonRecordIndex != personRecordIndex || !row.LivePersonId) continue;
        livePersonId = row.LivePersonId;
        typeRecordKey = row.TypeRecordKey;
        break;
    }
    if (!livePersonId) return false;
    auto* selected = dynamic_cast<XPerson*>(ObjectById(*livePersonId));
    if (!selected || !selected->TypeRecord || selected->TypeRecord->Key != typeRecordKey) return false;

    if (!GenericSimsCallRequests.TryComplete(requestId, 0, selected->StackObjectKey(),
                                             GenericSimsCallRequestStatus::Succeeded))
        return false;
    GlobalPerson.ByteE0 = 1;
    return true;
}

std::optional<std::int16_t> SimulationWorld::ScopedNeighborPersonRecordId(int personRecordKey) {
    if (personRecordKey == 0 || IndexOf(PersonRecordKeys, personRecordKey) < 0) return std::nullopt;

    for (auto* item : WalkOrder)
        if (item->TypeRecord && item->TypeRecord->Key == personRecordKey) return item->ClockManagerIndex;

    if (ObjectGroupFactory) {
        if (const auto group = ObjectGroupFactory(personRecordKey)) {
            if (group->empty()) return std::nullopt;
            return (*group)[0]->ClockManagerIndex;
        }
    }

    auto* created = ObjectFactory ? ObjectFactory(personRecordKey) : nullptr;
    if (!created) return std::nullopt;
    Add(created);
    if (auto* person = dynamic_cast<XPerson*>(created)) InitializeCreatedPerson(person);
    InitializeCreatedObject(created);
    if (auto* postInitPerson = dynamic_cast<XPerson*>(created)) InitializeCreatedPerson(postInitPerson);
    return created->ClockManagerIndex;
}

int SimulationWorld::PersonRecordIndex(XObject* item) {
    if (!item->TypeRecord)
        throw Base::InvalidOperationException("Object " + std::to_string(item->Id) +
                                              " has no type record for person-record lookup.");
    return IndexOf(PersonRecordKeys, item->TypeRecord->Key);
}

std::vector<std::int16_t>* SimulationWorld::PersonRecordData(int personRecordIndex) {
    if (personRecordIndex < 0 || personRecordIndex >= static_cast<int>(PersonRecordKeys.size())) return nullptr;
    const int key = PersonRecordKeys[personRecordIndex];
    if (key != 0)
        if (auto* person = PersonByTypeRecordKey(WalkOrder, key)) return &person->PersonData;
    const auto neighbor = PersonRecordNeighbor(personRecordIndex);
    return neighbor ? &neighbor->PersonData : nullptr;
}

void SimulationWorld::ApplySimulatorConstants(const Formats::SimulatorConstants& constants) {
    const auto rounded = [&constants](const char* name, float fallback) {
        return ToInt32(std::nearbyint(constants.Get(name, fallback)));  // to even
    };
    SimulatorTuning = FindBestInteractionTuning::FromSimulatorConstants(constants);
    RoomScoreTuning = std::make_shared<const World::RoomScoreTuning>(
        World::RoomScoreTuning::FromSimulatorConstants(constants));
    HouseYardScoreMultiplier = constants.Get("yard score multiplier", 0.33f);
    HouseUpkeepPenaltyPerDirtyObject = rounded("upkeep penalty per dirty object", 6.0f);
    HouseUpkeepPenaltyPerBrokenObject = rounded("upkeep penalty per broken object", 15.0f);
    HouseLayoutHistoryFillValue = rounded("fill value for layout history", 200.0f);
    FriendshipThreshold = SimulatorTuning.FriendshipThreshold;
    ArchitectureValueMultiplier = constants.Get("architecture value multiplier", 0.7f);
}

bool SimulationWorld::InitializeAutonomyCandidate(XObject* item, XObject* root,
                                                  const Formats::InteractionTable* interactions) {
    if (!item) throw Base::ArgumentNullException("item");
    if (item != ObjectById(item->Id))
        throw Base::InvalidOperationException("Object " + std::to_string(item->Id) +
                                              " is not registered in this simulation world.");
    const bool eligible = AutonomyCandidateEligibility::IsEligible(item, root, interactions);
    ClockManager.SetFlag(item->ClockManagerIndex, 3, eligible);
    return eligible;
}

std::shared_ptr<NeighborState> SimulationWorld::PersonRecordNeighbor(int personRecordIndex) {
    if (personRecordIndex < 0 || personRecordIndex >= static_cast<int>(PersonRecordKeys.size())) return nullptr;
    const auto index = static_cast<std::size_t>(personRecordIndex);
    while (PersonRecordNeighborIds.size() <= index) PersonRecordNeighborIds.push_back(std::nullopt);
    if (const auto neighborId = PersonRecordNeighborIds[index]) return Neighbors.GetValueOrDefault(*neighborId);

    const int key = PersonRecordKeys[index];
    for (const auto& neighbor : NeighborWalkOrder) {
        if (!neighbor || neighbor->TypeRecordKey != key) continue;
        PersonRecordNeighborIds[index] = neighbor->Id;
        return neighbor;
    }
    PersonRecordNeighborIds[index] = std::int16_t{0};
    return nullptr;
}

int SimulationWorld::FameFriendStarPower(int personRecordIndex) {
    const auto subject = PersonRecordNeighbor(personRecordIndex);
    if (!subject) return 0;

    int total = 0;
    for (const auto& candidate : NeighborWalkOrder) {
        if (!candidate || candidate == subject) continue;
        const auto& flags = candidate->FriendEligibilityObjectFlagsB4;
        if (!flags || (*flags & 0xC) != 4) continue;
        const auto candidateFamily = candidate->PersonData.at(61);
        const auto subjectFamily = subject->PersonData.at(61);
        if (candidateFamily == 0 || candidateFamily == subjectFamily) continue;

        auto& candidateToSubject = candidate->Relationships;
        auto& subjectToCandidate = subject->Relationships;
        if (candidateToSubject.Count(subject->Id) == 0 || subjectToCandidate.Count(candidate->Id) == 0) continue;
        if (candidateToSubject.Get(subject->Id, 0) < FriendshipThreshold ||
            subjectToCandidate.Get(candidate->Id, 0) < FriendshipThreshold)
            continue;
        total += candidate->PersonData.at(81);
    }
    return total;
}

bool SimulationWorld::MeetsFameFriendPowerGate(int personRecordIndex, int requiredFriendPower) {
    return static_cast<float>(requiredFriendPower) <=
           static_cast<float>(FameFriendStarPower(personRecordIndex)) * 0.5f;
}

std::optional<FamePromotionCandidate> SimulationWorld::EvaluateFamePromotion(
    int personRecordIndex, const GenericSimsCallRecordTarget& target) {
    auto* data = PersonRecordData(personRecordIndex);
    if (!data) return std::nullopt;
    const auto stars = data->at(static_cast<std::size_t>(PersonData::FameStarPower09));
    if (stars < 0 || stars >= 10 || stars >= static_cast<int>(target.FameStarThresholds.size()) ||
        stars >= static_cast<int>(target.FameFriendThresholds.size()))
        return std::nullopt;
    if (data->at(static_cast<std::size_t>(PersonData::FameScore)) < target.FameStarThresholds[stars])
        return std::nullopt;

    static constexpr int skillFields[] = {10, 12, 11, 17, 18, 15};
    if (target.FameSkillThresholds.size() < std::size(skillFields)) return std::nullopt;
    for (std::size_t skill = 0; skill < std::size(skillFields); skill++) {
        const auto& rows = target.FameSkillThresholds[skill];
        if (stars >= static_cast<int>(rows.size())) return std::nullopt;
        const int threshold = rows[stars];
        const int raw = data->at(skillFields[skill]);
        const int required = threshold * 100 <= raw ? 0 : threshold;
        const int level = std::clamp(raw / 100, 0, 10);
        if (level < required) return std::nullopt;
    }
    return FamePromotionCandidate{data, stars, target.FameFriendThresholds[stars]};
}

void SimulationWorld::ApplyFamePromotion(const FamePromotionCandidate& candidate) {
    const auto promoted = static_cast<std::int16_t>(candidate.CurrentStarPower + 1);
    auto& data = *candidate.PersonData;
    data.at(static_cast<std::size_t>(PersonData::FameStarPower09)) = promoted;
    if (data.at(static_cast<std::size_t>(PersonData::FameStarHighWatermark)) < promoted)
        data.at(static_cast<std::size_t>(PersonData::FameStarHighWatermark)) = promoted;
}

bool SimulationWorld::TryDecrementFameStarPower(int personRecordIndex,
                                                const std::vector<int>& fameStarThresholds) {
    auto* personData = PersonRecordData(personRecordIndex);
    if (!personData) return false;

    const auto starPower = personData->at(static_cast<std::size_t>(PersonData::FameStarPower09));
    if (starPower <= 0 || starPower > static_cast<int>(fameStarThresholds.size())) return false;
    if (personData->at(static_cast<std::size_t>(PersonData::FameScore)) >= fameStarThresholds[starPower - 1])
        return false;
    personData->at(static_cast<std::size_t>(PersonData::FameStarPower09)) = static_cast<std::int16_t>(starPower - 1);
    return true;
}

std::optional<PersonRecordSelection> SimulationWorld::EvaluatePersonRecordSelection(int index) {
    if (!PersonRecordManagerPresent) return std::nullopt;
    const int key = index >= 0 && index < static_cast<int>(PersonRecordKeys.size()) ? PersonRecordKeys[index] : 0;
    auto* person = key == 0 ? nullptr : ObjectByTypeRecordKey(key);
    if (!person) return PersonRecordSelection{nullptr};

    const auto state = EffectiveStateValue(person);
    const int stateClass = StateClass(state);
    if (stateClass == 1)
        return PersonRecordSelection{PersonSelectionOverride || person->SelectionWord5CC() == 0 ? person : nullptr};

    if (stateClass != 2 && !(state > 0x14 && state < 0x1f) && !(state > 0x27 && state < 0x32)) return std::nullopt;

    if (PersonSelectionOverride) return PersonRecordSelection{person};
    if (state <= 0x14 || state >= 0x1f) {
        if (StoredSlotPersonId && person->SelectionWord606() == *StoredSlotPersonId)
            return PersonRecordSelection{person};
    }

    return PersonRecordSelection{person->SelectionWord5CC() != 2 ? person : nullptr};
}

void SimulationWorld::ApplyPersonRecordSelection(XObject* selected, ISimulationHost* host) {
    XObject* previous = nullptr;
    for (auto* item : WalkOrder) {
        if ((item->Flags & 2) == 0) continue;
        previous = item;
        break;
    }
    if (previous == selected) return;

    if (previous) {
        SetPersonSelectionFlags(previous, static_cast<std::uint8_t>(previous->Flags & 0x1d), host);
        if (host) {
            host->RefreshDisplay();
            host->SelectedPersonChanged(previous);
        }
    }

    if (!selected) {
        DispatchNotice(0xe4, 0);
        return;
    }

    SetPersonSelectionFlags(selected, static_cast<std::uint8_t>((selected->Flags & 0x1f) | 2), host);
    if (host) {
        host->RefreshDisplay();
        host->SelectedPersonChanged(selected);
    }
    DispatchNotice(0xe4, selected->RequestKey());
}

void SimulationWorld::SetPersonSelectionFlags(XObject* person, std::uint8_t lowFiveBits, ISimulationHost* host) {
    lowFiveBits &= 0x1f;
    if (person->Definition[static_cast<int>(Formats::ObjdField::MasterId)] != 0) {
        if (HasFunction(person, 8)) {
            if ((person->Flags & 0x1f) != lowFiveBits) {
                person->Flags = (person->Flags & ~0x1fu) | lowFiveBits;
                if (host) host->RefreshDisplay();
            }
            return;
        }

        SetMultiTilePersonSelectionFlags(person, lowFiveBits, host);
        return;
    }

    if ((person->Flags & 0x1f) == lowFiveBits) return;
    person->Flags = (person->Flags & ~0x1fu) | lowFiveBits;
    if (host) host->RefreshDisplay();
}

void SimulationWorld::SetMultiTilePersonSelectionFlags(XObject* person, std::uint8_t lowFiveBits,
                                                       ISimulationHost* host) {
    auto* current = person;
    if (person->MultiTileMasterId != 0) {
        current = ObjectById(person->MultiTileMasterId);
        if (!current)
            throw Base::InvalidOperationException("Multi-tile object " + std::to_string(person->Id) +
                                                  " names missing master " +
                                                  std::to_string(person->MultiTileMasterId) + ".");
    }
    std::unordered_set<std::int16_t> visited;
    while (true) {
        if (!visited.insert(current->Id).second)
            throw Base::InvalidOperationException("Multi-tile selection chain loops at object " +
                                                  std::to_string(current->Id) + ".");

        if ((current->Flags & 0x1f) != lowFiveBits) {
            current->Flags = (current->Flags & ~0x1fu) | lowFiveBits;
            if (host) host->RefreshDisplay();
        }

        if (current->MultiTileNextId == 0) return;
        auto* next = ObjectById(current->MultiTileNextId);
        if (!next)
            throw Base::InvalidOperationException("Multi-tile object " + std::to_string(current->Id) +
                                                  " names missing next object " +
                                                  std::to_string(current->MultiTileNextId) + ".");
        current = next;
    }
}

std::int16_t SimulationWorld::EffectiveStateValue(XObject* item) {
    return item->StateValue != 0 ? item->StateValue : NeighborInteractionGlobalStateValue;
}

int SimulationWorld::StateClass(std::int16_t state) {
    if (state == 0) return 1;
    for (const auto& entry : StateClasses)
        if (entry.State == state) return entry.Class;
    return 0;
}

void SimulationWorld::RunLotUpkeep(XObject* runningObject) {
    if (!runningObject) throw Base::ArgumentNullException("runningObject");
    if (!LotUpkeepManagerPresent) return;

    std::vector<std::int16_t> minResources;
    std::int16_t familyNumber = 0;
    bool hasMembers = false;
    std::vector<std::int16_t> familyResources;
    if (runningObject->LotUpkeepGateByte14C) {
        if (runningObject->TableWord10C == 0 || runningObject->TableWord10C != GlobalPerson.LotUpkeepMatchWord22 ||
            StateClass(EffectiveStateValue(runningObject)) != 1 || !runningObject->LotUpkeepPointer128Present)
            return;
        minResources = runningObject->LotUpkeepMinimumResources;
    } else if (TryLookupActiveFamilyUpkeep &&
               TryLookupActiveFamilyUpkeep(familyNumber, hasMembers, familyResources) && familyNumber != 0 &&
               familyNumber == GlobalPerson.LotUpkeepMatchWord22 &&
               StateClass(static_cast<std::int16_t>(ActiveLotNumber)) == 1 && hasMembers &&
               familyResources.size() >= 6) {
        minResources = familyResources;
    } else {
        return;
    }

    auto* magicMaster = ObjectByTypeRecordKey(static_cast<int>(0xB6C90029u));
    if (!magicMaster) return;
    auto& resources = magicMaster->Attributes;
    if (resources.size() < 6)
        throw Base::InvalidOperationException(
            "Sims.exe FUN_00410b89 requires six Magic Master Spells resource attributes.");
    for (std::size_t i = 0; i < 6; i++) {
        if (FanSeasons)
            resources[i] = static_cast<std::int16_t>(resources[i] | minResources.at(i));
        else if (resources[i] < minResources.at(i))
            resources[i] = minResources.at(i);
    }
}

void SimulationWorld::UpdatePersonRoomMotive(XPerson* person) {
    if (!person) throw Base::ArgumentNullException("person");
    const auto currentRoom = static_cast<std::uint16_t>(person->RoomWord84());
    const auto previousRoom = person->LastObservedRoomIdAFC;
    person->LastObservedRoomIdAFC = currentRoom;
    if (previousRoom != currentRoom && (*person)[PersonData::Gender] < 2) {
        const auto someoneStayed = [&] {
            for (const auto& [id, item] : Objects) {
                auto* other = dynamic_cast<XPerson*>(item);
                if (other && other != person && (other->FootprintFlags614() & 1) == 0 &&
                    (other->FootprintFlags634() & 1) == 0 && other->LastObservedRoomIdAFC == previousRoom)
                    return true;
            }
            return false;
        };
        if (PersonRoomMotiveEntries.ContainsKey(previousRoom) && !someoneStayed())
            SetRoomLightsEnabled(previousRoom, false);
        if (PersonRoomMotiveEntries.ContainsKey(currentRoom)) SetRoomLightsEnabled(currentRoom, true);
    }
    if (previousRoom != currentRoom &&
        ((person->Flags & 2) != 0 || (*this)[SimulationGlobal::SelectedPersonID] == person->Id))
        DispatchNotice(0xf7, 0);
    if (currentRoom == 0xfffb) return;  // Room ID 0xfffb (-5) represents the off-lot sentinel value.

    float motive = 0.0f;
    if (const auto* room = PersonRoomMotiveEntries.Find(currentRoom))
        motive = room->IsOutside ? OutsidePersonRoomMotiveValue : room->InteriorValue;
    const auto stateValue = EffectiveStateValue(person);
    if (currentRoom == 0 && StateClass(stateValue) != 1 && motive < 0.0f) motive = 0.0f;
    (*person)[Motive::Room] = motive;
}

void SimulationWorld::RefreshPersonRoomStateAfterMovement(XPerson* person) {
    if (!person) throw Base::ArgumentNullException("person");
    if (person->LastObservedRoomIdAFC == static_cast<std::uint16_t>(person->RoomWord84())) return;
    UpdatePersonRoomMotive(person);
}

void SimulationWorld::RefreshPersonPlacementCallbacksAfterMovement(XPerson* person) {
    if (!person) throw Base::ArgumentNullException("person");
    RefreshPersonRoomStateAfterMovement(person);
    InvalidateAnimatorRootGrid(person);
    person->AnimatorPoolTile = IsPoolTile(person->Position);
}

void SimulationWorld::InvalidateAnimatorRootGrid(XPerson* person) {
    person->AnimatorRootX = std::nullopt;
    person->AnimatorRootY = std::nullopt;
    person->AnimatorRootDirection = std::nullopt;
}

void SimulationWorld::SetRoomLightsEnabled(std::uint16_t roomId, bool enabled) {
    const auto* found = PersonRoomMotiveEntries.Find(roomId);
    if (!found || found->IsOutside || found->LightsEnabledFlag73 == (enabled ? 1 : 0) ||
        found->LightOverrideFlag75 != 0)
        return;

    auto room = *found;
    room.LightsEnabledFlag73 = enabled ? 1 : 0;
    PersonRoomMotiveEntries.Set(roomId, room);
    constexpr auto ceiling = World::RoomScoreTuning::DaylightCeiling;
    if (room.LightingObjectCount140 != 0 || room.LightLevel6c >= ceiling) return;

    DispatchNotice(0xf1, roomId);
    const float light = enabled ? ceiling : room.LightLevel6c;
    for (const auto& [level, roomMap] : LotRoomMaps) {
        if (!LotRoomLightMaps.ContainsKey(level) || IndexOf(roomMap->RoomIds, roomId) < 0) continue;
        WriteRoomLightMap(*roomMap, roomId, light);
        break;
    }
}

bool SimulationWorld::SleepWritesWaitCell(XObject* item) {
    if (!item) throw Base::ArgumentNullException("item");
    if (item->Definition[static_cast<int>(Formats::ObjdField::Type)] == 2) return false;
    if (!item->RuntimeSlots.empty() && item->RuntimeSlots[0]->ReadWord(0x10) != 0) return false;
    return item->SleepGateWord7C() == 0;
}

void SimulationWorld::RefreshNeighborInteractionManager() {
    const bool managerAllowsSelection = StateClass(NeighborInteractionGlobalStateValue) == 1;
    for (auto* object : WalkOrder) {
        auto* item = dynamic_cast<XPerson*>(object);
        if (!item) continue;
        std::int16_t selection = item->SelectionWord5CC() == 0 ? std::int16_t{1} : item->SelectionWord5CC();
        const auto& typeRecord = item->TypeRecord;
        if (!typeRecord)
            throw Base::InvalidOperationException(
                "Sims.exe FUN_0045741b would dereference a missing type record on object " +
                std::to_string(item->Id) + ".");
        if (IndexOf(NeighborInteractionManagerTypeKeys, typeRecord->Key) >= 0) selection = 0;
        if (!managerAllowsSelection && selection == 0) selection = 1;
        item->SetSelectionWord5CC(selection);
    }
}

void SimulationWorld::MaintainLotList(XObject* owner) {
    const bool wasEmpty = WorldLotListEntries.empty() && owner->LotListEntries.empty();
    owner->LotListEntries.push_back(owner);
    WorldLotListEntries.push_back(owner);
    if (wasEmpty) DispatchNotice(0x108, 0);
}

void SimulationWorld::RemoveFromLotList(XObject* owner) {
    const bool wasEmpty = WorldLotListEntries.empty() && owner->LotListEntries.empty();
    if (const auto found = std::ranges::find(owner->LotListEntries, owner); found != owner->LotListEntries.end())
        owner->LotListEntries.erase(found);
    if (const auto found = std::ranges::find(WorldLotListEntries, owner); found != WorldLotListEntries.end())
        WorldLotListEntries.erase(found);
    const bool isEmpty = WorldLotListEntries.empty() && owner->LotListEntries.empty();
    if (wasEmpty != isEmpty) DispatchNotice(0x108, 0);
}

XObject* SimulationWorld::FindInteractionObjectByTableWord(std::int16_t id) {
    for (auto* item : InteractionLookupOrder)
        if (item->TableWord10C == id) return item;
    return nullptr;
}

XObject* SimulationWorld::NeighborTableEntry(std::int16_t index) {
    return index > 0 && index <= static_cast<int>(NeighborTableEntries.size()) ? NeighborTableEntries[index - 1]
                                                                              : nullptr;
}

void SimulationWorld::SetNeighborTableEntry(std::int16_t index, XObject* item) {
    if (index < 1) throw Base::ArgumentOutOfRangeException("index");
    while (static_cast<int>(NeighborTableEntries.size()) < index) NeighborTableEntries.push_back(nullptr);
    NeighborTableEntries[index - 1] = item;
}

int SimulationWorld::StackObjectCreateKey(std::int16_t index) {
    const auto neighbor = NeighborManagerEntry(index);
    return neighbor && neighbor->FriendEligibilityObjectFlagsB4 ? neighbor->TypeRecordKey : 0;
}

int SimulationWorld::GenericSimsCall05Amount(XObject* item) {
    const auto managerWord = GenericSimsCall05ManagerWord164;
    if (!managerWord || *managerWord == 0 || item->Position.Height != *managerWord)
        return item->ObjectValueWord118 + item->ObjectValueWord11C;

    const auto require = [](const auto& value, const char* name) {
        if (!value)
            throw Base::InvalidOperationException(std::string("GenericSimsCall 0x05 special value path needs ") +
                                                  name + " from the game state.");
        return *value;
    };
    const int mode = require(ObjectValueGlobalWord50, "ObjectValueGlobalWord50");
    const int funds = require(ObjectValueGlobalWord90, "ObjectValueGlobalWord90");
    const int word9C = require(ObjectValueGlobalWord9C, "ObjectValueGlobalWord9C");
    const int wordA0 = require(ObjectValueGlobalWordA0, "ObjectValueGlobalWordA0");
    const int wordA4 = require(ObjectValueGlobalWordA4, "ObjectValueGlobalWordA4");
    const float multiplier = require(ArchitectureValueMultiplier, "ArchitectureValueMultiplier");
    const int scaled = MultiplyAndTruncateX87(wordA4, multiplier);
    const int availableFunds = mode == 1 ? 999999 : funds;
    return availableFunds + wordA0 + word9C + scaled;
}

bool SimulationWorld::TryGetGenericSimsCall05FamilyAmount(std::int16_t familyNumber, int& amount) {
    amount = 0;
    int houseNumber = 0;
    int budget = 0;
    int value = 0;
    if (!TryLookupFamilyValuation || !TryLookupFamilyValuation(familyNumber, houseNumber, budget, value))
        return false;

    if (ActiveLotNumber != 0 && houseNumber == ActiveLotNumber) {
        const int availableFunds = (*this)[SimulationGlobal::SimlessBuildMode] == 1
                                       ? 999999
                                       : (FamilyBudget ? FamilyBudget->ReadFamilyBudget() : budget);
        const auto simi = SavedSimulationState;
        const int lotValue = simi ? simi->Field0x9C() : 0;
        const auto valuation = LiveLotValuationProvider
                                   ? LiveLotValuationProvider()
                                   : LotValuation{simi ? simi->Field0xA0() : 0, simi ? simi->Field0xA4() : 0};
        const int scaled =
            MultiplyAndTruncateX87(valuation.Architecture, ArchitectureValueMultiplier.value_or(0.7f));
        amount = availableFunds + lotValue + valuation.Furnishings + scaled;
    } else {
        amount = budget + value;
    }
    return true;
}

// The C# computes this with BigInteger; the product of an int and a 24-bit significand fits in 64 bits.
int SimulationWorld::MultiplyAndTruncateX87(int value, float factor) {
    const int bits = Base::BinaryPrimitives::SingleToInt32Bits(factor);
    const int exponentBits = (bits >> 23) & 0xff;
    if (exponentBits == 0xff) return 0;
    std::int64_t significand = bits & 0x7fffff;
    const int exponent = exponentBits == 0 ? -149 : exponentBits - 127 - 23;
    if (exponentBits != 0) significand |= 1 << 23;

    std::int64_t product = static_cast<std::int64_t>(value) * significand;
    if (bits < 0) product = -product;
    const bool negative = product < 0;
    std::int64_t magnitude = negative ? -product : product;
    if (exponent >= 0) {
        // Outside the range of long the result is 0, and so is long.MinValue truncated to int.
        if (magnitude != 0 &&
            (exponent >= 63 || magnitude > (std::numeric_limits<std::int64_t>::max() >> exponent)))
            return 0;
        if (magnitude != 0) magnitude <<= exponent;
    } else {
        magnitude = -exponent >= 63 ? 0 : magnitude >> -exponent;
    }
    return static_cast<int>(negative ? -magnitude : magnitude);
}

XObject* SimulationWorld::ObjectByStackObject(XObject* me, std::int16_t key) {
    if (!me->ObjectTableEntries().empty()) return me->ObjectTableEntry(key);
    return me->HasRequestKey ? nullptr : ObjectById(key);
}

void SimulationWorld::SavePersonRecord(XPerson* person) {
    const auto neighborId = (*person)[PersonData::NeighborId];
    if (neighborId < 1) return;
    const auto* found = Neighbors.Find(neighborId);
    if (!found) return;
    auto& neighbor = **found;
    bool changed = neighbor.PersonRecordVersion != 10;
    neighbor.PersonRecordVersion = 10;
    if (SavedNeighbors) {
        for (const auto& saved : SavedNeighbors->Entries()) {
            if (saved.NeighborId != neighborId) continue;
            if (saved.Name != neighbor.Name) changed = true;
            break;
        }
    }
    if (person->Name && neighbor.Name != person->Name) {
        neighbor.Name = person->Name;
        changed = true;
    }
    const auto copy = [&](std::size_t field) {
        if (field >= neighbor.PersonData.size() || field >= person->PersonData.size()) return;
        if (neighbor.PersonData[field] == person->PersonData[field]) return;
        neighbor.PersonData[field] = person->PersonData[field];
        changed = true;
    };
    for (const auto field : PersonRecordFieldsVersion10) copy(field);
    if (FanSeasons)
        for (const auto field : FanRainwearPersonRecordFields) copy(static_cast<std::size_t>(field));
    PersistentPersonDataDirty |= changed;
    if (changed) DirtyPersistentPersonNeighborIds.Add(neighborId);
}

void SimulationWorld::SaveAllPersistentPersonData() {
    for (auto* item : WalkOrder)
        if (auto* person = dynamic_cast<XPerson*>(item)) SavePersonRecord(person);
}

XObject* SimulationWorld::ObjectByTypeRecordKey(int key) {
    for (auto* item : WalkOrder) {
        const auto& record = item->TypeRecord;
        if (!record)
            throw Base::InvalidOperationException(
                "Sims.exe FUN_0045741B would dereference a missing type record on object " +
                std::to_string(item->Id) + ".");
        if (record->Key == key) return item;
    }

    return nullptr;
}

void SimulationWorld::UpdateGenericSimsCallRequests() {
    auto* host = Host;
    for (const auto& request : GenericSimsCallRequests.Snapshot()) {
        if (request.Status != 0) continue;

        if (host && !host->GenericSimsCallRequestManagerAvailable()) continue;

        auto* target = PersonByStackObjectKey(WalkOrder, request.Temporary0);
        if (!target) {
            GenericSimsCallRequests.TryComplete(request.Id, request.Temporary0, request.Temporary1,
                                                GenericSimsCallRequestStatus::Failed);
            continue;
        }

        if (!host && !AutoProcessGenericSimsCallRequests) continue;

        GenericSimsCallRequestCompletion result;
        if (host) {
            result = host->ProcessGenericSimsCallRequest(request, target);
        } else if (request.Kind == GenericSimsCallRequestKind::Second) {
            if (target->TypeRecord)
                result = {0, target->StackObjectKey(), true, target->TypeRecord->Key};
            else
                result = {request.Temporary0, 0, false, std::nullopt};
        } else {
            result = {request.Temporary0, request.Temporary1, true, std::nullopt};
        }

        if (request.Kind == GenericSimsCallRequestKind::Second) {
            if (!result.Succeeded) {
                result.Temporary0 = request.Temporary0;
                result.Temporary1 = 0;
            } else {
                if (!result.TargetTypeRecordKey)
                    throw Base::InvalidOperationException(
                        "GenericSimsCall request kind 1 succeeded without a type-record key.");
                const int key = *result.TargetTypeRecordKey;
                auto* resultPerson = ObjectByTypeRecordKey(key);
                if (!resultPerson)
                    throw Base::InvalidOperationException(
                        "GenericSimsCall request kind 1 could not resolve type-record key " + std::to_string(key) +
                        ".");
                result.Temporary0 = 0;
                result.Temporary1 = resultPerson->StackObjectKey();
            }
        }

        if (result.Succeeded) GlobalPerson.ByteE0 = 1;
        GenericSimsCallRequests.TryComplete(request.Id, result.Temporary0, result.Temporary1,
                                            result.Succeeded ? GenericSimsCallRequestStatus::Succeeded
                                                             : GenericSimsCallRequestStatus::Failed);
    }

    GenericSimsCallRequests.AdvanceTick();
}

int SimulationWorld::TickSavedExecutionStacks(std::optional<int> tickCounter) {
    const int currentTick = tickCounter.value_or(Clock.Ticks);
    int scheduled = 0;
    const auto owners = WalkOrder;
    for (auto* owner : owners) {
        const auto* current = Objects.Find(owner->Id);
        if (!current || *current != owner || !SavedExecutionStacks.ContainsKey(owner->Id)) continue;

        bool completed = false;
        const auto failed = [&](const Base::Exception& error) {
            return Base::InvalidOperationException(
                "Saved object " + std::to_string(owner->Id) + ": " + error.what() + " (" +
                CurrentExecutionLocation().value_or("no current instruction") + ")");
        };
        try {
            completed = TreeRunner::RunRestoredObjectStack(*this, owner);
        } catch (const SimulationException& error) {
            throw failed(error);
        } catch (const Base::InvalidOperationException& error) {
            throw failed(error);
        } catch (const TreeRunException& error) {
            throw failed(error);
        }
        if (auto* scalingPerson = dynamic_cast<XPerson*>(owner)) UpdateAnimatorBodyScale(scalingPerson, currentTick);
        if (completed) FinishObjectSimulation(owner);
        if (auto* person = dynamic_cast<XPerson*>(owner); completed && person) {
            TickAvatarAnimations(person);
            ApplyPersonPostUpdate(person, currentTick);
        }
        scheduled++;
    }
    CommitPendingObjectRemovals();
    return scheduled;
}

void SimulationWorld::UpdateAnimatorBodyScale(XPerson* person, int simulationTick) {
    if (person->PersonTickGateWord8E != 0 || person->AnimatorScaleUpdateSuppressed || simulationTick % 10 != 0)
        return;
    const float scale = static_cast<float>((*person)[PersonData::ScalingSim]) / 100.0f;
    if (scale > 0.4f && scale < 10.0f) person->AnimatorBodyScale = scale;
}

void SimulationWorld::FinishObjectSimulation(XObject* item) {
    if ((*item)[ObjectData::LockoutCount] != 0) (*item)[ObjectData::LockoutCount]--;
    for (const auto& slot : item->RuntimeSlots)
        if (slot->Tick()) DisplayRefreshRequested = true;
}

void SimulationWorld::ApplyPersonPostUpdate(XPerson* person, int tickCounter) {
    if (person->MotiveDecayLastTickCounter + 60 <= tickCounter) {
        person->MotiveDecayLastTickCounter = tickCounter;
        if ((*person)[PersonData::MotivesStatic] == 0 && person->PersonTickGateWord8E == 0 &&
            PersonMotiveDecayTuning)
            PersonMotiveDecayTuning->Apply(person, Clock.Hour);
    }
    UpdatePersonRoomMotive(person);
    (*person)[PersonData::TickCounter] = static_cast<std::int16_t>((*person)[PersonData::TickCounter] + 1);
    person->ApplyMotiveChanges();
    ProcessPersonMoneyOverhead(person);
}

int SimulationWorld::AdvanceSimulationTick(bool advanceGameTime) {
    AdvanceClock(advanceGameTime, advanceGameTime);
    const int scheduled = TickSavedExecutionStacks(Clock.Ticks);
    UpdateGenericSimsCallRequests();
    RefreshPendingRoomGroups();
    return scheduled;
}

int SimulationWorld::AdvanceSimulationTick(const SimulationClockControl& control, std::int16_t clockState28,
                                           int clockTickCounter,
                                           const std::function<bool(XObject*, int)>& tickClockObject) {
    const auto ambientRandomState = RandomState;
    RandomState = ObjectManagerRandomState;
    SimulationClockManagerResult result;
    {
        struct Restore {
            SimulationWorld& World;
            std::uint32_t Ambient;
            ~Restore() {
                World.ObjectManagerRandomState = World.RandomState;
                World.RandomState = Ambient;
            }
        } restore{*this, ambientRandomState};
        result = ClockManager.Evaluate(control, clockState28, clockTickCounter, tickClockObject);
    }
    CommitPendingObjectRemovals();
    const bool passComplete = result == SimulationClockManagerResult::PassComplete;
    AdvanceClock(passComplete && !control.GlobalTimeHold(), passComplete);
    UpdateGenericSimsCallRequests();
    RefreshPendingRoomGroups();
    return ClockManager.ObjectCallbacksLastEvaluation;
}

void SimulationWorld::AdvanceClock(bool advanceGameTime, bool simulationTickCompleted) {
    const auto result = Clock.Tick(advanceGameTime, simulationTickCompleted);
    if (!simulationTickCompleted) return;

    if (advanceGameTime) {
        (*this)[SimulationGlobal::Hour] = static_cast<std::int16_t>(Clock.Hour);
        (*this)[SimulationGlobal::Minute] = static_cast<std::int16_t>(Clock.Minute);
        (*this)[SimulationGlobal::Second] = static_cast<std::int16_t>(Clock.Second);
        const bool phaseChanged = (*this)[SimulationGlobal::TimeOfDay] != Clock.TimeOfDay();
        (*this)[SimulationGlobal::TimeOfDay] = static_cast<std::int16_t>(Clock.TimeOfDay());
        if (phaseChanged && RoomManagerRecordsLoaded) {
            std::vector<std::uint16_t> roomIds;
            for (const auto& [roomId, room] : PersonRoomMotiveEntries) roomIds.push_back(roomId);
            for (const auto roomId : roomIds) RefreshRoomRecord(roomId);
        }
    }

    if (!result.DayChanged) {
        if (result.MinuteChanged && FanSeasons) FanSeasons->Update(*this);
        return;
    }

    const auto date = CurrentDate().value_or(SimulationDate::Initial());
    int day = date.Day + 1;
    int month = date.Month;
    int year = date.Year;
    if (day > 30) {
        day = 1;
        month++;
        if (month > 12) {
            month = 1;
            year++;
        }
    }
    if (year > std::numeric_limits<std::int16_t>::max())
        throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
    const SimulationDate nextDate{static_cast<std::int16_t>(year), static_cast<std::int16_t>(month),
                                  static_cast<std::int16_t>(day)};
    SetCurrentDate(nextDate);
    (*this)[SimulationGlobal::DaysRunning] =
        static_cast<std::int16_t>((*this)[SimulationGlobal::DaysRunning] + 1);
    if (nextDate.Month != date.Month) (*this)[SimulationGlobal::MaximumDayNumber] = 30;
    (*this)[SimulationGlobal::DayOfMonth] = nextDate.Day;
    (*this)[SimulationGlobal::Month] = nextDate.Month;
    (*this)[SimulationGlobal::Year] = nextDate.Year;
    std::vector<XObject*> items = WalkOrder;
    if (items.empty())
        for (const auto& [id, item] : Objects) items.push_back(item);
    for (auto* item : items) {
        RecomputeObjectAge(item, nextDate);
        DepreciateObjectForDay(item);
    }
    if (FamilyBudget) FamilyBudget->AdvanceBudgetDay();
    if (FanSeasons) FanSeasons->Update(*this);
}

void SimulationWorld::RefreshPendingRoomGroups() {
    if ((RoomManagerRefreshFlags & 1) != 0) RefreshDirtyRoomRecords(1);
    if ((RoomManagerRefreshFlags & 2) != 0) RefreshDirtyRoomRecords(2);
}

void SimulationWorld::CommitPendingObjectRemovals() {
    if (PendingRemovals.empty()) return;
    std::vector<std::int16_t> removals;
    for (const auto id : PendingRemovals)
        if (IndexOf(removals, id) < 0) removals.push_back(id);
    PendingRemovals.clear();
    for (const auto id : removals) KillObject(id);
}

}  // namespace SimsEngine::Simulation
