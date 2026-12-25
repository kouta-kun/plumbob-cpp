#include "SimsSimulation/SimulationServer.hpp"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <random>
#include <set>

#include "Base/Base64.hpp"
#include "Base/BinaryPrimitives.hpp"
#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/Path.hpp"
#include "Base/Sha256.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Formats/Neighbors.hpp"
#include "SimsEngine/Formats/ResourceReader.hpp"
#include "SimsEngine/Simulation/InteractionScopeTable.hpp"
#include "SimsEngine/Simulation/RoutePersistence.hpp"
#include "SimsEngine/Simulation/WardrobeSuitService.hpp"
#include "SimsEngine/World/LotFloors.hpp"
#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/World/LotWalls.hpp"
#include "SimsSimulation/HouseholdAppearance.hpp"
#include "SimsSimulation/HouseholdAppearancePreview.hpp"
#include "SimsSimulation/Neighborhoods.hpp"
#include "SimsSimulation/ServerRequest.hpp"
#include "SimsSimulation/SimPortrait.hpp"
#include "SimsSimulation/TravelFilter.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Formats;
using namespace SimsEngine::Simulation;
using SimsEngine::World::LotFloors;
using SimsEngine::World::LotPool;
using SimsEngine::World::LotTiles;
using SimsEngine::World::LotWalls;
using Base::Json;
namespace Path = Base::Path;

namespace {

std::string HousePath(const std::string& userData, int house) {
    char name[32];
    std::snprintf(name, sizeof name, "House%02d.iff", house);
    return Path::Combine(Path::Combine(userData, "Houses"), name);
}

std::string CharacterFileName(int number) {
    char name[32];
    std::snprintf(name, sizeof name, "User%05d.iff", number);
    return name;
}

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
    return text;
}

std::string Trim(const std::string& text) {
    const auto first = text.find_first_not_of(" \t\r\n\f\v");
    if (first == std::string::npos) return "";
    return text.substr(first, text.find_last_not_of(" \t\r\n\f\v") - first + 1);
}

std::vector<XPerson*> People(const std::vector<XObject*>& walkOrder) {
    std::vector<XPerson*> people;
    for (auto* item : walkOrder)
        if (auto* person = dynamic_cast<XPerson*>(item)) people.push_back(person);
    return people;
}

int TypeKey(const XObject& item) { return item.TypeRecord ? item.TypeRecord->Key : 0; }

XPerson* FindPersonByKey(const std::vector<XObject*>& walkOrder, int key) {
    for (auto* person : People(walkOrder))
        if (person->TypeRecord && person->TypeRecord->Key == key) return person;
    return nullptr;
}

template <typename T, typename V>
bool Contains(const T& items, const V& value) {
    return std::find(items.begin(), items.end(), value) != items.end();
}

// Utf8JsonElement.TryGetInt32 on a property that may be absent.
std::optional<int> OptionalInt(const Json& request, const char* name) {
    const auto* value = request.Find(name);
    if (value == nullptr) return std::nullopt;
    if (!value->IsNumber()) throw Base::InvalidOperationException("The requested operation requires an element of type 'Number'.");
    return value->TryInt32();
}

std::optional<std::string> StringMember(const Json& object, const char* name) {
    const auto* value = object.Find(name);
    return value != nullptr && value->IsString() ? std::optional<std::string>(value->GetString()) : std::nullopt;
}

void Append(Base::Bytes& out, const Base::Bytes& data) { out.insert(out.end(), data.begin(), data.end()); }
void Append16(Base::Bytes& out, std::int16_t value) {
    out.push_back(static_cast<std::uint8_t>(value));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
}
void AppendString(Base::Bytes& out, const std::string& text, std::uint8_t language) {
    Append(out, ResourceReader::EncodingForLanguage(language).GetBytes(text));
    out.push_back(0);
}

struct Member {
    std::string Name, Bio, Code, Skin;
    bool Child = false;
    bool Female = false;
    std::optional<std::string> HeadChoice, BodyChoice;
    std::optional<std::int16_t> Zodiac;
    std::vector<std::int16_t> Personality;
};

Member ReadMember(const Json& m) {
    if (!m.IsObject()) throw Base::InvalidOperationException("The requested operation requires an element of type 'Object'.");
    const auto text = [&](const char* name, const char* fallback) {
        const auto* value = m.Find(name);
        if (value == nullptr) return std::string(fallback);
        return value->IsNull() ? std::string(fallback) : value->GetString();
    };
    Member member;
    member.Name = text("name", "");
    if (Trim(member.Name).empty()) throw Base::ArgumentException("Member name cannot be empty.");
    member.Bio = text("bio", "");
    member.Code = text("code", "");
    member.Skin = text("skin", "lgt");
    member.HeadChoice = StringMember(m, "headChoice") ? StringMember(m, "headChoice") : StringMember(m, "head");
    member.BodyChoice = StringMember(m, "bodyChoice") ? StringMember(m, "bodyChoice") : StringMember(m, "body");
    if (const auto* zodiac = m.Find("zodiac"); zodiac != nullptr && zodiac->IsNumber()) member.Zodiac = zodiac->TryInt16();
    const auto* child = m.Find("child");
    const auto code = Lower(member.Code);
    member.Child = (child != nullptr && child->kind() == Json::Kind::True) || (code.size() >= 2 && code[1] == 'c') ||
                   code.starts_with("child") || Lower(StringMember(m, "age").value_or("")) == "child";
    const auto gender = StringMember(m, "gender");
    member.Female = (!code.empty() && code[0] == 'f') ||
                    (code.empty() && gender && !gender->empty() && Lower(*gender)[0] == 'f');
    if (const auto* personality = m.Find("personality"); personality != nullptr && personality->IsArray()) {
        for (const auto& value : personality->Items()) {
            const auto number = Request::Int32(value);
            if (number < INT16_MIN || number > INT16_MAX) throw Base::OverflowException("Value was either too large or too small for an Int16.");
            member.Personality.push_back(static_cast<std::int16_t>(number));
        }
    } else {
        member.Personality = {500, 500, 500, 500, 500};
    }
    return member;
}

}  // namespace

std::string SimulationServer::ReloadAfterHouseholdCreation(std::uint16_t familyChunkId, int spawnCenterX,
                                                           int spawnCenterY) {
    const auto autonomyForced = world != nullptr ? world->AutonomyForced().value_or(true) : true;
    RemoveTileCursor();
    ResetAppearanceTransitions();
    if (audio) audio->Reset();

    const auto userData = Neighborhoods::UserData(profile);
    if (registry) registry = registry->WithRefreshedPeople(Path::Combine(userData, "Characters"));
    const auto lotPath = HousePath(userData, house);
    WorldBootstrap::Options options;
    options.Language = language;
    options.IsPaused = [] { return true; };
    options.LotKey = house;
    options.AutonomyForced = autonomyForced;
    options.ActiveFamilyChunkId = familyChunkId;
    options.ExistingRegistry = registry;
    auto setup = std::make_unique<WorldBootstrap>(WorldBootstrap::Load(game, lotPath, options));
    lot = setup->Lot;
    ClearBuildHistory();
    neighborhoodPath = setup->NeighborhoodPath;
    neighborhood = setup->Neighborhood;
    activeFamilyChunkId = setup->ActiveFamilyChunkId;
    AdoptSetup(std::move(setup));
    (*world)[SimulationGlobal::SimlessBuildMode] = 0;
    ResetLotValuationBaseline();
    (*world)[SimulationGlobal::FreeWill] = static_cast<std::int16_t>(autonomyForced ? 1 : 0);
    InitializeFameCallbackTarget(*world);
    HydrateTypeAttributesFromNeighborhood(*world, lot, neighborhood);
    simulationError.reset();
    viewerMode = 0;
    viewLevel = 1;
    editingView = false;
    doorWindowBuildToolActive = false;
    wallpaperBuildToolActive = false;
    tileCursor = nullptr;
    if (viewerScale != 0) (*world)[SimulationGlobal::ZoomLevelSML] = viewerScale;
    (*world)[SimulationGlobal::Mode] = viewerMode;
    ClampAwayLotEditingState();
    if (registry && !world->UiTextFile) world->UiTextFile = registry->UiText();
    AttachNoticeListener(*world);
    AttachTutorialFlash(*world);
    if (traceActions) world->CaptureExecutionTrace = true;
    selectedSim = DefaultSelectedSimId();
    SyncSelectedSimFlags(*world, selectedSim);
    std::optional<Family> family;
    if (neighborhood) {
        if (const auto* chunk = neighborhood->Find(ResourceType::Parse("FAMI"), familyChunkId))
            family = Family::Read(*neighborhood, *chunk);
    }
    auto memberInstantiation = EnsureSelectedHouseholdMember(family ? &*family : nullptr, spawnCenterX, spawnCenterY);
    AttachAutonomyHost(*world, house);
    autoSpeedSaved = -1;
    SetSimulationSpeed(0);
    lastRunningSpeed = 1;
    dialogResumeSpeed = HasBlockingDialog(world) ? 1 : 0;
    if (audio && audio->Enabled()) audio->PlayLotAmbience(house);
    InitializeViewLevelFromSelectedSim();
    Export();
    Write(Json::Object({{"type", "state"}, {"state", State()}}));
    return memberInstantiation;
}

std::string SimulationServer::EnsureSelectedHouseholdMember(const Family* family, int centerX, int centerY) {
    if (world == nullptr || family == nullptr) return "no-active-family";
    if (family->Members().empty()) return "empty-family";
    const auto* budget = dynamic_cast<FamilyBudget*>(world->FamilyBudget);
    std::vector<std::uint32_t> targets;
    if (budget != nullptr && budget->RestrictedActivePersonKeys() && !budget->RestrictedActivePersonKeys()->empty()) {
        for (const auto key : *budget->RestrictedActivePersonKeys()) targets.push_back(static_cast<std::uint32_t>(key));
    } else {
        targets = family->Members();
    }
    std::int16_t firstId = 0;
    std::optional<std::string> status;
    const auto note = [&](const char* text) {
        if (!status) status = text;
    };
    for (const auto guid : targets) {
        if (guid == 0) continue;
        if (const auto* existing = FindPersonByKey(world->WalkOrder, static_cast<int>(guid))) {
            if (firstId == 0) firstId = existing->Id;
            note("already-present");
            continue;
        }
        auto* person = world->ObjectFactory ? dynamic_cast<XPerson*>(world->ObjectFactory(static_cast<int>(guid))) : nullptr;
        if (person == nullptr) {
            note("character-factory-failed");
            continue;
        }
        world->Add(person);
        world->InitializeCreatedObject(person);
        world->InitializeCreatedPerson(person);
        ObjectPosition position;
        if (!world->FindGoodLocation(person, centerX, centerY, position)) {
            world->Remove(person->Id);
            note("location-search-failed");
            continue;
        }
        world->PlaceCreatedObject(person, position);
        if (firstId == 0) {
            firstId = person->Id;
            status = "placed:" + std::to_string(firstId) + "@" + std::to_string(position.X) + "," +
                     std::to_string(position.Y) + "," + std::to_string(position.Height);
        }
    }
    world->RefreshNeighborInteractionManager();
    if (firstId != 0) {
        selectedSim = firstId;
        SyncSelectedSimFlags(*world, selectedSim);
    }
    return status.value_or("empty-family");
}

void SimulationServer::SyncSelectedSimFlags(World& target, std::int16_t simId) {
    target[SimulationGlobal::SelectedPersonID] = simId;
    for (auto* candidate : People(target.WalkOrder))
        candidate->Flags = candidate->Id == simId ? (candidate->Flags | 2u) : (candidate->Flags & ~2u);
}

void SimulationServer::RemoveTileCursor() {
    if (tileCursor != nullptr && world != nullptr && world->ObjectById(tileCursor->Id) != nullptr)
        world->Remove(tileCursor->Id);
    tileCursor = nullptr;
}

Json SimulationServer::PlacementTiles(XObject* item, const std::vector<XObject*>* group, ObjectPosition destination) {
    const std::vector<XObject*> single{item};
    const auto& members = group != nullptr ? *group : single;
    const auto rootState = item->SavedMultiTileState;
    const int rootOffsetX = (rootState ? rootState->Value0x1A0 : 0) << 4;
    const int rootOffsetY = (rootState ? rootState->Value0x1A4 : 0) << 4;
    const int rootOffsetLevel = rootState ? rootState->Value0x1A8.value_or(0) : 0;
    auto tiles = Json::Array();
    for (const auto* member : members) {
        const auto& state = member->SavedMultiTileState;
        const int memberX = (destination.X - rootOffsetX + ((state ? state->Value0x1A0 : 0) << 4)) >> 4;
        const int memberY = (destination.Y - rootOffsetY + ((state ? state->Value0x1A4 : 0) << 4)) >> 4;
        const int memberLevel =
            LotGeometry::OffsetLevel(destination.Height, (state ? state->Value0x1A8.value_or(0) : 0) - rootOffsetLevel);
        tiles.Add(Json::Object({{"x", memberX}, {"y", memberY}, {"level", memberLevel}}));
    }
    return tiles;
}

