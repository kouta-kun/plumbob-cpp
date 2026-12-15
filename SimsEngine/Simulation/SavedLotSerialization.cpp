#include "SimsEngine/Simulation/SavedLotSerialization.hpp"

#include <algorithm>
#include <unordered_map>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Formats/LotObjects.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/TreeRunner.hpp"

namespace SimsEngine::Simulation {

namespace {

// ToDictionary: a new dictionary holding the entries in enumeration order.
template <typename TDictionary>
TDictionary ToDictionary(const TDictionary& source) {
    TDictionary result;
    for (const auto& [key, value] : source) result.Add(key, value);
    return result;
}

template <typename TDictionary>
void RestoreEntry(TDictionary& current, const TDictionary& original, std::int16_t index) {
    if (const auto* value = original.Find(index))
        current.Set(index, *value);
    else
        current.Remove(index);
}

// Brings the object's saved stack up to date with its running one.
void SyncSavedStack(SimulationWorld& world, XObject* live) {
    if (const auto* found = world.SavedExecutionStacks.Find(live->Id)) {
        const auto activeStack = *found;
        if (!activeStack->Frames.empty()) {
            TreeRunner::SaveFrames(live, *activeStack);
        } else {
            world.SavedExecutionStacks.Remove(live->Id);
            live->SavedStack.clear();
            live->SavedStackSize = 0;
        }
    } else {
        live->SavedStack.clear();
        live->SavedStackSize = 0;
    }
}

}  // namespace

std::unique_ptr<SavedObjectTypeRegistrationScope> SimulationWorld::BeginSavedObjectTypeRegistrationScope() {
    auto types = ToDictionary(SavedObjectTypes);
    auto classes = ToDictionary(SavedObjectClasses);
    auto typeGuids = ToDictionary(CodeOwnerTypeGuids);
    auto scopes = ToDictionary(CodeOwnerScopes);
    return std::make_unique<SavedObjectTypeRegistrationScope>(*this, std::move(types), std::move(classes),
                                                              std::move(typeGuids), std::move(scopes));
}

void SimulationWorld::RollbackSavedObjectTypeRegistrations(SavedObjectTypeRegistrationScope& scope) {
    std::vector<std::pair<std::int16_t, Formats::ObjectTypeEntry>> additions;
    for (const auto& pair : SavedObjectTypes)
        if (!scope.Types.ContainsKey(pair.first)) additions.push_back(pair);
    auto classes = ToDictionary(SavedObjectClasses);
    for (const auto& [index, entry] : additions) {
        const int key = static_cast<int>(entry.Guid);
        const auto hasGuid = [key](const XObject* item) { return item->TypeRecord && item->TypeRecord->Key == key; };
        bool used = std::any_of(WalkOrder.begin(), WalkOrder.end(), hasGuid);
        if (!used) {
            for (const auto& [id, item] : LoadedObjectInstances) {
                if (hasGuid(item)) {
                    used = true;
                    break;
                }
            }
        }
        if (!used && SavedLotObjects) {
            for (const auto& item : SavedLotObjects->Objects()) {
                if (item.TypeIndex == index) {
                    used = true;
                    break;
                }
            }
        }
        if (used) continue;
        SavedObjectTypes.Remove(index);
        RestoreEntry(classes, scope.Classes, index);
        RestoreEntry(CodeOwnerTypeGuids, scope.TypeGuids, index);
        RestoreEntry(CodeOwnerScopes, scope.Scopes, index);
    }
    SavedObjectClasses = std::move(classes);
}

std::int16_t SimulationWorld::RegisterSavedObjectType(const Formats::ObjectTypeEntry& definition,
                                                      Formats::ObjectClass objectClass, const TablePointer& scope) {
    for (const auto& [key, entry] : SavedObjectTypes)
        if (entry.Guid == definition.Guid) return entry.TypeIndex;
    int next = 1;
    while (next <= INT16_MAX && SavedObjectTypes.ContainsKey(static_cast<std::int16_t>(next))) next++;
    if (next > INT16_MAX) throw Base::InvalidDataException("The saved object type table is full.");
    const auto index = static_cast<std::int16_t>(next);
    Formats::ObjectTypeEntry added = definition;
    added.TypeIndex = index;
    const std::uint32_t guid = added.Guid;
    SavedObjectTypes.Add(index, std::move(added));
    auto classes = ToDictionary(SavedObjectClasses);
    classes.Set(index, SavedObjectClass{objectClass, Formats::LotObjects::IsPlaceholder(guid)});
    SavedObjectClasses = std::move(classes);
    CodeOwnerTypeGuids.Set(index, guid);
    CodeOwnerScopes.Set(index, scope);
    return index;
}

std::vector<Formats::LotObject> SimulationWorld::BuildLiveSavedObjectList(const Formats::LotObjects& source) {
    std::unordered_map<std::int16_t, const Formats::LotObject*> originals;
    originals.reserve(source.Objects().size());
    for (const auto& item : source.Objects()) originals.try_emplace(item.ObjectId, &item);
    std::vector<Formats::LotObject> result;
    for (XObject* live : WalkOrder) {
        SyncSavedStack(*this, live);
        const auto guid = static_cast<std::uint32_t>(live->TypeRecord ? live->TypeRecord->Key : 0);
        const auto found = originals.find(live->Id);
        // As in the C#, `original` is used below even when the other two tests fail.
        const Formats::LotObject* original = found == originals.end() ? nullptr : found->second;
        std::int16_t typeIndex = 0;
        if (original != nullptr && LoadedObjectInstances.GetValueOrDefault(live->Id) == live &&
            SavedObjectTypes.At(original->TypeIndex).Guid == guid) {
            typeIndex = original->TypeIndex;
        } else {
            const Formats::ObjectTypeEntry* type = nullptr;
            for (const auto& [key, entry] : SavedObjectTypes) {
                if (entry.Guid == guid) {
                    type = &entry;
                    break;
                }
            }
            if (type == nullptr)
                throw Base::InvalidDataException("Object " + std::to_string(live->Id) + ": no registered saved type.");
            typeIndex = type->TypeIndex;
        }
        const Formats::ObjectState* baseState =
            original != nullptr && original->Decoded ? &*original->Decoded : nullptr;
        auto state = BuildLiveObjectState(live, typeIndex, source.Version(), baseState);
        Formats::LotObject item;
        item.ObjectId = live->Id;
        item.TypeIndex = typeIndex;
        if (original != nullptr) item.State = original->StateBytes;
        item.StateOffset = original != nullptr ? original->StateOffset : 0;
        item.Decoded = std::move(state);
        result.push_back(std::move(item));
    }
    for (std::size_t index = 0; index < source.Objects().size(); index++) {
        const auto& saved = source.Objects()[index];
        if (ObjectById(saved.ObjectId) == nullptr && !SavedObjectClasses.ContainsKey(saved.TypeIndex))
            result.insert(result.begin() + static_cast<std::ptrdiff_t>(std::min(index, result.size())), saved);
    }
    return result;
}

Formats::ObjectState SimulationWorld::BuildLiveObjectState(XObject* live, std::int16_t typeIndex, int version,
                                                           const Formats::ObjectState* baseState) {
    const auto [objectClass, placeholder] = SavedObjectClasses.At(typeIndex);
    std::optional<Formats::PersonState> personState;
    if (auto* person = dynamic_cast<XPerson*>(live)) {
        const Formats::PersonCharacter* character = nullptr;
        if (person->SavedCharacter)
            character = &*person->SavedCharacter;
        else if (baseState != nullptr && baseState->Person)
            character = &baseState->Person->Character;
        if (character == nullptr)
            throw Base::InvalidDataException("Created person " + std::to_string(live->Id) +
                                             " has no initialized character to save.");
        const std::size_t personDataLength = version < 0x47 ? 0x50 : 0x100;
        std::vector<std::int16_t> personData(personDataLength);
        std::copy_n(person->PersonData.begin(), std::min(person->PersonData.size(), personDataLength),
                    personData.begin());
        const auto first =
            (person->CurrentActionRecord ? person->CurrentActionRecord : ActionQueueSlot::EmptyRecord())->ToSaved();
        const auto second =
            (person->PreviousActionRecord ? person->PreviousActionRecord : ActionQueueSlot::EmptyRecord())->ToSaved();
        auto actions = person->WriteActionQueue();
        std::vector<Formats::PersonObjectEntry> objects;
        objects.reserve(person->SavedPersonObjectReferences.size());
        for (const auto& r : person->SavedPersonObjectReferences)
            objects.push_back({r.Target != nullptr ? r.Target->Id : r.SavedObjectKey, r.Value, r.Flag});
        auto values = person->WriteMotiveChanges();
        personState = Formats::PersonState{*character,
                                           person->Motives,
                                           person->SavedPersonValues7CC,
                                           std::move(personData),
                                           person->SavedPersonActionStorageCount,
                                           first,
                                           second,
                                           std::move(actions),
                                           std::move(objects),
                                           std::move(values)};
    }

    std::optional<Formats::MultiTileState> multiTile;
    if (objectClass == Formats::ObjectClass::MultiTileObject || objectClass == Formats::ObjectClass::Portal) {
        if (live->SavedMultiTileState) {
            multiTile = live->SavedMultiTileState;
        } else if (baseState != nullptr && baseState->MultiTile) {
            multiTile = baseState->MultiTile;
        } else {
            std::optional<int> value0x1A8;
            if (version > 0x39) value0x1A8 = 0;
            std::optional<std::vector<float>> portalValues;
            if (objectClass == Formats::ObjectClass::Portal) portalValues.emplace();
            multiTile = Formats::MultiTileState{0, 0, value0x1A8, 0, 0, 0, live->MultiTileMasterId, portalValues};
        }
    }
    if (multiTile) {
        multiTile->LeadObject = live->MultiTileMasterId;
        if (objectClass == Formats::ObjectClass::Portal && !multiTile->PortalValues) multiTile->PortalValues.emplace();
    }

    std::vector<std::int32_t> values0x108(6);
    values0x108[0] = live->FootprintBounds.MinY;
    values0x108[1] = live->FootprintBounds.MinX;
    values0x108[2] = live->FootprintBounds.MaxY;
    values0x108[3] = live->FootprintBounds.MaxX;
    values0x108[4] = live->Position.X;
    values0x108[5] = live->Position.Y;

    std::optional<int> managerFlags;
    if (!(placeholder || version <= 0x35)) {
        if (live->ClockManagerIndex >= 1 &&
            live->ClockManagerIndex <= static_cast<int>(ClockManager.Entries.size())) {
            managerFlags = static_cast<int>(ClockManager.Entries[live->ClockManagerIndex - 1]->Flags);
        } else {
            managerFlags = baseState != nullptr ? baseState->ManagerFlags.value_or(0) : 0;
        }
    }

    std::optional<int> value0x114;
    if (version == 0x37) value0x114 = static_cast<int>(live->Flags);
    auto relationships = live->Relationships.WriteSavedEntries(
        baseState != nullptr ? baseState->Relationships : std::vector<std::optional<Formats::ObjectRelationship>>{});

    return Formats::ObjectState{std::move(values0x108),
                                live->Position.Height,
                                value0x114,
                                live->Attributes,
                                live->Temporaries,
                                live->Data,
                                live->SavedStackSize,
                                live->SavedStack,
                                std::move(relationships),
                                live->Slots,
                                live->DynamicSpriteFlags,
                                managerFlags,
                                std::move(personState),
                                std::move(multiTile)};
}

Formats::LotObject SimulationWorld::FreshSavedObject(XObject* live, const Formats::ObjectTypeEntry& type,
                                                     int version) {
    SyncSavedStack(*this, live);
    auto state = BuildLiveObjectState(live, type.TypeIndex, version, nullptr);
    Formats::LotObject item;
    item.ObjectId = live->Id;
    item.TypeIndex = type.TypeIndex;
    item.StateOffset = 0;
    item.Decoded = std::move(state);
    return item;
}

SavedObjectTypeRegistrationScope::SavedObjectTypeRegistrationScope(SimulationWorld& world, TypeMap types,
                                                                   ClassMap classes, GuidMap typeGuids, ScopeMap scopes)
    : Types(std::move(types)),
      Classes(std::move(classes)),
      TypeGuids(std::move(typeGuids)),
      Scopes(std::move(scopes)),
      world_(&world) {}

void SavedObjectTypeRegistrationScope::Commit() {
    // ObjectDisposedException derives from InvalidOperationException.
    if (disposed_) throw Base::InvalidOperationException("Cannot access a disposed object.");
    committed_ = true;
}

void SavedObjectTypeRegistrationScope::Dispose() {
    if (disposed_) return;
    disposed_ = true;
    if (!committed_) world_->RollbackSavedObjectTypeRegistrations(*this);
}

}  // namespace SimsEngine::Simulation
