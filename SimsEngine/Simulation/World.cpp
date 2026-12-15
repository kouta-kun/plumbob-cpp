#include "SimsEngine/Simulation/SimulationWorld.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <unordered_set>

#include "SimsEngine/Formats/Behavior.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/LotObjects.hpp"
#include "SimsEngine/Formats/Neighbors.hpp"
#include "SimsEngine/Formats/ObjectDefinition.hpp"
#include "SimsEngine/Formats/ObjectTypeTable.hpp"
#include "SimsEngine/Formats/SimulationState.hpp"
#include "SimsEngine/Formats/TypeAttributes.hpp"
#include "SimsEngine/Simulation/AvatarInventory.hpp"
#include "SimsEngine/Simulation/FanRainwear.hpp"
#include "SimsEngine/Simulation/FanSeasons.hpp"
#include "SimsEngine/Simulation/SavedLotSerialization.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"
#include "SimsEngine/World/RoomMap.hpp"

namespace SimsEngine::Simulation {

std::int64_t SimulationWorld::s_uiMessageSequence = 0;

const std::vector<std::uint8_t> SimulationWorld::PersonRecordFieldsVersion10 = {
    2,  3,  4,  5,  6,  7,  9,  10, 11, 12, 16, 20, 15, 26, 17, 18, 46, 47, 48, 49, 50, 51, 52, 53,
    13, 14, 58, 60, 61, 56, 57, 63, 65, 67, 68, 69, 74, 54, 55, 75, 76, 80, 81, 82, 83, 84, 85, 86,
};

const std::array<int, 2> SimulationWorld::FanRainwearPersonRecordFields = {FanRainwear::CoatField,
                                                                           FanRainwear::UmbrellaField};

namespace {

const Formats::IffChunk& FirstChunk(const Formats::IffFile& file, std::string_view type, const char* missing) {
    const auto chunks = file.OfType(Formats::ResourceType::Parse(type));
    if (chunks.empty()) throw Base::InvalidDataException(file.Source() + missing);
    return *chunks.front();
}

// System.Text.Encoding.ASCII.GetString(body[8..12])
std::string ChunkTag(Base::ByteSpan body) {
    if (body.size() < 12) throw Base::ArgumentOutOfRangeException("Index was out of range.");
    std::string tag;
    for (std::size_t index = 8; index < 12; index++)
        tag += body[index] < 0x80 ? static_cast<char>(body[index]) : '?';
    return tag;
}

template <typename TDictionary>
std::vector<std::pair<int, std::shared_ptr<World::RoomMap>>> ByLevel(const TDictionary& maps) {
    std::vector<std::pair<int, std::shared_ptr<World::RoomMap>>> result;
    for (const auto& [level, map] : maps) result.emplace_back(level, map);
    std::ranges::stable_sort(result, {}, [](const auto& pair) { return pair.first; });
    return result;
}

bool IsInsideLotTile(int x, int y) {
    return x > 0 && y > 0 && x < LotGeometry::LotDimension - 1 && y < LotGeometry::LotDimension - 1;
}

}  // namespace

void SimulationWorld::RecordUiMessage(int message, const std::string& text) {
    const auto sequence = std::atomic_ref(s_uiMessageSequence).fetch_add(1) + 1;
    UiMessages.push_back({sequence, message, text});
    if (UiMessages.size() > 16) UiMessages.erase(UiMessages.begin());
}

void SimulationWorld::ReplaceSavedBudgetDays(const std::vector<Formats::BudgetDay>& days) {
    if (SavedSimulationState)
        SavedSimulationState =
            std::make_shared<const Formats::SimulationState>(SavedSimulationState->WithBudgetDays(days));
}

// SIMI chunk fields: fieldA0 = furnishings, fieldA4 = architecture.
void SimulationWorld::ReplaceSavedValuation(int fieldA0, int fieldA4) {
    if (SavedSimulationState)
        SavedSimulationState =
            std::make_shared<const Formats::SimulationState>(SavedSimulationState->WithValuation(fieldA0, fieldA4));
}

void SimulationWorld::LoadNeighborhoodData(const Formats::NeighborhoodData& data) {
    const auto variables = data.ToVariables();
    if (variables.size() > NeighborhoodData.size())
        throw Base::ArgumentException("Destination array was not long enough.");
    std::ranges::copy(variables, NeighborhoodData.begin());
    NeighborInventories = data.Inventories();
    for (const auto& [neighborId, inventory] : neighborInventories_) {
        while (!inventory->Entries().empty()) inventory->Adjust(0, -1);
        if (const auto* items = NeighborInventories.Find(neighborId)) {
            for (const auto& item : *items)
                inventory->Add(item.Type, static_cast<int>(item.GUID), static_cast<std::int16_t>(item.Count));
        }
    }
}

std::shared_ptr<AvatarInventory> SimulationWorld::NeighborInventory(std::int16_t neighborId) {
    if (const auto* found = neighborInventories_.Find(neighborId)) return *found;
    auto inventory = std::make_shared<AvatarInventory>();
    if (const auto* items = NeighborInventories.Find(neighborId)) {
        for (const auto& item : *items)
            inventory->Add(item.Type, static_cast<int>(item.GUID), static_cast<std::int16_t>(item.Count));
    }
    neighborInventories_.Set(neighborId, inventory);
    return inventory;
}

std::shared_ptr<std::vector<std::int16_t>> SimulationWorld::GetOrCreateTypeAttributes(std::uint32_t guid,
                                                                                       int minimumLength) {
    const auto requiredLength = static_cast<std::size_t>(std::max(0, minimumLength));
    if (const auto* found = SharedTypeAttributes.Find(guid)) {
        const auto existing = *found;
        if (existing->size() >= requiredLength) return existing;
        auto expanded = std::make_shared<std::vector<std::int16_t>>(*existing);
        expanded->resize(requiredLength);
        SharedTypeAttributes.Set(guid, expanded);
        for (auto* obj : WalkOrder)
            if (TypeAttributesGuid(obj) == guid) obj->TypeAttributes = expanded;
        return expanded;
    }

    auto created = std::make_shared<std::vector<std::int16_t>>(requiredLength);
    SharedTypeAttributes.Set(guid, created);
    return created;
}

std::uint32_t SimulationWorld::ObjectGuid(XObject* item) {
    if (item->TypeRecord && item->TypeRecord->Key != 0) return static_cast<std::uint32_t>(item->TypeRecord->Key);
    return static_cast<std::uint32_t>(
        static_cast<std::uint16_t>(item->Definition[static_cast<int>(Formats::ObjdField::Guid1)]) |
        (static_cast<std::uint32_t>(
             static_cast<std::uint16_t>(item->Definition[static_cast<int>(Formats::ObjdField::Guid2)]))
         << 16));
}

std::uint32_t SimulationWorld::TypeAttributesGuid(XObject* item) {
    const auto low = static_cast<std::uint16_t>(
        item->Definition[static_cast<int>(Formats::ObjdField::TypeAttributesGuid1)]);
    const auto high = static_cast<std::uint16_t>(
        item->Definition[static_cast<int>(Formats::ObjdField::TypeAttributesGuid2)]);
    const std::uint32_t proxy = low | (static_cast<std::uint32_t>(high) << 16);
    return proxy != 0 ? proxy : ObjectGuid(item);
}

// Must run before WriteSavedLotObjectsTo when saving so live state is preserved.
SimulationWorld::WrittenObjectManagerState SimulationWorld::WriteSavedObjectManagerStateTo(
    const Formats::IffFile& lot) {
    const auto source = SavedLotObjects;
    if (!source) throw Base::InvalidDataException(lot.Source() + ": the lot has no parsed ObjM state.");
    const auto& chunk = FirstChunk(lot, "ObjM", ": no ObjM chunk was found.");
    const auto memory = chunk.Data();
    const auto body = memory.Span();
    const bool swap = !body.empty() && body[0] != 0;
    const auto tag = ChunkTag(body);
    std::unordered_map<std::int16_t, Formats::ObjectState> overrides;
    std::vector<std::int16_t> written;
    for (const auto& saved : source->Objects()) {
        if (!saved.Decoded || !saved.Decoded->ManagerFlags) continue;
        auto* instance = ObjectById(saved.ObjectId);
        if (!instance || instance->ClockManagerIndex < 1 ||
            instance->ClockManagerIndex > static_cast<int>(ClockManager.Entries.size()))
            continue;
        const auto flags = static_cast<int>(ClockManager.Entries[instance->ClockManagerIndex - 1]->Flags);
        if (flags == *saved.Decoded->ManagerFlags) continue;
        auto state = *saved.Decoded;
        state.ManagerFlags = flags;
        overrides.insert_or_assign(saved.ObjectId, std::move(state));
        written.push_back(saved.ObjectId);
    }
    if (written.empty()) return {std::make_shared<Formats::IffFile>(lot), std::move(written)};
    const auto classOf = [this](std::int16_t typeIndex) {
        if (const auto* found = SavedObjectClasses.Find(typeIndex))
            return Formats::LotObjects::ClassInfo{found->Class, found->Placeholder};
        return Formats::LotObjects::ClassInfo{Formats::ObjectClass::Object, false};
    };
    auto reencoded = Formats::LotObjects::Write(*source, swap, tag, classOf, &overrides, nullptr, NewCharacterName);
    return {std::make_shared<Formats::IffFile>(
                lot.WithChunkDataResized(chunk.Type, chunk.Id, std::move(reencoded))),
            std::move(written)};
}

SimulationWorld::WrittenLotObjects SimulationWorld::WriteSavedLotObjectsTo(const Formats::IffFile& lot) {
    const auto source = SavedLotObjects;
    if (!source) throw Base::InvalidDataException(lot.Source() + ": the lot has no parsed ObjM state.");
    const auto& chunk = FirstChunk(lot, "ObjM", ": no ObjM chunk was found.");
    const auto memory = chunk.Data();
    const auto body = memory.Span();
    const bool swap = !body.empty() && body[0] != 0;
    const auto tag = ChunkTag(body);
    std::unordered_map<std::int16_t, Formats::ObjectState> overrides;
    const auto records = BuildLiveSavedObjectList(*source);
    for (const auto& saved : records) {
        if (!saved.Decoded) continue;
        const auto& state = *saved.Decoded;
        auto* live = ObjectById(saved.ObjectId);
        if (!live) continue;
        auto values = state.Values0x108;
        const auto bounds = live->FootprintBounds;
        values.at(0) = bounds.MinY;
        values.at(1) = bounds.MinX;
        values.at(2) = bounds.MaxY;
        values.at(3) = bounds.MaxX;
        values.at(4) = live->Position.X;
        values.at(5) = live->Position.Y;
        const auto flags = !state.ManagerFlags || live->ClockManagerIndex < 1 ||
                                   live->ClockManagerIndex > static_cast<int>(ClockManager.Entries.size())
                               ? state.ManagerFlags
                               : std::optional<int>(static_cast<int>(
                                     ClockManager.Entries[live->ClockManagerIndex - 1]->Flags));
        auto updated = state;
        if (auto* person = dynamic_cast<XPerson*>(live); person && updated.Person) {
            auto& personState = *updated.Person;
            const std::size_t personDataLength = source->Version() < 0x47 ? 0x50 : 0x100;
            if (person->SavedCharacter) personState.Character = *person->SavedCharacter;
            personState.Values0x78C = person->Motives;
            personState.Values0x7CC = person->SavedPersonValues7CC;
            personState.PersonData.assign(
                person->PersonData.begin(),
                person->PersonData.begin() +
                    static_cast<std::ptrdiff_t>(std::min(personDataLength, person->PersonData.size())));
            personState.Count0xAF0 = person->SavedPersonActionStorageCount;
            personState.First = (person->CurrentActionRecord ? person->CurrentActionRecord
                                                             : ActionQueueSlot::EmptyRecord())
                                    ->ToSaved();
            personState.Second = (person->PreviousActionRecord ? person->PreviousActionRecord
                                                               : ActionQueueSlot::EmptyRecord())
                                     ->ToSaved();
            personState.Actions = person->WriteActionQueue();
            personState.Objects.clear();
            for (const auto& r : person->SavedPersonObjectReferences)
                personState.Objects.push_back({r.Target ? r.Target->Id : r.SavedObjectKey, r.Value, r.Flag});
            personState.Values = person->WriteMotiveChanges();
        }
        const auto* savedClass = SavedObjectClasses.Find(saved.TypeIndex);
        const bool isPortal = savedClass && savedClass->Class == Formats::ObjectClass::Portal;
        if (live->SavedMultiTileState) updated.MultiTile = live->SavedMultiTileState;
        if (updated.MultiTile) {
            updated.MultiTile->LeadObject = live->MultiTileMasterId;
            if (isPortal && !updated.MultiTile->PortalValues) updated.MultiTile->PortalValues.emplace();
        }
        updated.Relationships = live->Relationships.WriteSavedEntries(state.Relationships);
        updated.Values0x108 = std::move(values);
        updated.Value0x110 = live->Position.Height;
        updated.Attributes = live->Attributes;
        updated.Temps = live->Temporaries;
        updated.Data = live->Data;
        updated.Values0x34 = live->DynamicSpriteFlags;
        updated.Slots = live->Slots;
        updated.Stack = live->SavedStack;
        updated.StackSize = live->SavedStackSize;
        updated.ManagerFlags = flags;
        overrides.insert_or_assign(saved.ObjectId, std::move(updated));
    }
    const auto classOf = [this](std::int16_t typeIndex) {
        if (const auto* found = SavedObjectClasses.Find(typeIndex))
            return Formats::LotObjects::ClassInfo{found->Class, found->Placeholder};
        return Formats::LotObjects::ClassInfo{Formats::ObjectClass::Object, false};
    };
    auto reencoded = Formats::LotObjects::Write(*source, swap, tag, classOf, &overrides, &records, NewCharacterName);
    auto updatedLot = std::make_shared<Formats::IffFile>(
        lot.WithChunkDataResized(chunk.Type, chunk.Id, std::move(reencoded)));
    const auto& typesChunk = FirstChunk(*updatedLot, "objt", ": no objt chunk was found.");
    const auto types = Formats::ObjectTypeTable::Read(*updatedLot, typesChunk);
    std::vector<Formats::ObjectTypeEntry> registered;
    for (const auto& [index, entry] : SavedObjectTypes) registered.push_back(entry);
    if (types.Entries() != registered) {
        const auto typesMemory = typesChunk.Data();
        const auto typesBody = typesMemory.Span();
        const auto typesTag = ChunkTag(typesBody);
        auto bytes = types.Write(typesBody[0] != 0, typesTag, &registered);
        updatedLot = std::make_shared<Formats::IffFile>(
            updatedLot->WithChunkDataResized(typesChunk.Type, typesChunk.Id, std::move(bytes)));
    }
    return {std::move(updatedLot), static_cast<int>(overrides.size())};
}

std::optional<Base::Bytes> SimulationWorld::WriteSavedSimulationStateChunk() {
    if (!SavedSimulationState) return std::nullopt;
    return SavedSimulationState->WriteChunkData(ObjectManagerRandomState, Globals);
}

std::shared_ptr<Formats::IffFile> SimulationWorld::WriteSavedSimulationStateTo(const Formats::IffFile& lot) {
    const auto& chunk = FirstChunk(lot, "SIMI", ": no SIMI chunk to save.");
    auto data = WriteSavedSimulationStateChunk();
    if (!data) throw Base::InvalidOperationException("This simulation world has no retained SIMI state.");
    if (data->size() == chunk.Data().Length())
        return std::make_shared<Formats::IffFile>(lot.WithChunkData(chunk.Type, chunk.Id, *data));
    return std::make_shared<Formats::IffFile>(lot.WithChunkDataResized(chunk.Type, chunk.Id, std::move(*data)));
}

Base::Bytes SimulationWorld::WriteSavedTypeAttributesChunk(int version, bool coded, bool swap) {
    Formats::TypeAttributes::Map entries;
    for (const auto& [guid, values] : SharedTypeAttributes) entries.Add(guid, *values);
    return Formats::TypeAttributes::Write(entries, version, coded, swap);
}

std::shared_ptr<Formats::IffFile> SimulationWorld::WriteSavedTypeAttributesTo(const Formats::IffFile& file,
                                                                              int version) {
    const auto type = Formats::ResourceType::Parse("TATT");
    const auto* existing = file.Find(type, 1);
    if (!existing) {
        const auto chunks = file.OfType(type);
        if (!chunks.empty()) existing = chunks.front();
    }
    const auto memory = existing ? existing->Data() : Base::ReadOnlyMemory();
    const auto body = memory.Span();
    const bool swap = !body.empty() && body[0] != 0;
    const bool coded = body.size() <= 12 || body[12] != 0;
    auto payload = WriteSavedTypeAttributesChunk(version, coded, swap);
    if (!existing) return std::make_shared<Formats::IffFile>(file);
    return std::make_shared<Formats::IffFile>(
        file.WithChunkDataResized(existing->Type, existing->Id, std::move(payload)));
}

Base::Bytes SimulationWorld::WriteSavedNeighborhoodDataChunk(int version, bool swap) {
    Formats::NeighborhoodData::InventoryMap merged;
    for (const auto& [neighborId, items] : NeighborInventories) merged.Set(neighborId, items);
    for (const auto& [neighborId, liveInventory] : neighborInventories_) {
        std::vector<Formats::NeighborhoodData::InventoryItem> items;
        for (const auto& entry : liveInventory->Entries()) {
            items.push_back({entry.Key1, static_cast<std::uint32_t>(entry.Key2),
                             static_cast<std::uint16_t>(entry.Count)});
        }
        merged.Set(neighborId, std::move(items));
    }
    return Formats::NeighborhoodData::Write(NeighborhoodData, merged, version, swap);
}

std::uint32_t SimulationWorld::NextRandom() {
    const auto previous = RandomState;
    RandomState = previous * 0x41c64e6du + 0x3039u;
    return static_cast<std::uint32_t>((static_cast<std::uint64_t>(previous) * 0x41c64e6du + 0x3039u) >> 16);
}

void SimulationWorld::RestoreActionSequence(int sequence) {
    actionQueueSequence_ = std::max(actionQueueSequence_, sequence);
}

void SimulationWorld::AddNoticeListener(const std::shared_ptr<SimulationNoticeListener>& listener) {
    if (!listener) throw Base::ArgumentNullException("listener");
    if (!NoticeListeners) {
        NoticeListeners = listener;
        return;
    }

    auto* tail = NoticeListeners.get();
    std::unordered_set<const SimulationNoticeListener*> visited;
    const auto visit = [&visited](const SimulationNoticeListener* node) {
        if (!visited.insert(node).second)
            throw Base::InvalidOperationException("The simulation notice-listener chain contains a cycle.");
    };
    while (tail->Next) {
        visit(tail);
        tail = tail->Next.get();
    }
    visit(tail);
    tail->Next = listener;
}

bool SimulationWorld::DispatchNotice(int message, int value) {
    bool handled = false;
    auto listener = NoticeListeners;
    while (listener) {
        const auto next = listener->Next;
        if (listener->Callback(message, value)) handled = true;
        listener = next;
    }
    // Room key 0xFFFB (-5) is the off-lot sentinel and has no room record.
    if (message == 0xf3 && value != -5 && value != 0xfffb) RefreshRoomRecord(static_cast<std::uint16_t>(value));
    return handled;
}

std::optional<SimulationDate> SimulationWorld::CurrentDate() const {
    if (!currentDateUsesGlobals_) return explicitCurrentDate_;
    return SimulationDate{(*this)[SimulationGlobal::Year], (*this)[SimulationGlobal::Month],
                          (*this)[SimulationGlobal::DayOfMonth]};
}

void SimulationWorld::SetCurrentDate(std::optional<SimulationDate> value) {
    explicitCurrentDate_ = value;
    currentDateUsesGlobals_ = false;
}

int SimulationWorld::TreeStepLimit() const {
    std::int64_t eligibleNeighbors = 0;
    for (const auto& neighbor : NeighborWalkOrder) {
        if (neighbor && neighbor->FriendEligibilityObjectFlagsB4 &&
            (*neighbor->FriendEligibilityObjectFlagsB4 & 0xC) == 4)
            eligibleNeighbors++;
    }
    const std::int64_t limit = 10'000 + static_cast<std::int64_t>(ClockManager.Entries.size()) * 15 +
                               eligibleNeighbors * eligibleNeighbors * 15;
    if (limit > std::numeric_limits<int>::max())
        throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
    return static_cast<int>(limit);
}

float SimulationWorld::RoomDaylightAtCurrentClockPhase() const {
    return World::RoomRuntimeScalarDefaults::DaylightForTimePhase(Clock.TimeOfDay(), RoomDaylightScalar);
}

namespace {

std::vector<int> Consume(Base::HashSet<int>& requested) {
    std::vector<int> levels;
    for (const auto level : requested) levels.push_back(level);
    std::ranges::sort(levels);
    requested.Clear();
    return levels;
}

}  // namespace

std::vector<int> SimulationWorld::ConsumePortalWallRefreshRequests() {
    return Consume(portalWallRefreshRequestedLevels_);
}

std::vector<int> SimulationWorld::ConsumePortalGeometryRefreshRequests() {
    return Consume(portalGeometryRefreshRequestedLevels_);
}

void SimulationWorld::MarkPortalGeometryRefreshRequested(int height) {
    if (height == 0) {
        for (int level = 1; level <= MaxIndexedLevel; level++) portalGeometryRefreshRequestedLevels_.Add(level);
    } else {
        portalGeometryRefreshRequestedLevels_.Add(height);
    }
}

void SimulationWorld::MarkPortalWallRefreshRequested(int height, int tileX, int tileY) {
    if (height == 0) {
        for (int level = 1; level <= MaxIndexedLevel; level++) portalWallRefreshRequestedLevels_.Add(level);
    } else {
        portalWallRefreshRequestedLevels_.Add(height);
    }
    const auto coordinate = MapPortalWallRefreshCoordinate(tileX, tileY, height);
    for (const auto& handler : PortalWallRefreshRequested) handler(coordinate);
}

PortalWallRefreshCoordinate SimulationWorld::MapPortalWallRefreshCoordinate(int tileX, int tileY, int height) {
    int first = tileY;
    int second = tileX;
    switch ((height - 1) & 3) {
        case 0: first = 63 - tileX; second = tileY; break;
        case 1: first = 63 - tileY; second = 63 - tileX; break;
        case 2: first = tileX; second = 63 - tileY; break;
        default: break;
    }
    return {static_cast<std::uint8_t>(first), static_cast<std::uint8_t>(second), static_cast<std::uint8_t>(height)};
}

void SimulationWorld::LoadRoomMaps(const RoomMaps& roomMaps) {
    LotRoomMaps.Clear();
    LotRoomLightMaps.Clear();
    PersonRoomMotiveEntries.Clear();

    int maxLevel = 2;
    constexpr auto gridSize = World::RoomLightCoordinateGrid::GridSize;
    for (const auto& [level, roomMap] : ByLevel(roomMaps)) {
        if (level > maxLevel) maxLevel = std::min(level, static_cast<int>(LotGeometry::MaxSupportedStories));
        LotRoomMaps.Add(level, roomMap);
        LotRoomLightMaps.Add(level, Base::Bytes(gridSize * gridSize));
        for (const auto roomId : roomMap->RoomIds) {
            PersonRoomMotiveEntry entry;
            entry.IsOutside = roomMap->IsOutside(roomId);
            entry.NeedsRefresh = true;
            entry.LightOverrideFlag75 = roomMap->LightControlFlag75(roomId) ? 1 : 0;
            PersonRoomMotiveEntries.Add(roomId, entry);
        }
    }

    MaxIndexedLevel = maxLevel;
    RoomManagerRecordsLoaded = true;
    ReconcileObjectTileIndexAfterMapLoad();
    ReconcileObjectRoomsAfterMapLoad();
    RefreshDirtyRoomRecords();
}

void SimulationWorld::ReconcileObjectRoomsAfterMapLoad() {
    for (auto* item : WalkOrder) {
        auto position = item->Position;
        if (position.Height == 0 && (position.X > 0 || position.Y > 0)) {
            position.Height = 1;
            item->Position = position;
        }

        std::int16_t roomId = -5;
        const int x = position.X >> 4;
        const int y = position.Y >> 4;
        if (IsInsideLotTile(x, y)) {
            const auto* roomMap = LotRoomMaps.Find(position.Height);
            if (roomMap && x < (*roomMap)->Width && y < (*roomMap)->Height) {
                const auto room = (*roomMap)->RoomAtPosition(position.X, position.Y);
                if (room != World::RoomMap::NoRoom) roomId = static_cast<std::int16_t>(room);
            }
        }

        item->SetRoomWord84(roomId);
        if (auto* person = dynamic_cast<XPerson*>(item))
            person->LastObservedRoomIdAFC = static_cast<std::uint16_t>(roomId);
    }
}

bool SimulationWorld::HasRoomRecord(std::int16_t roomId) {
    return RoomManagerRecordsLoaded && PersonRoomMotiveEntries.ContainsKey(static_cast<std::uint16_t>(roomId));
}

bool SimulationWorld::RoomIsOutside(std::int16_t roomId) {
    const auto* room = PersonRoomMotiveEntries.Find(static_cast<std::uint16_t>(roomId));
    return room && room->IsOutside;
}

RoomRefreshResult SimulationWorld::RefreshRoomRecord(std::uint16_t roomId) {
    if (!RoomManagerRecordsLoaded) return RoomRefreshResult::ManagerUnavailable;
    auto* room = PersonRoomMotiveEntries.Find(roomId);
    if (!room) return RoomRefreshResult::RoomNotFound;
    room->NeedsRefresh = true;
    const int groupIndex = (roomId & 0x7c00) >> 10;
    if (groupIndex >= 0 && groupIndex < 31) RoomManagerRefreshFlags |= 1u << groupIndex;
    return RoomRefreshResult::Refreshed;
}

int SimulationWorld::RefreshDirtyRoomRecords(int roomGroup) {
    if (!RoomManagerRecordsLoaded) return 0;
    if (roomGroup < 0 || roomGroup > LotGeometry::MaxSupportedStories + 2)
        throw Base::ArgumentOutOfRangeException("roomGroup");
    int refreshed = 0;
    for (const auto& [level, roomMap] : ByLevel(LotRoomMaps)) {
        for (const auto roomId : roomMap->RoomIds) {
            const auto* found = PersonRoomMotiveEntries.Find(roomId);
            if (!found || !found->NeedsRefresh) continue;
            auto room = *found;
            const int roomKeyGroup = (roomId & 0x7c00) >> 10;
            if (roomGroup != 0 && roomKeyGroup + 1 != roomGroup) continue;

            const auto previousDisplayedLight = DisplayedRoomLight(room);
            World::RoomRuntimeStatistics statistics;
            World::RoomLightGridCallbackContext lightGridContext;
            lightGridContext.Grid = RoomLightCandidates;
            lightGridContext.LightingScalar = RoomLightRadiusScalar;
            lightGridContext.LevelAt = [](XObject* item) -> int { return (*item)[ObjectData::LightSource]; };
            lightGridContext.RoomAt = [this](int first, int second, int candidateLevel) -> std::int16_t {
                const auto* candidate = LotRoomMaps.Find(candidateLevel);
                if (!candidate) return -5;
                const auto& map = **candidate;
                if (second >= 0 && first >= 0 && second < map.Width && first < map.Height &&
                    map.RoomAt(second, first) != World::RoomMap::NoRoom)
                    return static_cast<std::int16_t>(map.RoomAt(second, first));
                return -5;
            };
            lightGridContext.AdjacentRooms = [this](int first, int second, int candidateLevel)
                -> std::pair<std::optional<std::int16_t>, std::optional<std::int16_t>> {
                const auto* candidate = LotRoomMaps.Find(candidateLevel);
                if (!candidate) return {};
                const auto adjacent = (*candidate)->AdjacentRoomsAtTile(second, first);
                if (!adjacent) return {};
                const auto side = [](std::uint16_t value) -> std::optional<std::int16_t> {
                    if (value == World::RoomMap::NoRoom) return std::nullopt;
                    return static_cast<std::int16_t>(value);
                };
                return {side(adjacent->first), side(adjacent->second)};
            };
            lightGridContext.BridgeUnassignedRoomCells = true;

            for (const auto& [tileX, tileY] : roomMap->TilesInRoom(roomId)) {
                if (const auto input = roomMap->StatisticsInputAt(tileX, tileY))
                    statistics.Add(World::RoomTileStatistics::AccumulateKnown(*input, room.IsOutside));
                statistics.Add(World::RoomObjectStatistics::AccumulateTile(
                    *this, tileX, tileY, level, roomId, room.IsOutside,
                    [](XObject* item) { return IsInsideLotForRoomLightCallback(item); }, &lightGridContext));
            }

            room.LightingObjectCount140 = statistics.LightingObjects140;
            room.PersonObjectCount142 = statistics.PersonObjects142;
            room.HouseCategory4ObjectCount58 = statistics.Category4Objects2C;
            room.HouseCategory5To7ObjectCount5c = statistics.Category5To7Objects2E;
            const auto scoreInput = statistics.ToScoreInput(
                RoomDaylightAtCurrentClockPhase(), room.IsOutside, room.LightOverrideFlag75,
                room.LightsEnabledFlag73, World::RoomScoreTuning::DaylightCeiling);
            const auto result = RoomScoreTuning->Calculate(scoreInput);
            room.InteriorValue = result.RoomScore;
            room.LightLevel6c = result.Light;
            room.NeedsRefresh = false;
            PersonRoomMotiveEntries.Set(roomId, room);
            WriteRoomLightMap(*roomMap, roomId, result.TileLight);
            if (previousDisplayedLight != DisplayedRoomLight(room)) DispatchNotice(0xf1, roomId);
            refreshed++;
        }
    }

    // LINQ's Sum accumulates floats in a double.
    double outsideSum = 0;
    for (const auto& [roomId, room] : PersonRoomMotiveEntries)
        if (room.IsOutside) outsideSum += room.InteriorValue;
    const auto outsideScoreSum = static_cast<float>(outsideSum);
    const int phase = Clock.TimeOfDay();
    const float phaseBonus = phase == 1 || phase == 3 ? RoomScoreTuning->OutdoorDawnDuskBonus
                             : phase == 2             ? RoomScoreTuning->OutdoorNighttimeBonus
                                                      : RoomScoreTuning->OutdoorDaylightBonus;
    OutsidePersonRoomMotiveValue =
        std::clamp(outsideScoreSum / RoomScoreTuning->OutdoorObjectDivisor + phaseBonus, -100.0f, 100.0f);

    int totalIndoorTiles = 0;
    for (const auto& [level, roomMap] : LotRoomMaps) {
        for (const auto roomId : roomMap->RoomIds) {
            const auto* entry = PersonRoomMotiveEntries.Find(roomId);
            if (entry && !entry->IsOutside) totalIndoorTiles += roomMap->RoomHalfArea(roomId, entry->IsOutside);
        }
    }
    const auto indoorTilesWord = static_cast<std::int16_t>(std::clamp(totalIndoorTiles, -32768, 32767));
    (*this)[SimulationGlobal::IndoorTiles] = indoorTilesWord;
    GlobalObjectTableEffectWords.Set(0x1b, indoorTilesWord);

    if (roomGroup == 0)
        RoomManagerRefreshFlags = 0;
    else if (roomGroup > 0 && roomGroup <= 31)
        RoomManagerRefreshFlags &= ~(1u << (roomGroup - 1));
    return refreshed;
}

float SimulationWorld::DisplayedRoomLight(const PersonRoomMotiveEntry& room) {
    constexpr auto ceiling = World::RoomScoreTuning::DaylightCeiling;
    return room.LightOverrideFlag75 == 0 && (room.LightsEnabledFlag73 == 0 || room.LightingObjectCount140 != 0 ||
                                             room.PersonObjectCount142 < 1 || ceiling <= room.LightLevel6c)
               ? room.LightLevel6c
               : ceiling;
}

bool SimulationWorld::IsInsideLotForRoomLightCallback(XObject* item) {
    return IsInsideLotTile(item->Position.X >> 4, item->Position.Y >> 4);
}

void SimulationWorld::WriteRoomLightMap(const World::RoomMap& roomMap, std::uint16_t roomId, float light) {
    auto* grid = LotRoomLightMaps.Find(roomMap.Level);
    if (!grid) return;
    // MathF.Round: to even, which is the default rounding mode.
    const auto lightByte = static_cast<std::uint8_t>(static_cast<int>(std::nearbyint(light)));
    for (const auto& [x, y] : roomMap.TilesInRoom(roomId))
        grid->at(static_cast<std::size_t>(x * World::RoomLightCoordinateGrid::GridSize + y)) = lightByte;
}

void SimulationWorld::SetObjectPosition(XObject* item, ObjectPosition position) {
    std::set<XObject*> visited;
    SetObjectPosition(item, position, visited);
}

void SimulationWorld::SetObjectPosition(XObject* item, ObjectPosition position, std::set<XObject*>& visited) {
    if (!visited.insert(item).second) return;
    item->Position = position;
    auto* person = dynamic_cast<XPerson*>(item);
    if (person && !person->NativeRoute) {
        person->AnimatorRootX = static_cast<float>(position.X);
        person->AnimatorRootY = static_cast<float>(position.Y);
        person->AnimatorRootDirection = static_cast<float>((*person)[ObjectData::Direction]);
    }
    if (person && person->TypeRecord) {
        person->RefreshFootprintBounds();
    } else if (item->TypeRecord) {
        item->FootprintBounds = PlacementFootprintBounds(item, position);
        item->FootprintBoundsDirection = (*item)[ObjectData::Direction];
    }
    const auto previousRoom = item->RoomWord84();
    std::int16_t currentRoom = -5;
    const int x = position.X >> 4;
    const int y = position.Y >> 4;
    if (IsInsideLotTile(x, y)) {
        const auto* roomMap = LotRoomMaps.Find(position.Height);
        if (roomMap && x < (*roomMap)->Width && y < (*roomMap)->Height) {
            const auto room = (*roomMap)->RoomAtPosition(position.X, position.Y);
            if (room != World::RoomMap::NoRoom) currentRoom = static_cast<std::int16_t>(room);
        }
    }

    item->SetRoomWord84(currentRoom);
    if (previousRoom != currentRoom && person && FanSeasons)
        FanSeasons->PersonRoomChanged(*this, person, previousRoom, currentRoom);
    if (previousRoom != currentRoom && item->RoomChangeNoticeGateWord58 != 0) {
        DispatchNotice(0xf3, previousRoom);
        DispatchNotice(0xf3, currentRoom);
    }

    for (auto* related : EnumerateContainedSlotChildren(item)) SetObjectPosition(related, position, visited);
}

void SimulationWorld::SetLotOrientation(int orientation) {
    LotTransformParameter = LotGeometry::NormalizeOrientation(orientation);
    LotBounds = LotGeometry::TransformLotBounds(64, LotTransformParameter);
}

void SimulationWorld::SetPersistentNeighborPersonData(NeighborState& neighbor, PersonData field, std::int16_t value) {
    const auto index = static_cast<std::size_t>(field);
    if (neighbor.PersonData.at(index) == value) return;
    neighbor.PersonData[index] = value;
    if (neighbor.PersonRecordVersion == 0) neighbor.PersonRecordVersion = 10;
    PersistentPersonDataDirty = true;
    DirtyPersistentPersonNeighborIds.Add(neighbor.Id);
}

std::int16_t SimulationWorld::InitializeRelationshipZodiac(
    NeighborState& neighbor, bool hasName,
    const std::function<std::int16_t(const std::vector<std::int16_t>&)>& compute) {
    XPerson* person = nullptr;
    for (auto* item : WalkOrder) {
        auto* candidate = dynamic_cast<XPerson*>(item);
        if (!candidate || (*candidate)[PersonData::NeighborId] != neighbor.Id) continue;
        person = candidate;
        break;
    }
    auto& data = person ? person->PersonData : neighbor.PersonData;
    const auto index = static_cast<std::size_t>(PersonData::Zodiac);
    auto zodiac = data.at(index);
    if (hasName && zodiac == 0) {
        zodiac = compute(data);
        if (!person)
            SetPersistentNeighborPersonData(neighbor, PersonData::Zodiac, zodiac);
        else
            data[index] = zodiac;
    }
    return zodiac;
}

void SimulationWorld::ClearRemovedNeighbor(std::int16_t neighborId) {
    removedNeighbors_.Remove(neighborId);
    removedNeighborGuids_.Remove(neighborId);
    if (NotifyRemovedNeighborCleared) NotifyRemovedNeighborCleared(neighborId);
}

void SimulationWorld::ClearAllRemovedNeighbors() {
    removedNeighbors_.Clear();
    removedNeighborGuids_.Clear();
}

bool SimulationWorld::IsRemovedNeighborEntry(std::int16_t neighborId, std::uint32_t guid) {
    if (!removedNeighbors_.Contains(neighborId)) return false;
    const auto* deletedGuid = removedNeighborGuids_.Find(neighborId);
    if (!deletedGuid || *deletedGuid == 0 || guid == 0) return true;
    return guid == *deletedGuid;
}

void SimulationWorld::MarkRelationshipsChanged(NeighborState& source, NeighborState& target) {
    source.RelationshipsChangedFlag24 = true;
    target.RelationshipsChangedFlag24 = true;
    const auto sourceFamily = source.PersonData.at(static_cast<std::size_t>(PersonData::FamilyNumber));
    const auto targetFamily = target.PersonData.at(static_cast<std::size_t>(PersonData::FamilyNumber));
    if (sourceFamily != 0) DirtyRelationshipFamilies.Add(sourceFamily);
    if (targetFamily != 0) DirtyRelationshipFamilies.Add(targetFamily);
    DirtyRelationshipNeighbors.Add(source.Id);
    DirtyRelationshipPairs.Add({source.Id, target.Id});
    RelationshipModuleDirtyFlag12 = true;
}

std::shared_ptr<Formats::IffFile> SimulationWorld::WriteSavedNeighborRelationshipsTo(
    const Formats::IffFile& neighborhood) {
    const auto unchanged = [&neighborhood] { return std::make_shared<Formats::IffFile>(neighborhood); };
    if ((!RelationshipModuleDirtyFlag12 && !PersistentPersonDataDirty) || !SavedNeighbors ||
        !SavedNeighbors->IsComplete())
        return unchanged();
    const auto chunks = neighborhood.OfType(Formats::ResourceType::Parse("NBRS"));
    if (chunks.empty()) return unchanged();
    const auto& chunk = *chunks.front();

    std::unordered_set<std::int16_t> writtenIds;
    std::vector<Formats::Neighbor> entries;
    entries.reserve(SavedNeighbors->Entries().size());
    for (const auto& saved : SavedNeighbors->Entries()) {
        if (IsRemovedNeighborEntry(saved.NeighborId, saved.Guid)) continue;
        auto updated = saved;
        if (const auto* found = Neighbors.Find(saved.NeighborId)) {
            const auto& live = **found;
            if (PersistentPersonDataDirty) updated.Name = live.Name;
            if (RelationshipModuleDirtyFlag12) updated.Relationships = live.Relationships.Snapshot();
            if (PersistentPersonDataDirty && live.PersonRecordVersion > 0) {
                updated.RecordVersion = live.PersonRecordVersion;
                updated.PersonData = live.PersonData;
            }
        }
        writtenIds.insert(updated.NeighborId);
        entries.push_back(std::move(updated));
    }

    int updatedSlotCount = SavedNeighbors->SlotCount();
    std::unordered_set<int> existingSlots;
    for (const auto& entry : entries) existingSlots.insert(entry.Slot);
    for (std::size_t slotIndex = 0; slotIndex < NeighborWalkOrder.size(); slotIndex++) {
        const auto& live = NeighborWalkOrder[slotIndex];
        if (!live || IsRemovedNeighborEntry(live->Id, static_cast<std::uint32_t>(live->TypeRecordKey)) ||
            writtenIds.contains(live->Id))
            continue;
        if (live->PersonRecordVersion <= 0 && live->Relationships.Snapshot().Count() == 0) continue;

        int targetSlot = static_cast<int>(slotIndex);
        while (existingSlots.contains(targetSlot)) targetSlot++;
        existingSlots.insert(targetSlot);
        if (targetSlot + 1 > updatedSlotCount) updatedSlotCount = targetSlot + 1;

        const bool versioned = live->PersonRecordVersion > 0;
        Formats::Neighbor added;
        added.Slot = targetSlot;
        added.RecordVersion =
            versioned ? live->PersonRecordVersion : (SavedNeighbors->Version() > 0x48 ? 10 : 4);
        added.Name = live->Name;
        added.Field0x1C = 0;
        if (versioned) added.PersonData = live->PersonData;
        added.NeighborId = live->Id;
        added.Guid = static_cast<std::uint32_t>(live->TypeRecordKey);
        if (RelationshipModuleDirtyFlag12) added.Relationships = live->Relationships.Snapshot();
        added.StoredFormat = SavedNeighbors->Version() > 0x48 ? 10 : 0;
        added.PersonDataTrailingWord = 0;
        writtenIds.insert(added.NeighborId);
        entries.push_back(std::move(added));
    }

    const Formats::Neighbors rewritten(SavedNeighbors->Version(), updatedSlotCount, std::move(entries),
                                       SavedNeighbors->IsComplete(), SavedNeighbors->CompleteSlotPrefix());
    const auto memory = chunk.Data();
    const bool swap = memory.Span().front() != 0;
    return std::make_shared<Formats::IffFile>(
        neighborhood.WithChunkDataResized(chunk.Type, chunk.Id, rewritten.WriteChunkData(swap)));
}

bool SimulationWorld::IsCharacter(const NeighborState& neighbor) {
    return neighbor.FriendEligibilityObjectFlagsB4 && (*neighbor.FriendEligibilityObjectFlagsB4 & 0xC) == 4;
}

std::vector<std::int16_t> SimulationWorld::DeleteUnhousedCharacters(
    const std::function<bool(int)>& isFamilyMember) {
    std::vector<std::int16_t> deleted;
    while (true) {
        std::shared_ptr<NeighborState> found;
        for (const auto& neighbor : NeighborWalkOrder) {
            if (!neighbor || !IsCharacter(*neighbor) ||
                neighbor->PersonData.at(static_cast<std::size_t>(PersonData::FamilyNumber)) != 0 ||
                neighbor->PersonData.at(static_cast<std::size_t>(PersonData::LingeringHouseNumber)) != 0)
                continue;
            found = neighbor;
            break;
        }
        if (!found || !DeleteCharacter(found, isFamilyMember)) break;
        deleted.push_back(found->Id);
    }
    return deleted;
}

bool SimulationWorld::DeleteCharacter(const std::shared_ptr<NeighborState>& neighbor,
                                      const std::function<bool(int)>& isFamilyMember) {
    if (!neighbor) throw Base::ArgumentNullException("neighbor");
    // `neighbor` may refer into NeighborWalkOrder, which changes below.
    const auto character = neighbor;
    if (!IsCharacter(*character)) return false;
    while (true) {
        XObject* instance = nullptr;
        for (auto* item : WalkOrder) {
            if (!item->TypeRecord || item->TypeRecord->Key != character->TypeRecordKey) continue;
            instance = item;
            break;
        }
        if (!instance) break;
        KillObject(instance->Id);
    }
    if (isFamilyMember(character->TypeRecordKey)) return false;

    DispatchNotice(0xfb, character->Id);
    const auto inventory = NeighborInventory(character->Id);
    for (int type = 0; type <= 9; type++) inventory->RemoveAllOfType(type);
    RaiseNeighborInventoryChanged(character->Id, *inventory);
    if (const auto slot = std::ranges::find(NeighborWalkOrder, character); slot != NeighborWalkOrder.end())
        *slot = nullptr;
    for (const auto& other : NeighborWalkOrder)
        if (other) other->Relationships.RemoveTarget(character->Id);
    Neighbors.Remove(character->Id);
    removedNeighbors_.Add(character->Id);
    removedNeighborGuids_.Set(character->Id, static_cast<std::uint32_t>(character->TypeRecordKey));
    RelationshipModuleDirtyFlag12 = true;
    return true;
}

// BHAV variable scopes 0x20 and 0x26 index this 1-based roster independently of NeighborId.
std::shared_ptr<NeighborState> SimulationWorld::NeighborManagerEntry(std::int16_t oneBasedIndex) {
    if (oneBasedIndex < 1 || oneBasedIndex > static_cast<int>(NeighborWalkOrder.size())) return nullptr;
    return NeighborWalkOrder[static_cast<std::size_t>(oneBasedIndex) - 1];
}

std::optional<std::int16_t> SimulationWorld::WaitInstructionOpcode(XObject* stackObject) {
    const auto* stack = SavedExecutionStacks.Find(stackObject->Id);
    const auto* frame = stack ? (*stack)->Top() : nullptr;
    if (!frame || !frame->Tree) return std::nullopt;
    const auto& instructions = frame->Tree->Instructions();
    if (frame->Instruction < 0 || frame->Instruction >= static_cast<int>(instructions.size())) return std::nullopt;
    return static_cast<std::int16_t>(instructions[frame->Instruction].Opcode & 0x7fff);
}

void SimulationWorld::ClearWaitCounter(XObject* stackObject) {
    const auto* stack = SavedExecutionStacks.Find(stackObject->Id);
    auto* frame = stack ? (*stack)->Top() : nullptr;
    if (!frame || !frame->Tree) return;
    const auto& instructions = frame->Tree->Instructions();
    if (frame->Instruction < 0 || frame->Instruction >= static_cast<int>(instructions.size())) return;
    const auto& operand = instructions[frame->Instruction].Operand;
    const auto index = static_cast<std::int16_t>(operand[0] | operand[1] << 8);
    if (index >= 0 && index < static_cast<int>(frame->Parameters.size())) frame->Parameters[index] = 0;
}

void SimulationWorld::RemoveCreatedObjectGroup(XObject* item) {
    auto* root = item->MultiTileMasterId == 0 ? item : ObjectById(item->MultiTileMasterId);
    if (!root) root = item;
    std::vector<XObject*> members;
    std::unordered_set<std::int16_t> seen;
    for (auto* member = root; member && seen.insert(member->Id).second;) {
        members.push_back(member);
        member = member->MultiTileNextId == 0 ? nullptr : ObjectById(member->MultiTileNextId);
    }
    for (auto member = members.rbegin(); member != members.rend(); ++member) Remove((*member)->Id);
}

std::int16_t SimulationWorld::NextObjectId() {
    for (std::int16_t id = 1; id < std::numeric_limits<std::int16_t>::max(); id++)
        if (!Objects.ContainsKey(id)) return id;
    throw Base::InvalidOperationException("No free object id.");
}

bool SimulationWorld::TileHasObject(int tileX, int tileY, int level, std::optional<int> guidKey) {
    for (auto* item : WalkOrder) {
        if (item->Position.Height != level) continue;
        if ((item->Position.X >> 4) != tileX || (item->Position.Y >> 4) != tileY) continue;
        if (!guidKey || (item->TypeRecord && item->TypeRecord->Key == *guidKey)) return true;
    }
    return false;
}

std::int16_t SimulationWorld::RoomAtTile(int tileX, int tileY, int level) {
    std::int16_t room = 0;
    return TryGetRoomAtTile(tileX, tileY, level, room) ? room : std::int16_t{0};
}

bool SimulationWorld::TryGetRoomAtTile(int tileX, int tileY, int level, std::int16_t& room) {
    room = 0;
    const auto* map = LotRoomMaps.Find(level);
    if (!map || tileX < 0 || tileY < 0 || tileX >= (*map)->Width || tileY >= (*map)->Height) return false;
    const auto key = (*map)->RoomAt(tileX, tileY);
    if (key == World::RoomMap::NoRoom) return false;
    room = static_cast<std::int16_t>(key);
    return true;
}

bool SimulationWorld::TileHasRoomDividingDiagonal(int tileX, int tileY, int level) {
    const auto* map = LotRoomMaps.Find(level);
    return map && (*map)->HasRoomDividingDiagonal(tileX, tileY);
}

bool SimulationWorld::TileHasDiagonalWall(int tileX, int tileY, int level) {
    const auto* map = LotRoomMaps.Find(level);
    return map && (*map)->HasDiagonalWall(tileX, tileY);
}

bool SimulationWorld::CanPlaceCreatedObject(XObject* created, ObjectPosition at, XObject* relativeTo,
                                            TreeStack* checkStack) {
    return PassesCommonPlacementChecks(created, at, relativeTo != nullptr, checkStack,
                                       relativeTo ? relativeTo->ClockManagerIndex : std::int16_t{0}) &&
           PassesUpperFloorPlacementCheck(created, at);
}

}  // namespace SimsEngine::Simulation