void SimulationServer::PositionPreviewMembers(World& current, XObject* root, const std::vector<XObject*>& members,
                                              ObjectPosition destination, XObject* referenceObject, int referenceSlot) {
    if (referenceObject != nullptr && referenceSlot >= 0 && members.size() == 1) {
        if (referenceSlot + 1 > INT16_MAX) throw Base::OverflowException("Slot number out of range");
        const auto slotNumber = static_cast<std::int16_t>(referenceSlot + 1);
        (*root)[ObjectData::ContainerId] = referenceObject->ClockManagerIndex;
        (*root)[ObjectData::SlotNumber] = slotNumber;
        (*root)[ObjectData::ParentId] = referenceObject->ClockManagerIndex;
        (*root)[ObjectData::SlotHierNumber] = slotNumber;
        current.SetObjectPosition(root, referenceObject->Position);
        return;
    }
    const auto rootState = root->SavedMultiTileState;
    const int rootOffsetX = (rootState ? rootState->Value0x1A0 : 0) << 4;
    const int rootOffsetY = (rootState ? rootState->Value0x1A4 : 0) << 4;
    const int rootOffsetLevel = rootState ? rootState->Value0x1A8.value_or(0) : 0;
    for (auto* member : members) {
        const auto state = member->SavedMultiTileState;
        current.SetObjectPosition(
            member,
            ObjectPosition{destination.X - rootOffsetX + ((state ? state->Value0x1A0 : 0) << 4),
                           destination.Y - rootOffsetY + ((state ? state->Value0x1A4 : 0) << 4),
                           LotGeometry::OffsetLevel(destination.Height,
                                                    (state ? state->Value0x1A8.value_or(0) : 0) - rootOffsetLevel)});
    }
}

int SimulationServer::Coordinate(const Json& request, const char* property) {
    if (const auto coordinate = OptionalInt(request, property)) return *coordinate;
    throw Base::ArgumentException(std::string(property) + " must be an integer in sixteenths of a tile");
}

int SimulationServer::TileCoordinate(const Json& request, const char* property) {
    if (const auto coordinate = OptionalInt(request, property)) return *coordinate;
    throw Base::ArgumentException(std::string(property) + " must be an integer lot tile coordinate");
}

XPerson& SimulationServer::SelectedPerson() {
    if (auto* person = world != nullptr ? dynamic_cast<XPerson*>(world->ObjectById(selectedSim)) : nullptr) return *person;
    throw Base::InvalidOperationException("Select a Sim before requesting an interaction.");
}

std::uint8_t SimulationServer::MenuIndex(const ActionQueueSlot& choice) {
    if (choice.RawDword10 < 0 || choice.RawDword10 > 255)
        throw Base::NotSupportedException("Interaction index " + std::to_string(choice.RawDword10) +
                                          " exceeds the runtime protocol's 8-bit interaction field.");
    return static_cast<std::uint8_t>(choice.RawDword10);
}

XObject& SimulationServer::RequestObject(const Json& request, const char* property) {
    if (world == nullptr) throw Base::InvalidOperationException("There is no loaded native lot.");
    const auto* value = request.Find(property);
    std::optional<std::int16_t> id;
    if (value != nullptr) {
        if (!value->IsNumber()) throw Base::InvalidOperationException("The requested operation requires an element of type 'Number'.");
        id = value->TryInt16();
    }
    if (!id) throw Base::ArgumentException(std::string(property) + " must be an object ID.");
    if (auto* item = world->ObjectById(*id)) return *item;
    throw Base::ArgumentException("Object " + std::to_string(*id) + " is not in the active lot.");
}

// Houses 40-42 are Vacation Island winter lots.
bool SimulationServer::GroundSnow() const { return house == 40 || house == 41 || house == 42; }

std::pair<ObjectPosition, XObject*> SimulationServer::GroundPreview(const Json& request, bool persistent) {
    if (world == nullptr) throw Base::InvalidOperationException("There is no loaded native lot.");
    auto& current = *world;
    const auto x = Coordinate(request, "x");
    const auto y = Coordinate(request, "y");
    const auto level = OptionalInt(request, "level");
    if (!level) throw Base::ArgumentException("level must be an integer");
    const auto activeDim = current.ActiveLotDimension();
    if (x < 16 || y < 16 || x >= (activeDim - 1) * 16 || y >= (activeDim - 1) * 16 || !LevelExists(*level, Stories()))
        throw Base::ArgumentException("Ground position is outside the lot.");
    const auto& factory = persistent ? current.ObjectFactory : current.PlacementPreviewFactory;
    auto* target = factory ? factory(0x7c4) : nullptr;
    if (target == nullptr) throw Base::InvalidOperationException("The installed Go Here object is unavailable.");
    const ObjectPosition position{x, y, *level};
    try {
        current.Add(target);
        current.InitializeCreatedObject(target);
        current.SetObjectPosition(target, position);
        return {position, target};
    } catch (...) {
        current.Remove(target->Id);
        throw;
    }
}

std::string SimulationServer::Slot(const Json& request) {
    const auto slot = StringMember(request, "slot");
    if (slot && !slot->empty() && slot->size() <= 64) {
        std::string safe;
        for (const auto c : *slot)
            if (std::isalnum(static_cast<unsigned char>(c)) && static_cast<unsigned char>(c) < 128) safe += c;
            else if (c == '-' || c == '_') safe += c;
        if (!safe.empty()) return safe;
    }
    return "manual";
}

std::string SimulationServer::SaveEnvelopePath(const std::string& slot) const {
    return Path::Combine(Path::Combine(profile, "Saves"),
                         Neighborhoods::StorageSlot(slot, Neighborhoods::Current()) + ".json");
}

std::string SimulationServer::SavePath(const std::string& slot) const {
    return Path::Combine(Saves(), Neighborhoods::StorageSlot(slot, Neighborhoods::Current()) + ".iff");
}

std::string SimulationServer::SaveRuntimePath(const std::string& slot) const {
    return Path::Combine(Saves(), Neighborhoods::StorageSlot(slot, Neighborhoods::Current()) + ".runtime.json");
}

std::string SimulationServer::SaveNeighborhoodPath(const std::string& slot) const {
    return Path::Combine(Saves(), Neighborhoods::StorageSlot(slot, Neighborhoods::Current()) + ".neighborhood.iff");
}

std::string SimulationServer::CanonicalRuntimePath(const std::string& housePath) { return housePath + ".runtime.json"; }

void SimulationServer::UpdatePreSaveState(World& current, const FilePointer& currentLot) {
    UpdatePreSaveState(current, currentLot, activeFamilyChunkId);
}

void SimulationServer::UpdatePreSaveState(World& current, const FilePointer& currentLot,
                                          std::optional<std::uint16_t> targetFamilyChunkId) {
    if (current[SimulationGlobal::LotSize] <= 3) current[SimulationGlobal::LotSize] = LotGeometry::LotDimension;
    if (current.Clock.Hour > INT16_MAX || current.Clock.Minute > INT16_MAX) throw Base::OverflowException("Clock out of range");
    current[SimulationGlobal::Hour] = static_cast<std::int16_t>(current.Clock.Hour);
    current[SimulationGlobal::Minute] = static_cast<std::int16_t>(current.Clock.Minute);

    const auto lotTiles = LotTiles::Read(*currentLot);
    const auto pool = LotPool::Read(*currentLot);
    auto hasArchitecture = false;
    const auto builtStoriesCount = LotTiles::BuiltStories(*currentLot, &current.WalkOrder);
    for (auto level = 1; level <= builtStoriesCount && !hasArchitecture; level++) {
        auto walls = LotWalls::Read(*currentLot, level);
        const auto floors = LotFloors::Read(*currentLot, level);
        for (auto x = 0; x < LotWalls::Size && !hasArchitecture; x++)
            for (auto y = 0; y < LotWalls::Size; y++) {
                if (!lotTiles.InsideLot(x, y)) continue;
                if ((walls.At(x, y)[0] & 0x3f) != 0 || floors.At(x, y) != 0 || (level == 1 && pool.IsPool(x, y, 1))) {
                    hasArchitecture = true;
                    break;
                }
            }
    }

    auto hasBaby = false;
    auto hasPhone = false;
    auto hasBuildableObject = false;
    auto hasCashRegister = false;
    auto hasCat4B = false;
    auto hasCat4C = false;
    auto hasShopDisplay = false;
    auto hasCat61 = false;
    std::uint32_t filterFlags = 0;

    for (const auto& [id, item] : current.Objects) {
        const auto category = (*item)[ObjectData::Category];
        if (category > 0x3b) {
            if (category < 0x51) {
                if (category == 0x50) filterFlags |= 0x80;
                else if (category == 0x47) filterFlags |= 0x1;
                else if (category == 0x48) filterFlags |= 0x2;
                else if (category == 0x49) filterFlags |= 0x4;
                else if (category == 0x4a) hasShopDisplay = true;
                else if (category == 0x4b) hasCat4B = true;
                else if (category == 0x4c) hasCat4C = true;
                else if (category == 0x4d) filterFlags |= 0x40;
            } else if (category == 0x53) filterFlags |= 0x400;
            else if (category == 0x54) filterFlags |= 0x100;
            else if (category == 0x55) filterFlags |= 0x200;
            else if (category == 0x5d || category == 0x5e) filterFlags |= 0x1000;
            else if (category == 0x5f) filterFlags |= 0x800;
            else if (category == 0x61) hasCat61 = true;
        } else if (category == 0x3a || category == 0x3b) {
            hasShopDisplay = true;
        } else if (category < 0x1f) {
            if (category == 0x1e) hasShopDisplay = true;
            else if (category < 0xb) {
                if (category == 10) hasCashRegister = true;
                else if (category == 1 && item->Position.X >= 0 && item->Position.Y >= 0) hasBaby = true;
                else if (category == 4) filterFlags |= 0x1;
                else if (category == 9) hasPhone = true;
            } else if (category == 0x11 || (category >= 0x15 && category <= 0x18)) hasShopDisplay = true;
            else if (category == 0x19 || category == 0x1a) filterFlags |= 0x2;
        } else if (category < 0x32) {
            if (category == 0x31 || category == 0x2b) filterFlags |= 0x40;
            else if (category == 0x27 || category == 0x28) hasShopDisplay = true;
            else if (category >= 0x2e && category <= 0x30) filterFlags |= 0x1;
        } else if (category == 0x32) filterFlags |= 0x2;
        else if (category == 0x33) filterFlags |= 0x40;

        const auto& definition = item->Definition;
        const auto field = [&](ObjdField which) -> std::int16_t {
            const auto index = static_cast<std::size_t>(which);
            return index < definition.size() ? definition[index] : 0;
        };
        if (dynamic_cast<XPerson*>(item) != nullptr || field(ObjdField::Type) == 7) continue;
        if (item->MultiTileMasterId != 0 && item->MultiTileMasterId != item->Id) continue;
        if (item->Position.X >= 0 && item->Position.Y >= 0) {
            const auto roomSort = field(ObjdField::RoomSort);
            const auto funcSort = field(ObjdField::FunctionSort);
            const auto buildMode = ObjectBuildModeType(*item);
            if ((roomSort != 0 || funcSort != 0 || buildMode != 0) &&
                lotTiles.InsideLot(item->Position.X >> 4, item->Position.Y >> 4))
                hasBuildableObject = true;
        }
    }

    if (!hasCashRegister) {
        hasCat4B = false;
        hasCat4C = false;
        hasShopDisplay = false;
    }
    if (hasShopDisplay) filterFlags |= 0x8;
    if (hasCat4B) filterFlags |= 0x10;
    if (hasCat4C || hasCat61) filterFlags |= 0x20;

    current[SimulationGlobal::LotHasHouse] = static_cast<std::int16_t>(hasArchitecture || hasBuildableObject ? 1 : 0);
    current[SimulationGlobal::FilterFlagsForTransitScreen] = static_cast<std::int16_t>(filterFlags);

    auto* budget = dynamic_cast<FamilyBudget*>(current.FamilyBudget);
    if (targetFamilyChunkId && budget != nullptr && budget->ActiveFamily() &&
        (budget->FamilyChunkId() == targetFamilyChunkId || !budget->FamilyChunkId())) {
        const auto familyChunkId = *targetFamilyChunkId;
        auto flags = budget->ActiveFamily()->Flags() & ~0xbu;
        if (hasBaby) flags |= 1u;
        if (hasPhone) flags |= 2u;
        const auto updatedFamily = UpdateFamilyFields(*budget->ActiveFamily(), familyChunkId, {}, flags);
        budget->SetActiveFamily(updatedFamily);
        if (neighborhood) {
            const auto famiType = ResourceType::Parse("FAMI");
            const auto* existing = neighborhood->Find(famiType, familyChunkId);
            const auto chunkFlags = existing != nullptr ? existing->Flags : static_cast<std::uint16_t>(0);
            const auto label = existing != nullptr ? existing->Label.str() : std::string();
            neighborhood = std::make_shared<IffFile>(neighborhood->WithAddedOrReplacedChunk(
                famiType, familyChunkId, updatedFamily.Write(familyChunkId), chunkFlags, label));
        }
    }
}

void SimulationServer::StageUnhousedCharacterDeletes(const std::string& userData,
                                                     std::vector<std::string>& stagedDeletes,
                                                     Base::HashSet<std::uint32_t>& removedGuids) {
    if (world == nullptr) return;
    std::vector<Family> families;
    if (neighborhood)
        for (const auto* chunk : neighborhood->OfType(ResourceType::Parse("FAMI")))
            families.push_back(Family::Read(*neighborhood, *chunk));
    const auto characters = Base::GetFullPath(Path::Combine(userData, "Characters")) + "/";
    Base::Dictionary<std::int16_t, std::uint32_t> guids;
    for (const auto& [id, neighbor] : world->Neighbors)
        guids.Set(id, static_cast<std::uint32_t>(neighbor->TypeRecordKey));
    for (const auto id : world->DeleteUnhousedCharacters([&](int guid) {
             return std::any_of(families.begin(), families.end(), [&](const Family& family) {
                 return Contains(family.Members(), static_cast<std::uint32_t>(guid));
             });
         })) {
        const auto* guid = guids.Find(id);
        if (guid == nullptr) continue;
        removedGuids.Add(*guid);
        const auto entry = registry ? registry->Find(*guid) : nullptr;
        if (!entry || entry->Scan != SimsEngine::Content::ObjectScan::People) continue;
        const auto file = Base::GetFullPath(entry->Source);
        if (Lower(file).starts_with(Lower(characters))) stagedDeletes.push_back(file);
    }
}

Json SimulationServer::CreateHousehold(const Json& request) {
    if (speed != 0 || simulatorBlocked)
        throw Base::InvalidOperationException(
            "Household creation requires a paused residential lot without a blocking dialog or active trip");

    const auto familyName = StringMember(request, "familyName").value_or("");
    if (familyName.empty()) throw Base::ArgumentException("Family name is required. (Parameter 'request')");
    const std::string filtered = "\\/|*?:<>\"'%()&;@!#,.";
    auto illegal = familyName.size() > 24;
    for (std::size_t i = 0; i < familyName.size() && !illegal; i++) {
        const auto c = static_cast<unsigned char>(familyName[i]);
        const auto c1Control = c == 0xc2 && i + 1 < familyName.size() &&
                               static_cast<unsigned char>(familyName[i + 1]) < 0xa0;
        illegal = c < 0x20 || c == 0x7f || c1Control || filtered.find(static_cast<char>(c)) != std::string::npos;
    }
    if (illegal)
        throw Base::ArgumentException(
            "Family name exceeds the original 24-byte field capacity or contains illegal characters. (Parameter 'request')");

    const auto* membersElement = request.Find("members");
    if (membersElement == nullptr || !membersElement->IsArray() || membersElement->Items().empty() ||
        membersElement->Items().size() > 8)
        throw Base::ArgumentException("A household must contain one to eight Sims. (Parameter 'request')");
    std::vector<Member> members;
    for (const auto& item : membersElement->Items()) members.push_back(ReadMember(item));
    if (std::all_of(members.begin(), members.end(), [](const Member& m) { return m.Child; }))
        throw Base::ArgumentException("A household must contain at least one adult Sim. (Parameter 'request')");

    const auto* moveInElement = request.Find("moveIn");
    const auto moveIn = moveInElement == nullptr || moveInElement->kind() == Json::Kind::True ||
                        (moveInElement->IsString() && Lower(Trim(moveInElement->GetString())) == "true");

    const auto userDataPath = Neighborhoods::UserData(profile);
    const auto charDir = Path::Combine(userDataPath, "Characters");
    Base::CreateDirectory(charDir);
    EnsureRegistry();
    registry = registry->WithRefreshedPeople(charDir);

    const auto installRoot = ResolveInstallRoot();
    const std::string templateName = "User00000.iff";
    auto templatePath = Path::Combine(charDir, templateName);
    for (const auto& folder :
         {Path::Combine(Path::Combine(installRoot, "UserData"), "Characters"),
          Path::Combine(Path::Combine(installRoot, "TemplateUserData"), "Characters"),
          Path::Combine(Path::Combine(Path::Combine(installRoot, "TemplateUserData"), "UserData"), "Characters")}) {
        if (Base::FileExists(templatePath)) break;
        templatePath = Path::Combine(folder, templateName);
    }
    if (!Base::FileExists(templatePath)) {
        std::vector<std::string> candidates;
        for (const auto& file : Base::Directory::EnumerateFiles(charDir)) {
            const auto name = Path::GetFileName(file);
            if (name.starts_with("User") && name.ends_with(".iff")) candidates.push_back(file);
        }
        const auto isPerson = [](const std::string& file) {
            try {
                const auto iff = IffFile::Open(file);
                const auto chunks = iff.OfType(ResourceType::Objd);
                if (chunks.empty()) return false;
                const auto bodyId = Objd::Read(iff, *chunks.front())[ObjdField::BodyStringsId];
                const auto* strings = bodyId == 0 ? nullptr : iff.Find(ResourceType::Str, bodyId);
                if (strings == nullptr) return true;
                const auto values = StringTable::Read(iff, *strings).ForLanguage(1);
                const auto mode = values.size() > 12 ? Lower(Trim(values[12])) : std::string();
                return !mode.starts_with("dog") && !mode.starts_with("cat");
            } catch (const std::exception&) {
                return false;
            }
        };
        const auto found = std::find_if(candidates.begin(), candidates.end(), isPerson);
        if (found != candidates.end()) templatePath = *found;
        else if (!candidates.empty()) templatePath = candidates.front();
    }
    if (!Base::FileExists(templatePath))
        throw Base::FileNotFoundException("Cannot find character template to clone in " + userDataPath + " or " + game + ".");

    const auto templateIff = IffFile::Open(templatePath);
    std::vector<std::uint32_t> memberGuids;

    const auto openNeighborhood = [&](const std::string& path) -> FilePointer {
        return Base::FileExists(path) ? std::make_shared<IffFile>(IffFile::Open(path)) : nullptr;
    };
    if (world == nullptr) {
        neighborhoodPath = Path::Combine(userDataPath, "Neighborhood.iff");
        neighborhood = openNeighborhood(*neighborhoodPath);
    } else {
        if (!neighborhoodPath) neighborhoodPath = Path::Combine(userDataPath, "Neighborhood.iff");
        if (!neighborhood) neighborhood = openNeighborhood(*neighborhoodPath);
    }

    std::optional<Neighbors> existingNeighbors;
    if (neighborhood) {
        const auto chunks = neighborhood->OfType(ResourceType::Parse("NBRS"));
        if (!chunks.empty()) existingNeighbors = Neighbors::Read(*neighborhood, *chunks.front());
    }
    std::vector<Neighbor> neighborEntries;
    if (existingNeighbors)
        for (const auto& entry : existingNeighbors->Entries())
            if (!registry || registry->Find(entry.Guid)) neighborEntries.push_back(entry);
    std::set<std::int16_t> usedNeighborIds;
    std::set<int> usedSlots;
    for (const auto& entry : neighborEntries) {
        usedNeighborIds.insert(entry.NeighborId);
        usedSlots.insert(entry.Slot);
    }

    std::set<int> usedFamilyChunkIds;
    auto maxFamilyNumber = 0;
    auto familyCount = 0;
    if (neighborhood) {
        for (const auto* chunk : neighborhood->OfType(ResourceType::Parse("FAMI"))) {
            const auto number = Family::Read(*neighborhood, *chunk).FamilyNumber();
            maxFamilyNumber = familyCount == 0 ? number : std::max(maxFamilyNumber, number);
            familyCount++;
            usedFamilyChunkIds.insert(chunk->Id);
        }
    }
    auto familyChunkId = 1;
    while (usedFamilyChunkIds.contains(familyChunkId)) familyChunkId++;
    const auto familyNumber = familyCount == 0 ? 1 : maxFamilyNumber + 1;

    std::int16_t requestedHouse = 0;
    if (const auto* value = request.Find("house"); value != nullptr && !value->IsNull()) {
        const auto parsed = value->IsNumber() ? value->TryInt16() : std::nullopt;
        if (!parsed) throw Base::ArgumentException("house must be a 16-bit integer");
        requestedHouse = *parsed;
    }
    auto familyBudget = 20'000;
    std::int16_t targetHouse = 0;
    auto lotPrice = 0;
    if (moveIn) {
        targetHouse = requestedHouse > 0 ? requestedHouse : house;
        if (targetHouse <= 0) throw Base::InvalidOperationException("Moving in requires a target residential lot");
        const auto simi = world != nullptr ? world->SavedSimulationState : nullptr;
        if (simi && targetHouse == house) {
            const auto value = CurrentLotValuation(*simi);
            lotPrice = std::max(0, simi->Field0x9C() + value.FurnishingsValue +
                                       static_cast<int>(value.ArchitectureValue *
                                                        world->ArchitectureValueMultiplier.value_or(0.7f)));
        } else {
            const auto targetHousePath = HousePath(userDataPath, targetHouse);
            if (!Base::FileExists(targetHousePath))
                throw Base::FileNotFoundException(Path::GetFileName(targetHousePath) + " not found in " + userDataPath);
            const auto targetFile = IffFile::Open(targetHousePath);
            if (const auto* chunk = targetFile.Find(ResourceType::Parse("SIMI"), 1)) {
                const auto targetSimi = SimulationState::Read(targetFile, *chunk);
                lotPrice = std::max(0, targetSimi.Field0x9C() + targetSimi.Field0xA0() +
                                           static_cast<int>(targetSimi.Field0xA4() * 0.7f));
            }
        }
        if (lotPrice > 20'000)
            throw Base::InvalidOperationException("The selected lot costs more than a new household can afford");
        familyBudget = 20'000 - lotPrice;
    }

    auto charNumber = 1;
    std::vector<std::pair<FilePointer, std::string>> pendingCharacters;
    std::set<std::uint32_t> existingGuids;
    for (const auto& entry : neighborEntries) existingGuids.insert(entry.Guid);
    if (world != nullptr)
        for (const auto& [id, neighbor] : world->Neighbors)
            existingGuids.insert(static_cast<std::uint32_t>(neighbor->TypeRecordKey));
    std::mt19937 random{std::random_device{}()};

    for (const auto& member : members) {
        while (Base::FileExists(Path::Combine(charDir, CharacterFileName(charNumber)))) {
            charNumber++;
            if (charNumber > 32000) charNumber = 1;
        }
        const auto charPath = Path::Combine(charDir, CharacterFileName(charNumber));
        charNumber++;

        std::uint32_t newGuid;
        do {
            const auto timePart = static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                                  std::chrono::steady_clock::now().time_since_epoch())
                                                                  .count());
            const auto randPart = static_cast<std::uint32_t>(random() & 0xffff);
            newGuid = (timePart << 16) ^ randPart;
        } while (newGuid == 0 || !existingGuids.insert(newGuid).second);
        memberGuids.push_back(newGuid);

        const auto* objdChunk = templateIff.Find(ResourceType::Parse("OBJD"), 128);
        if (objdChunk == nullptr) throw Base::InvalidDataException("Template person has no OBJD #128 chunk.");
        const auto objdData = objdChunk->Data().Span();
        Base::Bytes objdBytes(objdData.begin(), objdData.end());
        const std::span<std::uint8_t> objd(objdBytes);
        const auto templateGuid = Base::BinaryPrimitives::ReadUInt32LittleEndian(objd.subspan(0x1c, 4));
        Base::BinaryPrimitives::WriteUInt32LittleEndian(objd.subspan(0x8c, 4), templateGuid);
        Base::BinaryPrimitives::WriteUInt32LittleEndian(objd.subspan(0x1c, 4), newGuid);

        const auto* ctssChunk = templateIff.Find(ResourceType::Parse("CTSS"), 2000);
        Base::Bytes ctssBytes;
        if (ctssChunk != nullptr) {
            ctssBytes = UpdateCtssStrings(StringTable::Read(templateIff, *ctssChunk), member.Name, member.Bio);
        } else {
            Append16(ctssBytes, -3);
            Append16(ctssBytes, 2);
            ctssBytes.push_back(1);
            AppendString(ctssBytes, member.Name, 1);
            ctssBytes.push_back(0);
            ctssBytes.push_back(1);
            AppendString(ctssBytes, member.Bio, 1);
            ctssBytes.push_back(0);
        }

        const auto* strChunk = templateIff.Find(ResourceType::Parse("STR#"), 200);
        std::optional<StringTable> strTable;
        if (strChunk != nullptr) strTable = StringTable::Read(templateIff, *strChunk);
        const auto strBytes = UpdateBodystrings(strTable ? &*strTable : nullptr, member.Child, member.Female,
                                                member.BodyChoice, member.HeadChoice, member.Skin);

        auto newCharIff = templateIff.WithChunkDataResized(ResourceType::Parse("OBJD"), 128, objdBytes);
        if (ctssChunk != nullptr)
            newCharIff = newCharIff.WithChunkDataResized(ctssChunk->Type, ctssChunk->Id, ctssBytes);
        newCharIff = strChunk != nullptr
            ? newCharIff.WithChunkDataResized(strChunk->Type, strChunk->Id, strBytes)
            : newCharIff.WithAddedOrReplacedChunk(ResourceType::Parse("STR#"), 200, strBytes);

        if (registry) {
            try {
                const std::string genderCode = member.Female ? "f" : "m";
                const std::string ageCode = member.Child ? "child" : "adult";
                const auto catalog = HouseholdAppearance::Catalog(game, registry.get(), genderCode, ageCode, member.Skin);
                const auto blank = [](const std::optional<std::string>& value) { return !value || Trim(*value).empty(); };
                const auto headChoice = !blank(member.HeadChoice) ? *member.HeadChoice : catalog.Heads.at(0).Id;
                const auto bodyChoice = !blank(member.BodyChoice) ? *member.BodyChoice : catalog.Bodies.at(0).Id;
                const auto previewPerson = HouseholdAppearancePreview::CreatePreviewPerson(
                    game, registry.get(), genderCode, ageCode, member.Skin, headChoice, bodyChoice);
                const auto headMeshes = AvatarSceneGeometry::For(game, registry.get())
                                            ->BuildHeadMeshes(previewPerson.get(), 1, 0,
                                                              [](float, float) { return 0.0f; }, LotCamera(0, 128, 128));
                newCharIff = SimPortrait::WithPortraits(std::move(newCharIff), headMeshes);
            } catch (const std::exception& error) {
                std::cerr << "SimsSimulation: portrait for " << member.Name << " failed: " << error.what() << "\n";
            }
        }
        pendingCharacters.emplace_back(std::make_shared<IffFile>(std::move(newCharIff)), charPath);

        auto nextSlot = 0;
        while (usedSlots.contains(nextSlot) || usedNeighborIds.contains(static_cast<std::int16_t>(nextSlot + 1)))
            nextSlot++;
        if (nextSlot + 1 > INT16_MAX) throw Base::OverflowException("No free neighbor ID");
        const auto nextNeighborId = static_cast<std::int16_t>(nextSlot + 1);
        usedSlots.insert(nextSlot);
        usedNeighborIds.insert(nextNeighborId);
        if (world != nullptr) world->ClearRemovedNeighbor(nextNeighborId);

        // NBRS record version 0x49 stores 88 16-bit integers of serialized person data.
        std::vector<std::int16_t> personData(88);
        const auto set = [&](PersonData field, int value) {
            personData[static_cast<std::size_t>(field)] = static_cast<std::int16_t>(value);
        };
        if (member.Personality.size() >= 5) {
            set(PersonData::NeatQuietPersonality, member.Personality[0]);
            set(PersonData::OutgoingFriendlyPersonality, member.Personality[1]);
            set(PersonData::ActivePlayfulPersonality, member.Personality[2]);
            set(PersonData::PlayfulSmartPersonality, member.Personality[3]);
            set(PersonData::NiceLoyalPersonality, member.Personality[4]);
        }
        set(PersonData::PersonAge, member.Child ? 9 : 27);
        const auto skin = Lower(member.Skin);
        const auto skinColor = skin == "med" ? 2 : skin == "drk" ? 3 : 1;
        personData[59] = static_cast<std::int16_t>(skinColor);
        set(PersonData::SkinColor, skinColor);
        set(PersonData::FamilyNumber, familyChunkId);
        set(PersonData::Gender, member.Female ? 1 : 0);
        set(PersonData::LingeringHouseNumber, 0);
        const auto zodiac = member.Zodiac && *member.Zodiac >= 1 && *member.Zodiac <= 12
            ? static_cast<int>(*member.Zodiac)
            : Neighborhoods::ComputeExportZodiac(&personData).value_or(1);
        personData[45] = static_cast<std::int16_t>(zodiac);
        set(PersonData::Zodiac, zodiac);

        Neighbor neighbor;
        neighbor.Slot = nextSlot;
        neighbor.RecordVersion = 10;
        neighbor.Name = member.Name;
        neighbor.PersonData = std::move(personData);
        neighbor.NeighborId = nextNeighborId;
        neighbor.Guid = newGuid;
        neighbor.StoredFormat = 10;
        neighborEntries.push_back(std::move(neighbor));
    }

    std::vector<AtomicSaveCommitter::StagedWrite> writes;
    std::vector<Base::ReadOnlyMemory> keep;
    const auto stage = [&](const std::string& path, const IffFile& file) {
        keep.push_back(file.Bytes());
        writes.push_back({path, keep.back().Span()});
    };
    keep.reserve(pendingCharacters.size() + 1);
    for (const auto& [file, path] : pendingCharacters) stage(path, *file);

    if (neighborhood) {
        const auto newFamily = Family::CreateNew(familyNumber, targetHouse, memberGuids, familyBudget)
                                   .WithValue(moveIn ? lotPrice : 0);
        const auto chunkId = static_cast<std::uint16_t>(familyChunkId);
        auto updated = neighborhood->WithAddedOrReplacedChunk(ResourceType::Parse("FAMI"), chunkId,
                                                              newFamily.Write(chunkId), 0, familyName);
        updated = updated.WithAddedOrReplacedChunk(ResourceType::Parse("FAMs"), chunkId, CreateFAMsChunk(familyName), 0,
                                                   familyName);
        auto maxSlot = 0;
        for (const auto& entry : neighborEntries) maxSlot = std::max(maxSlot, entry.Slot + 1);
        const auto slotCount = std::max(existingNeighbors ? existingNeighbors->SlotCount() : 0, maxSlot);
        const Neighbors updatedNbrs(existingNeighbors ? existingNeighbors->Version() : 73, slotCount, neighborEntries);
        updated = updated.WithAddedOrReplacedChunk(ResourceType::Parse("NBRS"), 1, updatedNbrs.WriteChunkData(false));
        neighborhood = std::make_shared<IffFile>(std::move(updated));
        if (neighborhoodPath) stage(*neighborhoodPath, *neighborhood);
    }

    AtomicSaveCommitter::Commit(profile, writes);
    if (registry)
        for (const auto& [file, path] : pendingCharacters) registry->RegisterFile(file, path);

    auto result = Json::Object({{"family", familyChunkId},
                                {"house", static_cast<int>(targetHouse)},
                                {"budget", familyBudget},
                                {"members", static_cast<int>(members.size())}});
    if (moveIn) {
        const auto centerX = OptionalInt(request, "centerX");
        const auto centerY = OptionalInt(request, "centerY");
        std::optional<std::string> memberInstantiation;
        if (world != nullptr && targetHouse == house) {
            memberInstantiation = ReloadAfterHouseholdCreation(static_cast<std::uint16_t>(familyChunkId),
                                                               centerX.value_or(LotWidth() / 2),
                                                               centerY.value_or(LotHeight() / 2));
        } else {
            OpenLotInternal(targetHouse, std::nullopt, static_cast<std::uint16_t>(familyChunkId),
                            SpawnCenter{centerX, centerY}, &memberInstantiation);
        }
        result.Set("memberInstantiation", memberInstantiation ? Json(*memberInstantiation) : Json());
    }
    return result;
}

Json SimulationServer::MoveInFamily(const Json& request) {
    if (speed != 0 || simulatorBlocked || HasBlockingDialog(world))
        throw Base::InvalidOperationException(
            "Moving in requires a paused residential lot without a blocking dialog or active trip");
    const auto family = Request::Int32(Request::Required(request, "family"));
    if (family < 0 || family > UINT16_MAX) throw Base::OverflowException("Value was either too large or too small for a UInt16.");
    const auto centerX = OptionalInt(request, "centerX").value_or(LotWidth() / 2);
    const auto centerY = OptionalInt(request, "centerY").value_or(LotHeight() / 2);
    const auto moved = MoveInFamilyCore(static_cast<std::uint16_t>(family), centerX, centerY);
    return Json::Object({{"family", static_cast<int>(moved.FamilyId)},
                         {"house", static_cast<int>(moved.House)},
                         {"budget", moved.Budget},
                         {"members", moved.Members},
                         {"memberInstantiation", moved.MemberInstantiation}});
}

SimulationServer::MoveInResult SimulationServer::MoveInFamilyCore(std::uint16_t requestedFamilyId, int centerX,
                                                                  int centerY) {
    const auto userDataPath = Neighborhoods::UserData(profile);
    const auto nghPath = neighborhoodPath ? *neighborhoodPath : Path::Combine(userDataPath, "Neighborhood.iff");
    if (!Base::FileExists(nghPath)) throw Base::FileNotFoundException("Neighborhood.iff not found in " + userDataPath);
    if (!neighborhood) neighborhood = std::make_shared<IffFile>(IffFile::Open(nghPath));
    neighborhoodPath = nghPath;
    const auto famiType = ResourceType::Parse("FAMI");
    const auto* chunk = neighborhood->Find(famiType, requestedFamilyId);
    if (chunk == nullptr) throw Base::ArgumentException("The selected family does not exist");
    const auto family = Family::Read(*neighborhood, *chunk);
    if (family.HouseNumber() != 0) throw Base::InvalidOperationException("The selected family already lives on a lot");
    auto lotPrice = 0;
    if (const auto simi = world != nullptr ? world->SavedSimulationState : nullptr) {
        const auto value = CurrentLotValuation(*simi);
        lotPrice = std::max(0, simi->Field0x9C() + value.FurnishingsValue +
                                   static_cast<int>(value.ArchitectureValue *
                                                    world->ArchitectureValueMultiplier.value_or(0.7f)));
    }
    if (lotPrice > family.Budget()) throw Base::InvalidOperationException("The selected family cannot afford this lot");
    const auto updatedFamily = family.WithHouseNumber(house).WithBudget(family.Budget() - lotPrice).WithValue(lotPrice);
    neighborhood = std::make_shared<IffFile>(neighborhood->WithAddedOrReplacedChunk(
        famiType, requestedFamilyId, updatedFamily.Write(requestedFamilyId), chunk->Flags, chunk->Label));
    {
        const auto bytes = neighborhood->Bytes();
        AtomicSaveCommitter::Commit(profile, {{nghPath, bytes.Span()}});
    }
    auto memberInstantiation = ReloadAfterHouseholdCreation(requestedFamilyId, centerX, centerY);
    return {requestedFamilyId, house, updatedFamily.Budget(), static_cast<int>(updatedFamily.Members().size()),
            std::move(memberInstantiation)};
}

void SimulationServer::SetLanguageStringEntry(std::vector<StringEntry>& entries, int oneBasedIndex,
                                              const std::string& value) {
    const auto target = std::any_of(entries.begin(), entries.end(), [](const auto& e) { return e.Language == 1; }) ? 1 : 0;
    auto seen = 0;
    for (auto& entry : entries) {
        if ((entry.Language == target || target == 0) && ++seen == oneBasedIndex) {
            entry.Value = value;
            return;
        }
    }
    const auto insertLanguage = static_cast<std::uint8_t>(target == 0 ? 1 : target);
    while (seen < oneBasedIndex - 1) {
        entries.push_back(StringEntry{"", "", insertLanguage});
        seen++;
    }
    entries.push_back(StringEntry{value, "", insertLanguage});
}

Base::Bytes SimulationServer::UpdateCtssStrings(const StringTable& table, const std::string& name,
                                                const std::string& bio) {
    auto entries = table.Entries();
    SetLanguageStringEntry(entries, 1, name);
    SetLanguageStringEntry(entries, 2, bio);
    Base::Bytes out;
    Append16(out, -3);
    if (entries.size() > INT16_MAX) throw Base::OverflowException("Too many strings");
    Append16(out, static_cast<std::int16_t>(entries.size()));
    for (const auto& entry : entries) {
        out.push_back(entry.Language);
        AppendString(out, entry.Value, entry.Language);
        AppendString(out, entry.Comment, entry.Language);
    }
    return out;
}

Base::Bytes SimulationServer::UpdateBodystrings(const StringTable* table, bool isChild, bool isFemale,
                                                const std::optional<std::string>& bodyChoice,
                                                const std::optional<std::string>& headChoice, const std::string& skin) {
    return HouseholdAppearance::BuildCharacterBodyStrings(table, game, registry.get(), isChild, isFemale, bodyChoice,
                                                          headChoice, skin);
}

Base::Bytes SimulationServer::CreateFAMsChunk(const std::string& familyName) {
    Base::Bytes out;
    Append16(out, -3);
    Append16(out, 1);
    out.push_back(1);
    AppendString(out, familyName, 1);
    out.push_back(0);
    return out;
}

bool SimulationServer::IsAwayLot(const std::string& userData, std::int16_t targetHouse) const {
    return (suspendedHomeLot && suspendedHomeLot->HomeHouse != targetHouse) || (targetHouse >= 21 && targetHouse <= 30) ||
           (targetHouse >= 40 && targetHouse <= 49) || (targetHouse >= 81 && targetHouse <= 89) ||
           (targetHouse >= 93 && targetHouse <= 99) ||
           (!userData.empty() && Neighborhoods::IsCommunityLot(userData, targetHouse));
}

std::int16_t SimulationServer::EffectiveHomeHouse() const {
    if (suspendedHomeLot) return suspendedHomeLot->HomeHouse;
    return world != nullptr && house > 0 && (*world)[SimulationGlobal::SimlessBuildMode] == 0 && !IsVisitingAwayLot()
        ? house
        : static_cast<std::int16_t>(0);
}

bool SimulationServer::IsVisitingAwayLot() const {
    if (world == nullptr || house == 0) return false;
    if (suspendedHomeLot && suspendedHomeLot->HomeHouse != house) return true;
    if ((*world)[SimulationGlobal::SimlessBuildMode] != 0) return false;
    std::optional<std::string> directory;
    if (neighborhoodPath) directory = Path::GetDirectoryName(*neighborhoodPath);
    return IsAwayLot(directory ? *directory : Neighborhoods::UserData(profile), house);
}

bool SimulationServer::IsEmergencyBuyBuildLocked() const {
    if (world == nullptr) return false;
    return std::any_of(world->WorldLotListEntries.begin(), world->WorldLotListEntries.end(),
                       [this](XObject* item) { return world->ObjectById(item->Id) == item; });
}

void SimulationServer::EnsureLotEditingAllowed() const {
    if (IsVisitingAwayLot())
        throw Base::InvalidOperationException("Buy and Build modes are disabled while visiting an away lot.");
    if (IsEmergencyBuyBuildLocked())
        throw Base::InvalidOperationException("Buy and Build modes are disabled during an active emergency.");
}

void SimulationServer::ClampAwayLotEditingState(bool forceAway) {
    if (!forceAway && !IsVisitingAwayLot()) return;
    editingView = false;
    doorWindowBuildToolActive = false;
    wallpaperBuildToolActive = false;
    if (viewerMode == 1 || viewerMode == 2) viewerMode = 0;
    if (world != nullptr) (*world)[SimulationGlobal::Mode] = viewerMode;
}

SaveRuntimeMetadata SimulationServer::CaptureRuntimeMetadata(
    World& currentWorld, Base::ByteSpan lotBytes, int saveSpeed,
    std::shared_ptr<const SavedSuspendedHomeLot> suspendedHome) {
    std::vector<XPerson*> people;
    for (const auto& [id, item] : currentWorld.Objects)
        if (auto* person = dynamic_cast<XPerson*>(item)) people.push_back(person);
    std::stable_sort(people.begin(), people.end(), [](const XPerson* a, const XPerson* b) { return a->Id < b->Id; });
    std::vector<PersonAnimationRuntimeSnapshot> animations;
    for (auto* person : people) {
        const auto stack = currentWorld.SavedExecutionStacks.GetValueOrDefault(person->Id);
        PersonAnimationRuntimeSnapshot snapshot;
        snapshot.PersonId = person->Id;
        if (person->AnimationPlayback) snapshot.Primary = person->AnimationPlayback->SaveState();
        if (person->BackgroundAnimationPlayback) snapshot.Background = person->BackgroundAnimationPlayback->SaveState();
        if (person->CarryAnimationPlayback) snapshot.Carry = person->CarryAnimationPlayback->SaveState();
        for (const auto& attachment : person->InteractionAttachments) snapshot.InteractionAttachments.push_back(attachment);
        std::sort(snapshot.InteractionAttachments.begin(), snapshot.InteractionAttachments.end());
        snapshot.Route = RoutePersistence::Capture(person, stack.get());
        snapshot.BackgroundPracticePersonState = person->BackgroundPracticePersonState;
        snapshot.AnimatorWalkingScale = person->AnimatorWalkingScale;
        snapshot.PendingAnimationEvents = std::vector<std::int16_t>(person->PendingAnimationEvents.begin(),
                                                                   person->PendingAnimationEvents.end());
        snapshot.AnimatorControlState = person->AnimatorControlState;
        snapshot.AnimatorRootX = person->AnimatorRootX;
        snapshot.AnimatorRootY = person->AnimatorRootY;
        snapshot.AnimatorPoolTransitionState = person->AnimatorPoolTransitionState;
        snapshot.AnimatorGaitEntryState = person->AnimatorGaitEntryState;
        snapshot.AnimatorMilliseconds = person->AnimatorMilliseconds;
        snapshot.AnimatorPoolTile = person->AnimatorPoolTile;
        snapshot.AnimatorRootDirection = person->AnimatorRootDirection;
        snapshot.AnimatorDisplacementX = person->AnimatorDisplacementX;
        snapshot.AnimatorDisplacementY = person->AnimatorDisplacementY;
        snapshot.AnimatorDisplacementDirection = person->AnimatorDisplacementDirection;
        snapshot.AnimatorRouteTransitionState = person->AnimatorRouteTransitionState;
        snapshot.AnimatorStateTailField198 = person->AnimatorStateTailField198;
        snapshot.AnimatorCurrentSkill = person->AnimatorCurrentSkill;
        snapshot.AnimatorPracticeScaleEnabled = person->AnimatorPracticeScaleEnabled;
        animations.push_back(std::move(snapshot));
    }
    std::vector<SavedDialogSnapshot> dialogs;
    for (const auto& record : currentWorld.DialogRecords) {
        dialogs.push_back({record->Token, record->Owner->Id,
                           record->Icon != nullptr ? std::optional<std::int16_t>(record->Icon->Id) : std::nullopt,
                           record->Kind, record->Title, record->Message, record->Yes, record->No, record->Cancel,
                           record->Blocking, record->AwaitsResponse, record->State, record->Visible,
                           record->ImageBitmapId, record->BookMode});
    }
    SaveRuntimeMetadata metadata;
    metadata.Version = 14;
    metadata.Speed = saveSpeed;
    metadata.PersonAnimations = std::move(animations);
    auto hash = Base::Sha256::ToHex(Base::Sha256::Hash(lotBytes));
    std::transform(hash.begin(), hash.end(), hash.begin(), [](unsigned char c) { return std::toupper(c); });
    metadata.LotSha256 = std::move(hash);
    metadata.Dialogs = std::move(dialogs);
    if (currentWorld.FamilyBudget != nullptr) metadata.Budget = currentWorld.FamilyBudget->ReadFamilyBudget();
    if (const auto* budget = dynamic_cast<FamilyBudget*>(currentWorld.FamilyBudget))
        metadata.RestrictedActivePersonKeys = budget->RestrictedActivePersonKeys();
    metadata.SuspendedHome = std::move(suspendedHome);
    metadata.ClockTicks = currentWorld.Clock.Ticks;
    metadata.ClockDay = currentWorld.Clock.Day;
    return metadata;
}

int SimulationServer::TravelFilterSlotForMode(int mode) {
    switch (mode) {
        case 2: return 1;
        case 3: return 2;
        case 4: return 3;
        case 5: return 4;
        case 7: return 5;
        default: return TravelFilter::Unleashed;
    }
}

void SimulationServer::SetInMemoryFamilyVacationField(World& targetWorld, std::uint16_t familyChunkId,
                                                      int vacationHouse) {
    auto* budget = dynamic_cast<FamilyBudget*>(targetWorld.FamilyBudget);
    if (budget != nullptr && budget->FamilyChunkId() == familyChunkId && budget->ActiveFamily() &&
        budget->ActiveFamily()->Field0x13C() != vacationHouse)
        budget->SetActiveFamily(budget->ActiveFamily()->WithFields({}, {}, {}, {}, vacationHouse));
}

void SimulationServer::ReconcileCommittedVacationFieldOnDisk() {
    if (!committedVacationState || !neighborhoodPath || !Base::FileExists(*neighborhoodPath)) return;
    const auto [familyChunkId, vacationHouse] = *committedVacationState;
    try {
        const auto current = neighborhood ? neighborhood
                                          : std::make_shared<const IffFile>(IffFile::Open(*neighborhoodPath));
        const auto famiType = ResourceType::Parse("FAMI");
        const auto* chunk = current->Find(famiType, familyChunkId);
        if (chunk == nullptr) return;
        const auto family = Family::Read(*current, *chunk);
        if (family.Field0x13C() == vacationHouse) return;
        auto updated = std::make_shared<IffFile>(current->WithAddedOrReplacedChunk(
            famiType, familyChunkId, family.WithFields({}, {}, {}, {}, vacationHouse).Write(familyChunkId)));
        const auto bytes = updated->Bytes();
        WriteReplace(*neighborhoodPath, bytes.Span());
        neighborhood = std::move(updated);
    } catch (const std::exception&) {
    }
}

void SimulationServer::RestoreTravelRuntimeState(World& targetWorld, const std::string& userData,
                                                 std::int16_t loadedHouse,
                                                 std::optional<std::uint16_t> loadedFamilyChunkId,
                                                 const Family* loadedFamily, const SaveRuntimeMetadata& runtime,
                                                 const SaveEnvelope* envelope) {
    const SavedSuspendedHomeLot* savedHome = runtime.SuspendedHome.get();
    if (envelope != nullptr && envelope->SuspendedHome) savedHome = &*envelope->SuspendedHome;
    if (savedHome != nullptr) {
        suspendedHomeLot = SuspendedHomeLot{savedHome->HomeHouse, savedHome->HomeFamilyChunkId,
                                            Base::FromBase64(savedHome->LotState), savedHome->Runtime, savedHome->Speed};
    } else if (loadedFamily != nullptr && loadedFamily->HouseNumber() > 0 &&
               loadedHouse != loadedFamily->HouseNumber() && IsAwayLot(userData, loadedHouse)) {
        const auto homeHouse = static_cast<std::int16_t>(loadedFamily->HouseNumber());
        const auto homePath = HousePath(userData, homeHouse);
        if (Base::FileExists(homePath)) {
            auto homeBytes = Base::ReadAllBytes(homePath);
            auto homeRuntime = ReadSavedRuntimeMetadata(CanonicalRuntimePath(homePath), homeBytes);
            const auto homeSpeed = homeRuntime.Speed;
            suspendedHomeLot = SuspendedHomeLot{homeHouse, loadedFamilyChunkId, std::move(homeBytes),
                                                std::move(homeRuntime), homeSpeed};
        } else {
            suspendedHomeLot.reset();
        }
    } else {
        suspendedHomeLot.reset();
    }

    if (auto* budget = dynamic_cast<FamilyBudget*>(targetWorld.FamilyBudget)) {
        const auto& restrictedKeys = envelope != nullptr && envelope->RestrictedActivePersonKeys
            ? envelope->RestrictedActivePersonKeys
            : runtime.RestrictedActivePersonKeys;
        if (restrictedKeys && !restrictedKeys->empty()) {
            budget->RestrictActivePersonKeys(restrictedKeys);
            targetWorld.StoredSlotPersonId.reset();
        } else if (runtime.Version < 14 && suspendedHomeLot && !(loadedHouse >= 40 && loadedHouse <= 49) &&
                   budget->ActiveFamily() && budget->ActiveFamily()->Members().size() > 1) {
            const auto legacyMembers = budget->ActiveFamily()->Members();
            std::vector<int> presentKeys;
            for (const auto member : legacyMembers) {
                const auto key = static_cast<int>(member);
                if (FindPersonByKey(targetWorld.WalkOrder, key) != nullptr) presentKeys.push_back(key);
            }
            if (!presentKeys.empty() && presentKeys.size() < legacyMembers.size()) {
                budget->RestrictActivePersonKeys(presentKeys);
                targetWorld.StoredSlotPersonId.reset();
            }
        }
    }

    auto diskField0x13C = loadedFamily != nullptr ? loadedFamily->Field0x13C() : 0;
    const auto diskNghPath = neighborhoodPath ? *neighborhoodPath : Path::Combine(userData, "Neighborhood.iff");
    if (loadedFamilyChunkId && Base::FileExists(diskNghPath)) {
        try {
            const auto diskNgh = IffFile::Open(diskNghPath);
            if (const auto* chunk = diskNgh.Find(ResourceType::Parse("FAMI"), *loadedFamilyChunkId))
                diskField0x13C = Family::Read(diskNgh, *chunk).Field0x13C();
        } catch (const std::exception&) {
        }
    }
    if (loadedFamilyChunkId) committedVacationState = {*loadedFamilyChunkId, diskField0x13C};
    else committedVacationState.reset();

    if (loadedHouse >= 40 && loadedHouse <= 49 && suspendedHomeLot && loadedFamilyChunkId && loadedFamily != nullptr &&
        loadedFamily->Field0x13C() == 0)
        SetInMemoryFamilyVacationField(targetWorld, *loadedFamilyChunkId, loadedHouse);
}

bool SimulationServer::RefreshPendingPersonPortraits() {
    if (!registry || game.empty()) return false;
    Base::HashSet<std::uint32_t> candidates;
    for (const auto guid : WardrobeSuitService::DrainPendingPortraitGuids(registry)) candidates.Add(guid);
    for (const auto dirtyGuid : registry->DirtyPeopleGuids) {
        const auto entry = registry->Find(dirtyGuid);
        if (!entry || entry->Scan != SimsEngine::Content::ObjectScan::People) continue;
        const auto* refreshed = refreshedPersonFiles.Find(dirtyGuid);
        if (refreshed == nullptr || *refreshed != entry->File) candidates.Add(dirtyGuid);
    }
    if (candidates.Count() == 0) return false;

    auto refreshedAny = false;
    const auto geometry = AvatarSceneGeometry::For(game, registry.get());
    for (const auto guid : candidates) {
        const auto entry = registry->Find(guid);
        if (!entry || entry->Scan != SimsEngine::Content::ObjectScan::People) continue;
        auto* livePerson = world != nullptr ? FindPersonByKey(world->WalkOrder, static_cast<int>(guid)) : nullptr;
        std::unique_ptr<XPerson> portraitPerson;
        XPerson* target = livePerson != nullptr && livePerson->SavedCharacter ? livePerson : nullptr;
        if (target == nullptr) {
            portraitPerson = CreatePortraitPersonFromEntry(*entry, language);
            target = portraitPerson.get();
        }
        if (target == nullptr) continue;

        const auto savedPresentation = target->PresentationCharacter;
        const auto savedOutfit = (*target)[PersonData::CurrentOutfit];
        const auto restore = [&] {
            target->PresentationCharacter = savedPresentation;
            (*target)[PersonData::CurrentOutfit] = savedOutfit;
        };
        try {
            target->PresentationCharacter.reset();
            (*target)[PersonData::CurrentOutfit] = 0;
            const auto headMeshes = geometry->BuildHeadMeshes(target, 1, 0, [](float, float) { return 0.0f; },
                                                              LotCamera(0, 128, 128));
            if (!headMeshes.empty()) {
                const FilePointer updated = std::make_shared<IffFile>(SimPortrait::WithPortraits(*entry->File, headMeshes));
                registry->ReplaceEntryFile(guid, updated, true);
                if (images) images->SetRegistry(registry);
                refreshedPersonFiles.Set(guid, updated);
                if (livePerson != nullptr && pieHead && pieHead->Sim == livePerson->Id) pieHead.reset();
                refreshedAny = true;
            }
        } catch (const std::exception&) {
        }
        restore();
    }
    return refreshedAny;
}

std::unique_ptr<XPerson> SimulationServer::CreatePortraitPersonFromEntry(const SimsEngine::Content::ObjectEntry& entry,
                                                                         std::uint8_t language) {
    const auto stringsId = entry.Definition[ObjdField::BodyStringsId];
    const auto* strChunk = stringsId == 0 ? nullptr : entry.File->Find(ResourceType::Str, stringsId);
    if (strChunk == nullptr) return nullptr;
    const auto values = StringTable::Read(*entry.File, *strChunk).ForLanguage(language);
    const auto at = [&](int oneBased) {
        return oneBased >= 1 && oneBased <= static_cast<int>(values.size())
            ? Trim(values[static_cast<std::size_t>(oneBased - 1)])
            : std::string();
    };
    const auto pair = [](std::string spec) -> PersonCharacter::Pair {
        if (const auto semicolon = spec.find(';'); semicolon != std::string::npos) spec.resize(semicolon);
        spec = Trim(spec);
        if (spec.empty() || Lower(spec) == "none") return {"", ""};
        const auto comma = spec.find(',');
        auto mesh = Trim(comma != std::string::npos ? spec.substr(0, comma) : spec);
        const auto texture = comma != std::string::npos ? Trim(spec.substr(comma + 1)) : std::string();
        if (Lower(mesh).ends_with(".apr")) mesh.resize(mesh.size() - 4);
        return {mesh, texture};
    };

    const auto bodySpec = at(0x02);
    if (bodySpec.empty()) return nullptr;
    const auto genderRaw = Lower(at(0x0d));
    const int genderMode = genderRaw == "female" ? 1
        : genderRaw == "dogmale" || genderRaw == "dog_male" ? 2
        : genderRaw == "dogfemale" || genderRaw == "dog_female" ? 3
        : genderRaw == "catmale" || genderRaw == "cat_male" ? 4
        : genderRaw == "catfemale" || genderRaw == "cat_female" ? 5
        : 0;
    const auto isChild = Lower(at(0x01)) == "child";
    PersonCharacter character;
    character.Parts.assign(5, {"", ""});
    character.Parts[0] = pair(bodySpec);
    if (genderMode < 2 || genderMode > 5) {
        character.Parts[2] = pair(at(0x12));
        character.Parts[3] = pair(at(0x13));
        character.Parts[4] = pair(at(0x03));
    }
    character.Names = {"", "", ""};
    character.Value0x190 = 3;
    character.Values.assign(9, 0.0f);
    auto person = std::make_unique<XPerson>(static_cast<std::int16_t>(1),
                                            std::vector<std::int16_t>(XObject::DefinitionCount));
    person->TypeRecord = std::make_shared<TypeRecord>(static_cast<int>(entry.Guid()));
    person->SavedCharacter = std::move(character);
    person->Position = ObjectPosition{64 * 16, 64 * 16, 1};
    person->AnimatorBodyStringMode = static_cast<std::int16_t>(genderMode);
    (*person)[PersonData::PersonAge] = static_cast<std::int16_t>(isChild ? 9 : 27);
    (*person)[ObjectData::Direction] = 3;
    return person;
}

std::pair<std::optional<std::uint16_t>, std::optional<SimulationServer::Family>>
SimulationServer::ResolveTravellingFamily(World& sourceWorld, const World::LotSwitchRequest& request) {
    const auto famiType = ResourceType::Parse("FAMI");
    if (activeFamilyChunkId) {
        const auto* budget = dynamic_cast<FamilyBudget*>(sourceWorld.FamilyBudget);
        if (budget != nullptr && budget->ActiveFamily()) return {activeFamilyChunkId, budget->ActiveFamily()};
        if (neighborhood) {
            if (const auto* chunk = neighborhood->Find(famiType, *activeFamilyChunkId))
                return {activeFamilyChunkId, Family::Read(*neighborhood, *chunk)};
        }
    }
    if (neighborhood) {
        for (const auto* chunk : neighborhood->OfType(famiType)) {
            const auto candidate = Family::Read(*neighborhood, *chunk);
            if (request.PersonGuid != 0 &&
                Contains(candidate.Members(), static_cast<std::uint32_t>(request.PersonGuid)))
                return {chunk->Id, candidate};
            if (request.FamilyNumber != 0 &&
                (candidate.FamilyNumber() == request.FamilyNumber || chunk->Id == request.FamilyNumber))
                return {chunk->Id, candidate};
        }
    }
    return {activeFamilyChunkId, std::nullopt};
}

void SimulationServer::UpdateFamilyVacationField(std::uint16_t familyChunkId, int vacationHouse) {
    if (!neighborhood || !neighborhoodPath) return;
    const auto famiType = ResourceType::Parse("FAMI");
    const auto* chunk = neighborhood->Find(famiType, familyChunkId);
    if (chunk == nullptr) return;
    const auto current = Family::Read(*neighborhood, *chunk);
    if (current.Field0x13C() == vacationHouse) return;
    const auto updatedFamily = current.WithFields({}, {}, {}, {}, vacationHouse);
    auto updated = std::make_shared<IffFile>(
        neighborhood->WithAddedOrReplacedChunk(famiType, familyChunkId, updatedFamily.Write(familyChunkId)));
    const auto bytes = updated->Bytes();
    WriteReplace(*neighborhoodPath, bytes.Span());
    neighborhood = std::move(updated);
}

std::pair<std::optional<int>, std::optional<int>> SimulationServer::ConsumeArrivalClock(ScopeMap& clonedScopes,
                                                                                      std::int16_t targetHouse) {
    std::optional<int> hour;
    std::optional<int> minute;
    for (const auto& [slot, scope] : clonedScopes) {
        std::int16_t hourCursor = -1;
        std::uint16_t word = 0;
        if (scope->TryFindNext(2, hourCursor, 7, word)) {
            if (!hour) hour = word;
            scope->TryAdvance(hourCursor, -1);
        }
        std::int16_t minuteCursor = -1;
        if (scope->TryFindNext(2, minuteCursor, 8, word)) {
            if (!minute) minute = word;
            scope->TryAdvance(minuteCursor, -1);
        }
    }
    if (targetHouse == 99 && !hour && !minute) return {12, 0};
    if (!hour && minute) hour = 0;
    if (!minute && hour) minute = 0;
    return {hour, minute};
}

std::vector<int> SimulationServer::CollectTravelScopeKeys(const Base::Dictionary<int, std::int16_t>& sourceSlots,
                                                          ScopeMap& clonedScopes) {
    std::vector<int> keys;
    for (const auto& [key, sourceSlot] : sourceSlots) {
        const auto* scope = clonedScopes.Find(sourceSlot);
        if (key == 0 || scope == nullptr) continue;
        std::int16_t cursor = -1;
        std::uint16_t word = 0;
        InteractionScopeEntry entry;
        while ((*scope)->TryFindNext(2, cursor, 0, word) && (*scope)->TryGet(cursor, entry)) {
            if ((entry.Mode >= 0 && entry.Mode <= 6) || (entry.Mode >= 9 && entry.Mode <= 12)) {
                keys.push_back(key);
                break;
            }
        }
    }
    return keys;
}

void SimulationServer::SyncPersonFromNeighborRecord(World& targetWorld, XPerson& person) {
    if (!person.TypeRecord) return;
    const auto typeKey = person.TypeRecord->Key;
    NeighborState* neighbor = nullptr;
    for (const auto& [id, candidate] : targetWorld.Neighbors) {
        if (candidate->TypeRecordKey == typeKey) {
            neighbor = candidate.get();
            break;
        }
    }
    if (neighbor == nullptr) return;

    targetWorld.BindPersonToNeighborRecord(&person);
    if (neighbor->Name && !Trim(*neighbor->Name).empty() && !IsInternalUserLabel(*neighbor->Name) &&
        person.Name != neighbor->Name)
        person.Name = neighbor->Name;

    const auto neighborRelationships = neighbor->Relationships.Snapshot();
    for (const auto& [existingTarget, values] : person.Relationships.Snapshot()) {
        if (!neighborRelationships.ContainsKey(existingTarget))
            person.Relationships.RemoveTarget(static_cast<std::int16_t>(existingTarget));
    }
    for (const auto& [otherId, values] : neighborRelationships) {
        if (otherId < INT16_MIN || otherId > INT16_MAX) throw Base::OverflowException("Relationship target out of range");
        const auto targetId = static_cast<std::int16_t>(otherId);
        person.Relationships.Resize(targetId, static_cast<int>(values.size()));
        for (std::size_t index = 0; index < values.size(); index++)
            person.Relationships.Set(targetId, static_cast<int>(index), values[index]);
    }
}

bool SimulationServer::ApplyTransferredScopeState(World& targetWorld, XPerson& person) {
    const auto scope = targetWorld.InteractionExecutorScope(&person);
    auto remaining = scope->CountValue(2);
    if (remaining <= 0) return false;

    auto applied = false;
    std::int16_t cursor = -1;
    std::uint16_t word = 0;
    InteractionScopeEntry fetched;
    while (remaining-- > 0 && scope->TryFindNext(2, cursor, 0, word) && scope->TryGet(cursor, fetched)) {
        const auto payload = static_cast<std::int16_t>(fetched.Result);
        const auto kind = fetched.Mode;
        auto removeEntry = true;
        if (static_cast<std::uint32_t>(kind) <= 6) {
            static constexpr int selectors[] = {9, 6, 5, 15, 7, 8, 14};
            const auto selector = selectors[kind];
            person.SetInteractionExecutorFloat(selector, payload);
            if (static_cast<std::size_t>(selector) < person.Motives.size()) person.Motives[static_cast<std::size_t>(selector)] = payload;
            applied = true;
        } else if (kind >= 9 && kind <= 12) {
            const auto offset = kind == 9 ? 0x59c : kind == 10 ? 0x62c : kind == 11 ? 0x630 : 0x62e;
            person.SetInteractionExecutorWord(offset, payload);
            applied = true;
        } else {
            removeEntry = false;
        }
        if (removeEntry) {
            const auto before = scope->CountValue(2);
            scope->TryAdvance(cursor, -1);
            if (scope->CountValue(2) < before) cursor--;
        }
    }
    return applied;
}

void SimulationServer::InstantiateMissingFamilyMembersOnReturnHome(World& targetWorld, const Family* activeFamily) {
    if (activeFamily == nullptr || activeFamily->Members().empty()) return;
    auto addedAny = false;
    for (const auto guid : activeFamily->Members()) {
        if (guid == 0) continue;
        const auto key = static_cast<int>(guid);
        if (FindPersonByKey(targetWorld.WalkOrder, key) != nullptr) continue;

        targetWorld.ScopedNeighborPersonRecordId(key);
        auto* created = FindPersonByKey(targetWorld.WalkOrder, key);
        if (created == nullptr && targetWorld.ObjectFactory) {
            if (auto* fallback = dynamic_cast<XPerson*>(targetWorld.ObjectFactory(key))) {
                targetWorld.Add(fallback);
                targetWorld.InitializeCreatedPerson(fallback);
                targetWorld.InitializeCreatedObject(fallback);
                targetWorld.InitializeCreatedPerson(fallback);
                created = fallback;
            }
        }
        if (created != nullptr) {
            addedAny = true;
            ObjectPosition position;
            if (created->Position.X < 0 && created->Position.Y < 0 &&
                targetWorld.FindGoodLocation(created, LotWidth() / 2, LotHeight() / 2, position))
                targetWorld.PlaceCreatedObject(created, position);
        }
    }
    if (addedAny) targetWorld.RefreshNeighborInteractionManager();
}

void SimulationServer::TransferScopes(World& destWorld, const Base::Dictionary<int, std::int16_t>& sourceSlots,
                                      ScopeMap& clonedScopes) {
    const auto slotUsed = [&](std::int16_t slot) {
        for (const auto& [key, value] : destWorld.PersonTypeRecordSlots)
            if (value == slot) return true;
        return destWorld.InteractionScopes.ContainsKey(slot);
    };
    for (const auto& [key, sourceSlot] : sourceSlots) {
        const auto* found = clonedScopes.Find(sourceSlot);
        if (found == nullptr) continue;
        const auto sourceScope = *found;
        std::int16_t targetSlot;
        if (const auto* existing = destWorld.PersonTypeRecordSlots.Find(key)) {
            targetSlot = *existing;
        } else if (!slotUsed(sourceSlot)) {
            targetSlot = sourceSlot;
            destWorld.PersonTypeRecordSlots.Set(key, targetSlot);
        } else {
            std::int16_t candidate = 1;
            while (slotUsed(candidate)) candidate++;
            targetSlot = candidate;
            destWorld.PersonTypeRecordSlots.Set(key, targetSlot);
        }

        XPerson* destBackedPerson = nullptr;
        for (auto* object : destWorld.WalkOrder) {
            if (!object->TypeRecord || object->TypeRecord->Key != key) continue;
            object->InteractionScopeKey5CA = targetSlot;
            auto* person = dynamic_cast<XPerson*>(object);
            if (destBackedPerson == nullptr && person != nullptr && (*person)[PersonData::NeighborId] > 0)
                destBackedPerson = person;
        }

        if (destBackedPerson != nullptr) {
            const auto neighborId = (*destBackedPerson)[PersonData::NeighborId];
            const auto inventory = destWorld.NeighborInventory(neighborId);
            inventory->FilterOut(2);
            for (std::int16_t i = 0; i < sourceScope->Count(); i++) {
                InteractionScopeEntry entry;
                if (sourceScope->TryGet(i, entry) && entry.Value == 2)
                    inventory->Add(entry.Value, entry.Mode, static_cast<std::int16_t>(entry.Result));
            }
            auto* dest = &destWorld;
            auto backed = std::make_shared<InteractionScopeTable>(
                InteractionScopeTable::Resolver([dest, neighborId] { return dest->NeighborInventory(neighborId); }));
            backed->AvatarObjects.insert(backed->AvatarObjects.end(), sourceScope->AvatarObjects.begin(),
                                         sourceScope->AvatarObjects.end());
            destWorld.InteractionScopes.Set(targetSlot, std::move(backed));
        } else {
            destWorld.InteractionScopes.Set(targetSlot, sourceScope);
        }
    }

    for (const auto& [slot, scope] : clonedScopes) {
        auto isSource = false;
        for (const auto& [key, value] : sourceSlots) isSource = isSource || value == slot;
        if (!isSource && !destWorld.InteractionScopes.ContainsKey(slot)) destWorld.InteractionScopes.Set(slot, scope);
    }
}

bool SimulationServer::TryApplyPendingLotSwitch(World& sourceWorld, const World::LotSwitchRequest& request) {
    const auto userData = Neighborhoods::UserData(profile);
    const auto [travellingFamilyChunkId, travellingFamily] = ResolveTravellingFamily(sourceWorld, request);
    const auto isReturnHome = request.RawTargetHouse == -1;
    std::int16_t targetHouse = request.RawTargetHouse;
    if (isReturnHome) {
        if (suspendedHomeLot) {
            targetHouse = suspendedHomeLot->HomeHouse;
        } else {
            const auto number = travellingFamily ? travellingFamily->HouseNumber() : 0;
            if (number < INT16_MIN || number > INT16_MAX) throw Base::OverflowException("House number out of range");
            targetHouse = static_cast<std::int16_t>(number);
        }
    }
    if (targetHouse <= 0) return false;

    const auto destPath = HousePath(userData, targetHouse);
    std::optional<SuspendedHomeLot> returningHome;
    if (isReturnHome && suspendedHomeLot && suspendedHomeLot->HomeHouse == targetHouse) returningHome = suspendedHomeLot;
    if (!returningHome && !Base::FileExists(destPath)) return false;

    XPerson* traveller = nullptr;
    if (request.PersonGuid != 0) {
        traveller = FindPersonByKey(sourceWorld.WalkOrder, request.PersonGuid);
    } else if (selectedSim != 0) {
        for (auto* person : People(sourceWorld.WalkOrder))
            if (person->Id == selectedSim) {
                traveller = person;
                break;
            }
    }
    const auto sourceStateClass = sourceWorld.StateClass(house);
    const auto destinationStateClass = sourceWorld.StateClass(targetHouse);
    const int lotTransitInfo = sourceWorld[SimulationGlobal::LotTransitInfo];
    const int fameScore = traveller != nullptr ? (*traveller)[PersonData::FameScore] : 0;
    const int jobType = traveller != nullptr ? (*traveller)[PersonData::JobType] : 0;
    const auto willSuspendHome = !isReturnHome && !suspendedHomeLot && lot;
    const auto away = !isReturnHome &&
                      (willSuspendHome || (suspendedHomeLot && suspendedHomeLot->HomeHouse != targetHouse) ||
                       (targetHouse >= 21 && targetHouse <= 30) || (targetHouse >= 40 && targetHouse <= 49) ||
                       (targetHouse >= 50 && targetHouse <= 89) || (targetHouse >= 93 && targetHouse <= 99) ||
                       Neighborhoods::IsCommunityLot(userData, targetHouse));
    Write(Json::Object({{"type", "lotSwitching"},
                        {"fromHouse", static_cast<int>(house)},
                        {"house", static_cast<int>(targetHouse)},
                        {"away", away},
                        {"returnHome", isReturnHome},
                        {"sourceStateClass", sourceStateClass},
                        {"destinationStateClass", destinationStateClass},
                        {"lotTransitInfo", lotTransitInfo},
                        {"fameScore", fameScore},
                        {"jobType", jobType}}));

    for (auto* person : People(sourceWorld.WalkOrder))
        if ((*person)[PersonData::NeighborId] > 0) sourceWorld.SavePersonRecord(person);
    SyncNeighborhoodStateInMemory(false);

    std::optional<int> pendingVacationField;
    if (travellingFamilyChunkId) {
        if (!isReturnHome && targetHouse >= 40 && targetHouse <= 49) pendingVacationField = targetHouse;
        else if (isReturnHome) pendingVacationField = 0;
    }

    const auto sourceSpeed = speed > 0 ? speed : lastRunningSpeed;
    if (!isReturnHome && !suspendedHomeLot && lot) {
        UpdatePreSaveState(sourceWorld, lot);
        const auto withObjects = sourceWorld.WriteSavedLotObjectsTo(*lot).Lot;
        const std::shared_ptr<const IffFile> savedHomeLot = sourceWorld.WriteSavedSimulationStateTo(*withObjects);
        const auto savedBytes = savedHomeLot->Bytes();
        const auto span = savedBytes.Span();
        auto homeRuntime = CaptureRuntimeMetadata(sourceWorld, span, sourceSpeed);
        suspendedHomeLot = SuspendedHomeLot{house, activeFamilyChunkId, Base::Bytes(span.begin(), span.end()),
                                            homeRuntime, sourceSpeed};

        std::vector<AtomicSaveCommitter::StagedWrite> departureWrites;
        std::vector<FilePointer> keep;
        std::string homeHousePath, homeRuntimePath, runtimeJson;
        Base::ReadOnlyMemory neighborhoodBytes;
        if (((house > 0 && house < 20) || (house >= 90 && house <= 92)) &&
            !Neighborhoods::IsCommunityLot(userData, house)) {
            homeHousePath = HousePath(userData, house);
            homeRuntimePath = CanonicalRuntimePath(homeHousePath);
            runtimeJson = homeRuntime.ToJson().ToString();
            departureWrites.push_back({homeHousePath, span});
            departureWrites.push_back(
                {homeRuntimePath, Base::ByteSpan(reinterpret_cast<const std::uint8_t*>(runtimeJson.data()), runtimeJson.size())});
        }
        if (neighborhood && neighborhoodPath) {
            const auto characterWrites = StageDirtyCharacterWrites(Path::GetDirectoryName(*neighborhoodPath), keep);
            departureWrites.insert(departureWrites.end(), characterWrites.begin(), characterWrites.end());
            neighborhoodBytes = neighborhood->Bytes();
            departureWrites.push_back({*neighborhoodPath, neighborhoodBytes.Span()});
        }
        if (!departureWrites.empty()) {
            AtomicSaveCommitter::Commit(profile, departureWrites);
            if (registry) registry->DirtyPeopleGuids.Clear();
        }
    }

    const auto sourceSlots = sourceWorld.PersonTypeRecordSlots;
    ScopeMap clonedScopes;
    for (const auto& [slot, scope] : sourceWorld.InteractionScopes) clonedScopes.Set(slot, scope->Clone());
    const auto [arrivalHour, arrivalMinute] = ConsumeArrivalClock(clonedScopes, targetHouse);
    const auto travelScopeKeys = CollectTravelScopeKeys(sourceSlots, clonedScopes);

    RemoveTileCursor();
    ResetAppearanceTransitions();
    if (audio) audio->Reset();
    refreshedPersonFiles.Clear();

    if (registry) {
        struct Snapshot {
            std::uint32_t Guid;
            FilePointer File;
            std::string Source;
        };
        std::vector<Snapshot> dirtySnapshots;
        for (const auto& entry : registry->Entries()) {
            if (entry->Scan != SimsEngine::Content::ObjectScan::People) continue;
            const auto isDirty = registry->DirtyPeopleGuids.Contains(entry->Guid());
            const auto missingOnDisk = !entry->Source.empty() && !Base::FileExists(entry->Source);
            if (isDirty || missingOnDisk) dirtySnapshots.push_back({entry->Guid(), entry->File, entry->Source});
        }
        auto refreshed = registry->WithRefreshedPeople(Path::Combine(userData, "Characters"));
        for (const auto& snapshot : dirtySnapshots) {
            if (refreshed->Find(snapshot.Guid)) {
                refreshed->ReplaceEntryFile(snapshot.Guid, snapshot.File, true);
            } else {
                refreshed->RegisterFile(snapshot.File, snapshot.Source, SimsEngine::Content::ObjectScan::People);
                refreshed->DirtyPeopleGuids.Add(snapshot.Guid);
            }
        }
        registry = refreshed;
        if (images) images->SetRegistry(registry);
    }

    WorldBootstrap::Options options;
    options.Language = language;
    options.IsPaused = [this] { return speed == 0; };
    options.LotKey = targetHouse;
    options.AutonomyForced = sourceWorld.AutonomyForced().value_or(false);
    options.ActiveFamilyChunkId = travellingFamilyChunkId;
    options.UserDataPath = userData;
    if (returningHome)
        options.PreloadedLot = std::make_shared<IffFile>(Base::ReadOnlyMemory(returningHome->LotBytes), destPath);
    options.ExistingRegistry = registry;
    options.PreloadedNeighborhood = neighborhood;
    auto setup = std::make_unique<WorldBootstrap>(WorldBootstrap::Load(game, destPath, options));

    house = targetHouse;
    lot = setup->Lot;
    if (setup->Registry) registry = setup->Registry;
    neighborhoodPath = setup->NeighborhoodPath;
    neighborhood = setup->Neighborhood;
    activeFamilyChunkId = setup->ActiveFamilyChunkId;
    const auto activeFamily = setup->ActiveFamily;
    const auto sourceAutonomyForced = sourceWorld.AutonomyForced();
    AdoptSetup(std::move(setup));
    (*world)[SimulationGlobal::SimlessBuildMode] = 0;
    world->SetAutonomyForced(sourceAutonomyForced);
    HydrateTypeAttributesFromNeighborhood(*world, lot, neighborhood, returningHome.has_value());
    if (travellingFamilyChunkId && pendingVacationField)
        SetInMemoryFamilyVacationField(*world, *travellingFamilyChunkId, *pendingVacationField);
    if (!isReturnHome && targetHouse >= 40 && targetHouse <= 49) {
        auto expectedFamilyNumber = activeFamily && activeFamily->FamilyNumber() > 0 ? activeFamily->FamilyNumber() : 0;
        if (expectedFamilyNumber == 0 && travellingFamilyChunkId)
            expectedFamilyNumber = static_cast<std::int16_t>(*travellingFamilyChunkId);
        std::set<int> allowedKeys(travelScopeKeys.begin(), travelScopeKeys.end());
        if (activeFamily)
            for (const auto guid : activeFamily->Members()) allowedKeys.insert(static_cast<int>(guid));
        if (request.PersonGuid != 0) allowedKeys.insert(request.PersonGuid);
        auto removedStale = false;
        for (auto* loaded : People(world->WalkOrder)) {
            const int personFamily = (*loaded)[PersonData::FamilyNumber];
            if (personFamily > 0 && expectedFamilyNumber > 0 && personFamily != expectedFamilyNumber &&
                !allowedKeys.contains(TypeKey(*loaded))) {
                world->Remove(loaded->Id);
                removedStale = true;
            }
        }
        if (removedStale) world->RefreshNeighborInteractionManager();
    }
    if (registry && !world->UiTextFile) world->UiTextFile = registry->UiText();
    AttachTutorialFlash(*world);
    ClampAwayLotEditingState(away);

    if (!isReturnHome && request.PersonGuid != 0) {
        if (auto* awayBudget = dynamic_cast<FamilyBudget*>(world->FamilyBudget)) {
            std::vector<int> restrictedKeys{request.PersonGuid};
            if (awayBudget->ActiveFamily()) {
                const auto familyMembers = awayBudget->ActiveFamily()->Members();
                for (const auto key : travelScopeKeys) {
                    if (key != request.PersonGuid && Contains(familyMembers, static_cast<std::uint32_t>(key)) &&
                        !Contains(restrictedKeys, key))
                        restrictedKeys.push_back(key);
                }
            }
            awayBudget->RestrictActivePersonKeys(restrictedKeys);
        }
        world->StoredSlotPersonId.reset();
    }

    if (!isReturnHome) {
        if (world->ActivePersonManagerPresent) {
            const auto keys = world->ActivePersonRecordKeys;
            for (const auto key : keys)
                if (key != 0) world->ScopedNeighborPersonRecordId(key);
        }
        for (const auto key : travelScopeKeys)
            if (key != 0 && key != request.PersonGuid) world->ScopedNeighborPersonRecordId(key);
    } else if (returningHome) {
        for (auto* person : People(world->WalkOrder)) SyncPersonFromNeighborRecord(*world, *person);
        InstantiateMissingFamilyMembersOnReturnHome(*world, activeFamily ? &*activeFamily : nullptr);
    }

    TransferScopes(*world, sourceSlots, clonedScopes);

    std::set<std::int16_t> updatedTravelerIds;
    for (auto* person : People(world->WalkOrder))
        if (ApplyTransferredScopeState(*world, *person)) updatedTravelerIds.insert(person->Id);

    if (returningHome) {
        std::set<int> travelerKeys(travelScopeKeys.begin(), travelScopeKeys.end());
        if (request.PersonGuid != 0) travelerKeys.insert(request.PersonGuid);
        const auto& runtime = returningHome->Runtime;
        if (runtime.PersonAnimations) {
            std::vector<PersonAnimationRuntimeSnapshot> restore;
            for (const auto& state : *runtime.PersonAnimations) {
                auto* person = dynamic_cast<XPerson*>(world->ObjectById(state.PersonId));
                if (person != nullptr && !updatedTravelerIds.contains(person->Id) &&
                    !(person->TypeRecord && travelerKeys.contains(person->TypeRecord->Key)))
                    restore.push_back(state);
            }
            RestorePersonAnimationRuntime(*world, &restore);
        }
        RestoreDialogRecords(*world, runtime.Dialogs ? &*runtime.Dialogs : nullptr);
        suspendedHomeLot.reset();
    }

    if (arrivalHour && arrivalMinute) {
        world->Clock.Restore(*arrivalHour, *arrivalMinute, 0);
        (*world)[SimulationGlobal::Hour] = static_cast<std::int16_t>(world->Clock.Hour);
        (*world)[SimulationGlobal::Minute] = static_cast<std::int16_t>(world->Clock.Minute);
        (*world)[SimulationGlobal::Second] = static_cast<std::int16_t>(world->Clock.Second);
    }

    ClearBuildHistory();
    ResetLotValuationBaseline();
    ClearCutaway();
    viewerMode = 0;
    viewLevel = 1;
    tileCursor = nullptr;
    saveDirty = returningHome.has_value() || saveDirty;
    simulationError.reset();
    if (viewerScale != 0) (*world)[SimulationGlobal::ZoomLevelSML] = viewerScale;
    (*world)[SimulationGlobal::Mode] = viewerMode;
    ClampAwayLotEditingState(away);
    InitializeFameCallbackTarget(*world);
    AttachNoticeListener(*world);
    AttachAutonomyHost(*world, house);
    selectedSim = 0;
    auto found = false;
    if (request.PersonGuid != 0) {
        for (auto* person : PanelPeople())
            if (person->TypeRecord && person->TypeRecord->Key == request.PersonGuid) {
                selectedSim = person->Id;
                found = true;
                break;
            }
    }
    if (!found) selectedSim = DefaultSelectedSimId();
    SyncSelectedSimFlags(*world, selectedSim);
    autoSpeedSaved = -1;

    const auto resumeSpeed = returningHome && returningHome->Speed > 0 ? returningHome->Speed
        : sourceSpeed > 0 ? sourceSpeed : 1;
    lastRunningSpeed = resumeSpeed;
    SetSimulationSpeed(resumeSpeed);
    if (audio) audio->PlayLotAmbience(house);

    Write(Json::Object({{"type", "lotChanged"},
                        {"house", static_cast<int>(house)},
                        {"away", away},
                        {"simless", (*world)[SimulationGlobal::SimlessBuildMode] != 0}}));
    Export();
    Write(Json::Object({{"type", "state"}, {"state", State()}}));
    return true;
}

SaveRuntimeMetadata SimulationServer::ReadSavedRuntimeMetadata(const std::string& path, Base::ByteSpan lotBytes) {
    if (!Base::FileExists(path)) return {};
    const auto bytes = Base::ReadAllBytes(path);
    const auto json = Json::Parse(std::string(bytes.begin(), bytes.end()));
    if (json.IsNull()) throw Base::InvalidDataException("Invalid native save runtime metadata.");
    auto metadata = SaveRuntimeMetadata::FromJson(json);
    if (metadata.Version < 1 || metadata.Version > 14 ||
        (metadata.Speed != 1 && metadata.Speed != 3 && metadata.Speed != 10) ||
        (metadata.Version == 1 && metadata.PersonAnimations && !metadata.PersonAnimations->empty()))
        throw Base::InvalidDataException("Unsupported native save runtime metadata.");
    if (metadata.LotSha256) {
        auto hash = Base::Sha256::ToHex(Base::Sha256::Hash(lotBytes));
        std::transform(hash.begin(), hash.end(), hash.begin(), [](unsigned char c) { return std::toupper(c); });
        if (*metadata.LotSha256 != hash) return {};
    }
    return metadata;
}

void SimulationServer::RestorePersonAnimationRuntime(World& world,
                                                     const std::vector<PersonAnimationRuntimeSnapshot>* states) {
    if (states == nullptr) return;
    std::set<std::int16_t> ids;
    for (const auto& state : *states) ids.insert(state.PersonId);
    if (ids.size() != states->size()) throw Base::InvalidDataException("Native save repeats a Sim animation state.");
    for (const auto& state : *states) {
        auto* person = dynamic_cast<XPerson*>(world.ObjectById(state.PersonId));
        if (person == nullptr)
            throw Base::InvalidDataException("Native save animation state references missing Sim " +
                                             std::to_string(state.PersonId) + ".");
        person->AnimationPlayback = state.Primary ? AvatarAnimationPlayback::RestoreState(*state.Primary) : nullptr;
        person->BackgroundAnimationPlayback =
            state.Background ? AvatarAnimationPlayback::RestoreState(*state.Background) : nullptr;
        person->CarryAnimationPlayback = state.Carry ? AvatarAnimationPlayback::RestoreState(*state.Carry) : nullptr;
        RoutePersistence::RestorePendingAnimationEvents(
            person, state.PendingAnimationEvents ? &*state.PendingAnimationEvents : nullptr);
        person->BackgroundPracticePersonState = state.BackgroundPracticePersonState;
        const PersonRouteSnapshot* route = state.Route ? &*state.Route : nullptr;
        person->AnimatorWalkingScale = RoutePersistence::RestoreAnimatorWalkingScale(state.AnimatorWalkingScale, route);
        person->AnimatorControlState = state.AnimatorControlState.value_or(3);
        person->AnimatorPoolTransitionState = state.AnimatorPoolTransitionState.value_or(0);
        person->AnimatorRouteTransitionState = state.AnimatorRouteTransitionState.value_or(0);
        person->AnimatorStateTailField198 = state.AnimatorStateTailField198.value_or(0);
        const RouteStateSnapshot* current = route != nullptr && route->Current ? &*route->Current : nullptr;
        person->AnimatorCurrentSkill = state.AnimatorCurrentSkill.value_or(
            state.Primary && state.Primary->RouteDriven && current != nullptr ? current->MotionAnimationIndex : -1);
        person->AnimatorPracticeScaleEnabled = state.AnimatorPracticeScaleEnabled.value_or(false);
        person->AnimatorGaitEntryState = state.AnimatorGaitEntryState.value_or(0);
        person->AnimatorMilliseconds = state.AnimatorMilliseconds.value_or(0);
        person->AnimatorPoolTile = state.AnimatorPoolTile.value_or(false);
        std::optional<float> motionX, motionY;
        if (current != nullptr) {
            motionX = current->MotionX;
            motionY = current->MotionY;
        } else if (route != nullptr && !route->Parents.empty()) {
            motionX = route->Parents.back().MotionX;
            motionY = route->Parents.back().MotionY;
        }
        person->AnimatorRootX = state.AnimatorRootX ? state.AnimatorRootX : motionX;
        person->AnimatorRootY = state.AnimatorRootY ? state.AnimatorRootY : motionY;
        person->AnimatorRootDirection = state.AnimatorRootDirection
            ? *state.AnimatorRootDirection
            : static_cast<float>((*person)[ObjectData::Direction]);
        person->SetAnimatorDisplacements(state.AnimatorDisplacementX.value_or(0.0f),
                                         state.AnimatorDisplacementY.value_or(0.0f),
                                         state.AnimatorDisplacementDirection.value_or(0.0f));
        person->InteractionAttachments.Clear();
        for (const auto& attachment : state.InteractionAttachments) person->InteractionAttachments.Add(attachment);
        const auto stack = world.SavedExecutionStacks.GetValueOrDefault(person->Id);
        RoutePersistence::Restore(person, stack.get(), route);
    }
}

void SimulationServer::RestoreDialogRecords(World& world, const std::vector<SavedDialogSnapshot>* dialogs) {
    if (dialogs == nullptr || dialogs->empty() || !world.DialogRecords.empty()) return;
    for (const auto& snapshot : *dialogs) {
        auto* owner = world.ObjectById(snapshot.OwnerId);
        if (owner == nullptr) continue;
        auto* icon = snapshot.IconId && *snapshot.IconId != 0 ? world.ObjectById(*snapshot.IconId) : nullptr;
        auto record = std::make_shared<SimulationDialogRecord>(
            snapshot.Token, owner, icon, snapshot.Kind, snapshot.Title, snapshot.Message, snapshot.Yes, snapshot.No,
            snapshot.Cancel, snapshot.Blocking, snapshot.AwaitsResponse);
        record->State = snapshot.State;
        record->Visible = snapshot.Visible;
        if (snapshot.ImageBitmapId != 0 && owner->TypeRecord) {
            if (const auto* scope = dynamic_cast<const SimsEngine::Content::BehaviorScope*>(owner->TypeRecord->BehaviorScope.get()))
                record->ImageFile = scope->Private;
        }
        record->ImageBitmapId = snapshot.ImageBitmapId;
        record->BookMode = snapshot.BookMode;
        world.DialogRecords.push_back(std::move(record));
    }
    world.SyncGenericSimsCall03DialogHandle();
}

// House ranges: 21-30 Downtown, 40-49 Vacation, 81-89 Superstar, 90-99 Magic Town, other community lots Unleashed.
std::string SimulationServer::ModeMusic(const std::string& mode, std::int16_t house, bool isCommunityLot) {
    const auto name = Lower(mode);
    if (name == "live") return "bkground_live";
    if (name == "options") return "bkground_option";
    if (name == "camera") return "bkground_camera";
    if (name == "buy") {
        if (house >= 40 && house <= 49) return "station_vacation";
        if (house >= 81 && house <= 89) return "station_superstar";
        if (house >= 21 && house <= 30) return "station_dtbuy";
        if ((house >= 93 && house <= 99) || (house >= 90 && house <= 99 && isCommunityLot)) return "music_magictown";
        if (house >= 90 && house <= 92) return "music_magictown_buy";
        if (isCommunityLot) return "station_unleashed";
        return "bkground_buy1";
    }
    if (name == "build") {
        if ((house >= 40 && house <= 49) || (house >= 81 && house <= 89) || (house >= 21 && house <= 30) ||
            (house >= 93 && house <= 99) || (house >= 90 && house <= 99 && isCommunityLot))
            return "";
        if (isCommunityLot) return "station_unleashed";
        if (house >= 90 && house <= 92) return "music_magictown_build";
        return "bkground_build";
    }
    return "bkground_live";
}

std::string SimulationServer::ModeMusic(const std::string& mode) const {
    return ModeMusic(mode, house, Neighborhoods::IsCommunityLot(Neighborhoods::UserData(profile), house));
}

bool SimulationServer::AutoSpeedCommunityLot() {
    const auto now = std::chrono::steady_clock::now();
    if (autoSpeedCommunityLot && autoSpeedCommunityLot->House == house &&
        now - autoSpeedCommunityLot->CheckedAt < std::chrono::seconds(1))
        return autoSpeedCommunityLot->Community;
    const auto community = Neighborhoods::IsCommunityLot(Neighborhoods::UserData(profile), house);
    autoSpeedCommunityLot = AutoSpeedLot{house, now, community};
    return community;
}

void SimulationServer::UpdateAutoSpeed(World& current) {
    if (testFixtureEnabled || house == 7 || (house >= 20 && house <= 89) || (house >= 93 && house <= 99) ||
        current[SimulationGlobal::SimlessBuildMode] != 0 || current[SimulationGlobal::IsTutorialHouseNoYes] != 0 ||
        AutoSpeedCommunityLot())
        return;

    auto anyHumanResident = false;
    auto anyAwakeOnLot = false;
    for (auto* item : current.WalkOrder) {
        auto* person = dynamic_cast<XPerson*>(item);
        if (person == nullptr || (*person)[PersonData::PersonType] != 0 || (*person)[PersonData::Gender] >= 2) continue;
        anyHumanResident = true;
        if ((*person)[ObjectData::Hidden] == 0 && person->Position.X >= 0 && person->Position.Y >= 0 &&
            (*person)[PersonData::JobData] == 0 && (*person)[PersonData::IsPersonAtWorkSchool] == 0 &&
            (*person)[Motive::SleepState] >= 0.0f) {
            anyAwakeOnLot = true;
            break;
        }
    }
    if (!anyHumanResident) return;

    if (!anyAwakeOnLot) {
        if (autoSpeedSaved < 0 && speed > 0) {
            autoSpeedSaved = speed;
            SetSimulationSpeed(10);
            lastRunningSpeed = 10;
        }
    } else if (autoSpeedSaved > -1) {
        const auto restored = autoSpeedSaved > 0 ? autoSpeedSaved : 1;
        autoSpeedSaved = -1;
        if (speed > 0) {
            SetSimulationSpeed(restored);
            lastRunningSpeed = restored;
        }
    }
}

}  // namespace SimsSimulation
