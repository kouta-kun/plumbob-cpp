#include "SimsEngine/Simulation/SavedLotObjectLoader.hpp"

#include <algorithm>
#include <bit>
#include <cstdio>
#include <iostream>
#include <unordered_map>
#include <unordered_set>

#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/Number.hpp"
#include "Base/Path.hpp"
#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/Family.hpp"
#include "SimsEngine/Formats/LotArray.hpp"
#include "SimsEngine/Formats/LotObjects.hpp"
#include "SimsEngine/Formats/SimulationState.hpp"
#include "SimsEngine/Formats/SimulatorConstants.hpp"
#include "SimsEngine/Formats/SlotTable.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "SimsEngine/Formats/TypeAttributes.hpp"
#include "SimsEngine/Simulation/FanRainwear.hpp"
#include "SimsEngine/Simulation/FanSeasons.hpp"
#include "SimsEngine/Simulation/InteractionMenus.hpp"
#include "SimsEngine/Simulation/PersonAgeCategory.hpp"
#include "SimsEngine/Simulation/PersonMotiveDecay.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/TreeRunner.hpp"
#include "SimsEngine/Simulation/WardrobeSuitService.hpp"
#include "SimsEngine/World/LotFoundation.hpp"
#include "SimsEngine/World/LotTerrain.hpp"
#include "SimsEngine/World/LotTiles.hpp"
#include "SimsEngine/World/RoomMap.hpp"

namespace SimsEngine::Simulation {

using Formats::ObjdField;
using Formats::ObjectClass;

namespace {

using EntryPointer = Content::ObjectRegistry::Entry;

std::shared_ptr<const Content::BehaviorScope> ScopeFor(Content::GlobalLibrary& library,
                                                       const Content::ObjectEntry& entry) {
    auto scope = library.ScopeOf(entry);
    if (!scope) return nullptr;
    return std::make_shared<const Content::BehaviorScope>(std::move(*scope));
}

// (short)field for each OBJD field, cut off at XObject::DefinitionCount.
std::vector<std::int16_t> DefinitionWords(const Content::ObjectEntry& entry) {
    std::vector<std::int16_t> definition(XObject::DefinitionCount);
    const auto& fields = entry.Definition.Fields();
    for (std::size_t field = 0; field < std::min(definition.size(), fields.size()); field++)
        definition[field] = static_cast<std::int16_t>(fields[field]);
    return definition;
}

template <typename T>
T ElementAtOrDefault(const std::vector<T>& values, std::size_t index) {
    return index < values.size() ? values[index] : T{};
}

// Array.CopyTo(destination, 0)
template <typename T>
void CopyTo(const std::vector<T>& source, std::vector<T>& destination) {
    if (destination.size() < source.size())
        throw Base::ArgumentException("Destination array was not long enough.");
    std::copy(source.begin(), source.end(), destination.begin());
}

std::int16_t CheckedShort(int value) {
    if (value < INT16_MIN || value > INT16_MAX) throw Base::OverflowException("Arithmetic operation overflowed.");
    return static_cast<std::int16_t>(value);
}

// {value:X8}
std::string Hex8(std::uint32_t value) {
    char text[9];
    std::snprintf(text, sizeof text, "%08X", static_cast<unsigned>(value));
    return text;
}

const char* ClassName(ObjectClass objectClass) {
    switch (objectClass) {
        case ObjectClass::Object: return "Object";
        case ObjectClass::Person: return "Person";
        case ObjectClass::MultiTileObject: return "MultiTileObject";
        case ObjectClass::Portal: return "Portal";
    }
    return "";
}

}  // namespace

const Formats::ResourceType SavedLotObjectLoader::ObjectTypesType = Formats::ResourceType::Parse("objt");
const Formats::ResourceType SavedLotObjectLoader::LotObjectsType = Formats::ResourceType::Parse("ObjM");
const Formats::ResourceType SavedLotObjectLoader::TypeAttributesType = Formats::ResourceType::Parse("TATT");
const Formats::ResourceType SavedLotObjectLoader::SlotsType = Formats::ResourceType::Parse("SLOT");
const Base::HashSet<std::int16_t> SavedLotObjectLoader::GenericSimsCallPersonRecordTypes = [] {
    Base::HashSet<std::int16_t> types;
    for (const std::int16_t type : {2, 0x200, 0x400, 0x800, 0x1000}) types.Add(type);
    return types;
}();

std::unique_ptr<SimulationWorld> SavedLotObjectLoader::Load(const Formats::IffFile& lot, const Registry& registry,
                                                            Content::GlobalLibrary& library, std::uint8_t language,
                                                            const Formats::IffFile* neighborhood) {
    const auto typeChunks = lot.OfType(ObjectTypesType);
    if (typeChunks.empty()) throw MissingChunk(lot, ObjectTypesType);
    const auto objectChunks = lot.OfType(LotObjectsType);
    if (objectChunks.empty()) throw MissingChunk(lot, LotObjectsType);
    const auto types = Formats::ObjectTypeTable::Read(lot, *typeChunks.front());
    std::unordered_map<std::uint32_t, EntryPointer> rawEntriesByGuid;
    std::unordered_map<std::uint32_t, EntryPointer> entriesByGuid;
    for (const auto& type : types.Entries()) {
        auto entry = registry->Find(type.Guid);
        rawEntriesByGuid[type.Guid] = entry;
        if (!entry) {
            if (const auto placeholderGuid = PlaceholderGuid(type)) entry = registry->Find(*placeholderGuid);
        }
        entriesByGuid[type.Guid] = entry;
    }
    const auto lookup = [](const std::unordered_map<std::uint32_t, EntryPointer>& map, std::uint32_t guid) {
        const auto found = map.find(guid);
        return found == map.end() ? EntryPointer{} : found->second;
    };
    const Formats::LotObjects::Definitions rawDefinition =
        [&rawEntriesByGuid, &lookup](std::uint32_t guid) -> std::optional<Formats::Objd> {
        const auto entry = lookup(rawEntriesByGuid, guid);
        if (!entry) return std::nullopt;
        return entry->Definition;
    };
    auto objects = Formats::LotObjects::Read(lot, *objectChunks.front(), &types, rawDefinition, true);
    const auto attributes = ReadMergedTypeAttributes(lot, neighborhood);
    const auto neighbors = ReadAdjacentNeighbors(lot, neighborhood);
    const auto familyNumbers = ReadAdjacentFamilyNumbers(lot, neighborhood);
    std::optional<Formats::SimulationState> simulationState;
    if (const auto chunks = lot.OfType(Formats::ResourceType::Parse("SIMI")); !chunks.empty())
        simulationState = Formats::SimulationState::Read(lot, *chunks.front());
    std::unordered_map<std::int16_t, const Formats::ObjectState*> decodedByType;
    for (const auto& savedObj : objects.Objects())
        if (savedObj.Decoded) decodedByType.try_emplace(savedObj.TypeIndex, &*savedObj.Decoded);
    Base::Dictionary<std::int16_t, SavedObjectClass> objectClasses;
    for (const auto& type : types.Entries()) {
        const auto rawEntry = lookup(rawEntriesByGuid, type.Guid);
        const auto rawClass = rawEntry ? Formats::LotObjects::ClassOf(rawEntry->Definition) : std::nullopt;
        const auto decoded = decodedByType.find(type.TypeIndex);
        // The class the saved state itself shows, when there is one.
        const auto infer = [&](ObjectClass otherwise) {
            const Formats::ObjectState& state = *decoded->second;
            const auto inferredClass = state.Person                                        ? ObjectClass::Person
                                       : state.MultiTile && state.MultiTile->PortalValues ? ObjectClass::Portal
                                       : state.MultiTile ? ObjectClass::MultiTileObject
                                                         : otherwise;
            const bool inferredPlaceholder = Formats::LotObjects::IsPlaceholder(type.Guid) ||
                                             (objects.Version() > 0x35 && !state.ManagerFlags);
            objectClasses.Set(type.TypeIndex, {inferredClass, inferredPlaceholder});
        };
        if (rawClass) {
            if (decoded != decodedByType.end()) {
                infer(*rawClass);
            } else {
                objectClasses.Set(type.TypeIndex, {*rawClass, Formats::LotObjects::IsPlaceholder(type.Guid)});
            }
        } else if (decoded != decodedByType.end()) {
            infer(ObjectClass::Object);
        } else if (const auto fallback = lookup(entriesByGuid, type.Guid)) {
            if (const auto fallbackClass = Formats::LotObjects::ClassOf(fallback->Definition))
                objectClasses.Set(type.TypeIndex, {*fallbackClass, Formats::LotObjects::IsPlaceholder(type.Guid)});
        }
    }
    auto world = Restore(
        objects.Objects(), types.Entries(),
        [&](std::uint32_t guid) {
            auto entry = lookup(rawEntriesByGuid, guid);
            return entry ? entry : registry->Find(guid);
        },
        [&library](const Content::ObjectEntry& entry) -> std::shared_ptr<const ITreeTable> {
            return ScopeFor(library, entry);
        },
        attributes ? &*attributes : nullptr, objects.Version(), registry, neighbors.get(),
        simulationState ? &*simulationState : nullptr, language, familyNumbers ? &*familyNumbers : nullptr);
    const int simulationVersion = simulationState ? simulationState->Version() : 0;
    world->ObjectRegistry = registry;
    world->NewCharacterName = objects.Name().value_or("");
    world->SavedLotObjects = std::make_shared<const Formats::LotObjects>(std::move(objects));
    world->SavedObjectClasses = std::move(objectClasses);
    const auto global = library.Global();
    if (global) {
        if (const auto* lotRoutingChunk = global->Find(Formats::ResourceType::Slot, 100)) {
            const auto table = Formats::SlotTable::Read(*global, *lotRoutingChunk);
            for (const auto& slot : table.Slots())
                if (slot.Type == 3) world->LotRoutingSlots.push_back(RoutingSlotRequest::FromDefinition(slot));
        }
    }
    world->PersonMotiveDecayTuning =
        global ? std::make_shared<const PersonMotiveDecayTuning>(PersonMotiveDecayTuning::Read(*global)) : nullptr;
    const auto* constantsChunk = global ? global->Find(Formats::ResourceType::Fcns, 2) : nullptr;
    const auto constants = constantsChunk != nullptr ? Formats::SimulatorConstants::Read(*global, *constantsChunk)
                                                     : Formats::SimulatorConstants::Empty();
    world->ApplySimulatorConstants(constants);
    // Applies global constants prior to room map initialization so score and lighting calculations
    // receive valid configuration values.
    world->LotTileFlags = std::make_shared<World::LotTiles>(World::LotTiles::Read(lot));
    world->LotTerrain = lot.Find(Formats::ResourceType::Parse("Arry"), 0) != nullptr
                            ? std::make_shared<World::LotTerrain>(World::LotTerrain::Read(lot))
                            : nullptr;
    world->LotFoundation = std::make_shared<World::LotFoundation>(World::LotFoundation::Read(lot));
    world->LoadRoomMaps(ReadRoomMaps(lot, simulationVersion));
    world->RefreshSavedPortalWallStyles();
    world->PlacementEligibilityGrids.Set(1, ReadPlacementEligibilityGrid(lot, simulationVersion));
    // The C# closures keep the library alive; here the caller must keep it alive as long as the world.
    SimulationWorld* target = world.get();
    Content::GlobalLibrary* source = &library;
    world->ObjectFactory = [target, registry, source, language](int guid) {
        return CreateInstance(*target, static_cast<std::uint32_t>(guid), registry, *source, language, true);
    };
    world->ObjectGroupFactory = [target, registry, source, language](int guid) {
        return CreateObjectGroup(*target, static_cast<std::uint32_t>(guid), registry, *source, language, true);
    };
    world->PlacementPreviewFactory = [target, registry, source, language](int guid) {
        return CreateInstance(*target, static_cast<std::uint32_t>(guid), registry, *source, language, false);
    };
    world->BuildCursorFactory = [target, registry, source, language](int guid) {
        return CreateInstance(*target, static_cast<std::uint32_t>(guid), registry, *source, language, false, true);
    };
    world->PlacementPreviewGroupFactory = [target, registry, source, language](int guid) {
        return CreateObjectGroup(*target, static_cast<std::uint32_t>(guid), registry, *source, language, false);
    };
    world->OffLotTransit.CaptureBaseline(*world);
    return world;
}

std::optional<std::vector<XObject*>> SavedLotObjectLoader::CreateObjectGroup(
    SimulationWorld& world, std::uint32_t guid, const Registry& registry, Content::GlobalLibrary& library,
    std::uint8_t language, bool registerSavedType) {
    const auto masterEntry = registry->Find(guid);
    if (!masterEntry || masterEntry->Definition[ObjdField::MasterId] == 0) return std::nullopt;
    if (masterEntry->Definition[ObjdField::SubIndex] != UINT16_MAX) return std::vector<XObject*>{};

    const auto masterId = masterEntry->Definition[ObjdField::MasterId];
    // OBJD SubIndex -1 (0xFFFF) is a catalog master placeholder; parts share its MasterId within the same IFF.
    std::vector<EntryPointer> allParts;
    for (const auto& entry : registry->Entries()) {
        if (entry->File == masterEntry->File && entry->Definition[ObjdField::MasterId] == masterId &&
            entry->Definition[ObjdField::SubIndex] != UINT16_MAX)
            allParts.push_back(entry);
    }
    if (allParts.empty()) return std::vector<XObject*>{};
    auto lead = std::find_if(allParts.begin(), allParts.end(), [](const EntryPointer& entry) {
        return entry->Definition[ObjdField::MtLeadObject] != 0;
    });
    if (lead == allParts.end()) {
        lead = std::find_if(allParts.begin(), allParts.end(), [](const EntryPointer& entry) {
            return entry->Definition[ObjdField::SubIndex] == 0 && entry->Definition[ObjdField::LevelOffset] == 0;
        });
    }
    const EntryPointer leadEntry = lead != allParts.end() ? *lead : allParts.front();
    std::vector<EntryPointer> orderedParts;
    orderedParts.reserve(allParts.size());
    orderedParts.push_back(leadEntry);
    for (const auto& entry : allParts)
        if (entry != leadEntry) orderedParts.push_back(entry);

    std::vector<XObject*> created;
    created.reserve(orderedParts.size());
    const auto savedTypes = world.BeginSavedObjectTypeRegistrationScope();
    try {
        XObject* root = nullptr;
        for (const auto& entry : orderedParts) {
            XObject* part =
                CreateInstance(world, entry->Guid(), registry, library, language, registerSavedType);
            if (part == nullptr)
                throw Base::InvalidDataException("Multi-tile definition " + Hex8(entry->Guid()) +
                                                 " could not be instantiated.");
            const auto subIndex = static_cast<std::uint16_t>(entry->Definition[ObjdField::SubIndex]);
            const auto offsetX = static_cast<std::int8_t>(subIndex >> 8);
            const auto offsetY = static_cast<std::uint8_t>(subIndex & 0xff);
            const auto levelOffset = static_cast<std::int16_t>(entry->Definition[ObjdField::LevelOffset]);
            std::optional<std::vector<float>> portalValues;
            if (part->RuntimeClass == ObjectClass::Portal) portalValues.emplace();
            if (root == nullptr) {
                root = part;
                root->SavedMultiTileState = Formats::MultiTileState{
                    offsetX, offsetY, levelOffset, offsetX, offsetY, levelOffset, 0, portalValues};
            } else {
                part->MultiTileMasterId = root->Id;
                part->SavedMultiTileState = Formats::MultiTileState{
                    offsetX, offsetY, levelOffset, offsetX, offsetY, levelOffset, root->Id, portalValues};
                created.back()->MultiTileNextId = part->Id;
            }
            world.Add(part);
            created.push_back(part);
        }
        if (root != nullptr)
            (*root)[ObjectData::CurrentValue] =
                static_cast<std::int16_t>(masterEntry->Definition[ObjdField::Price]);
        world.InitializeCreatedObjectGroup(created);
        if (registerSavedType) savedTypes->Commit();
        return created;
    } catch (...) {
        for (auto instance = created.rbegin(); instance != created.rend(); ++instance) world.Remove((*instance)->Id);
        return std::vector<XObject*>{};
    }
}

int SavedLotObjectLoader::InstanceAttributeCount(const Content::ObjectEntry& entry) {
    return std::max(static_cast<int>(entry.Definition[ObjdField::NumAttributes]), 8);
}

XObject* SavedLotObjectLoader::CreateInstance(SimulationWorld& world, std::uint32_t guid, const Registry& registry,
                                              Content::GlobalLibrary& library, std::uint8_t language,
                                              bool registerSavedType, bool toolObject) {
    const auto entry = registry->Find(guid);
    if (!entry) return nullptr;
    if (!toolObject && entry->Definition[ObjdField::MasterId] != 0 &&
        entry->Definition[ObjdField::SubIndex] == UINT16_MAX)
        return nullptr;
    auto objectClass = Formats::LotObjects::ClassOf(entry->Definition);
    if (!objectClass && toolObject) objectClass = ObjectClass::Object;
    if (!objectClass) return nullptr;
    auto definition = DefinitionWords(*entry);
    const std::int16_t id = world.NextObjectId();
    XObject* instance = nullptr;
    if (*objectClass == ObjectClass::Person)
        instance = world.New<XPerson>(id, std::move(definition), InstanceAttributeCount(*entry));
    else
        instance = world.New<XObject>(id, std::move(definition), InstanceAttributeCount(*entry));
    instance->RuntimeClass = *objectClass;
    instance->SetRequestKey(id);
    instance->Flags = 0x80;
    instance->DynamicSpriteFlags =
        std::vector<std::int16_t>(static_cast<std::size_t>(entry->Definition[ObjdField::NumDynamicSprites]));
    const std::uint32_t runtimeTypeAttrGuid = entry->Definition.TypeAttributesGuid();
    const int runtimeTypeAttrCount = TypeAttributeCount(*entry, runtimeTypeAttrGuid, registry);
    instance->TypeAttributes = world.GetOrCreateTypeAttributes(runtimeTypeAttrGuid, runtimeTypeAttrCount);
    RestoreSlotDefinitions(instance, *entry);
    PadSlotVector(instance);
    const auto scope = ScopeFor(library, *entry);
    const auto actionFunctions = SafeActionFunctions(*entry);
    if (registerSavedType) {
        Formats::ObjectTypeEntry type;
        type.Guid = guid;
        type.TreeValue0 = SavedTreeFingerprint(scope.get(), ElementAtOrDefault(actionFunctions, 0));
        type.TreeValue1 = SavedTreeFingerprint(scope.get(), ElementAtOrDefault(actionFunctions, 1));
        type.TypeIndex = 0;
        type.ObjectType = static_cast<std::int16_t>(entry->Definition[ObjdField::Type]);
        type.Name = entry->Definition[ObjdField::MasterId] == 0 ||
                            entry->Definition[ObjdField::SubIndex] == UINT16_MAX
                        ? entry->Chunk->Label.str()
                        : std::string();
        type.Field0x8C = static_cast<int>(
            static_cast<std::uint32_t>(ElementAtOrDefault(entry->Definition.Fields(), 70)) |
            (static_cast<std::uint32_t>(ElementAtOrDefault(entry->Definition.Fields(), 71)) << 16));
        world.RegisterSavedObjectType(type, *objectClass, scope);
    }
    const auto alternativeType = registry->FindAlternativeType(*entry);
    const auto functionEntries = SafeFunctionEntries(*entry);
    auto record = std::make_shared<TypeRecord>(static_cast<int>(guid));
    record->ObjectType = static_cast<std::int16_t>(entry->Definition[ObjdField::Type]);
    record->SubIndex = static_cast<std::int16_t>(entry->Definition[ObjdField::SubIndex]);
    record->ObjectVersion = static_cast<std::int16_t>(entry->Definition[ObjdField::ObjectVersion]);
    record->AnimatorBodyStringMode = AnimatorBodyStringMode(*entry, language);
    record->FootprintMask = entry->Definition[ObjdField::FootprintMask];
    record->Name = entry->Chunk->Label;
    record->CatalogName = SafeCatalogString(*entry, 0, language);
    record->CatalogDescription = SafeCatalogString(*entry, 1, language);
    record->FunctionTable.emplace();
    for (const auto& function : functionEntries) record->FunctionTable->push_back(function.Action);
    record->FunctionCheckTable.emplace();
    for (const auto& function : functionEntries) record->FunctionCheckTable->push_back(function.Guard);
    record->BehaviorScope = scope;
    record->Interactions = entry->HasNoMasterInteractionTable()
                               ? nullptr
                               : SafeFindInteractionTable(*entry, scope.get(), language, alternativeType);
    if (alternativeType) {
        record->AlternativeTypeKey = static_cast<int>(alternativeType->Guid());
        record->AlternativeObjectPrice =
            static_cast<std::int16_t>(alternativeType->Definition[ObjdField::Price]);
        record->AutonomyAlternativeTypeFlag =
            static_cast<std::int16_t>(alternativeType->Definition[ObjdField::BuildModeType]);
    }
    instance->TypeRecord = std::move(record);
    InitializeGenericSimsCallPersonTypeRecords(instance, registry, language);
    if (auto* person = dynamic_cast<XPerson*>(instance)) {
        person->SavedCharacter = DefaultPersonCharacter(*entry, language);
        person->AnimatorBodyStringMode = instance->TypeRecord->AnimatorBodyStringMode.value_or(0);
    }
    return instance;
}

std::vector<std::uint16_t> SavedLotObjectLoader::SafeActionFunctions(const Content::ObjectEntry& entry) {
    try {
        return entry.ActionFunctions();
    } catch (const Formats::ResourceFormatException&) {
        return {};
    }
}

std::vector<SavedLotObjectLoader::FunctionPair> SavedLotObjectLoader::SafeFunctionEntries(
    const Content::ObjectEntry& entry) {
    try {
        std::vector<FunctionPair> result;
        for (const auto& [guard, action] : entry.FunctionEntries()) result.push_back({guard, action});
        return result;
    } catch (const Formats::ResourceFormatException&) {
        return {};
    }
}

std::optional<std::string> SavedLotObjectLoader::SafeCatalogString(const Content::ObjectEntry& entry, int index,
                                                                   std::uint8_t language) {
    try {
        return entry.CatalogString(index, language);
    } catch (const Formats::ResourceFormatException&) {
        return std::nullopt;
    }
}

std::shared_ptr<const Formats::InteractionTable> SavedLotObjectLoader::SafeFindInteractionTable(
    const Content::ObjectEntry& entry, const Content::BehaviorScope* scope, std::uint8_t language,
    const std::shared_ptr<const Content::ObjectEntry>& masterFallback) {
    try {
        return entry.FindInteractionTable(scope, language, masterFallback);
    } catch (const Formats::ResourceFormatException&) {
        return nullptr;
    } catch (const Base::NotSupportedException&) {
        return nullptr;
    }
}

std::optional<std::int16_t> SavedLotObjectLoader::AnimatorBodyStringMode(const Content::ObjectEntry& entry,
                                                                         std::uint8_t language) {
    const auto id = entry.Definition[ObjdField::BodyStringsId];
    if (id == 0) return std::nullopt;
    const auto* chunk = entry.File->Find(Formats::ResourceType::Str, id);
    if (chunk == nullptr) return std::nullopt;
    try {
        const auto strings = Formats::StringTable::Read(*entry.File, *chunk).ForLanguage(language);
        std::optional<std::int16_t> mode;
        if (strings.size() > 12) mode = MapAnimatorBodyString13(strings[12]);
        if (!mode && strings.size() > 13) mode = MapAnimatorBodyString13(strings[13]);
        return mode;
    } catch (const Formats::ResourceFormatException&) {
        return std::nullopt;
    }
}

std::optional<std::int16_t> SavedLotObjectLoader::MapAnimatorBodyString13(const std::string& value) {
    // Every name matched below is ASCII, so lowering ASCII alone gives the same matches.
    std::string name(Base::Trim(value));
    for (char& c : name)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    if (name == "male") return 0;
    if (name == "female") return 1;
    if (name == "dogmale") return 2;
    if (name == "dogfemale") return 3;
    if (name == "catmale") return 4;
    if (name == "catfemale") return 5;
    return std::nullopt;
}

std::optional<Formats::PersonCharacter> SavedLotObjectLoader::DefaultPersonCharacter(
    const Content::ObjectEntry& entry, std::uint8_t language) {
    const auto id = entry.Definition[ObjdField::BodyStringsId];
    if (id == 0) return std::nullopt;
    const auto* chunk = entry.File->Find(Formats::ResourceType::Str, id);
    if (chunk == nullptr) return std::nullopt;
    std::vector<std::string> strings;
    try {
        strings = Formats::StringTable::Read(*entry.File, *chunk).ForLanguage(language);
    } catch (const Formats::ResourceFormatException&) {
        return std::nullopt;
    }
    if (strings.size() < 3) return std::nullopt;

    const auto pair = [](const std::string& value) -> Formats::PersonCharacter::Pair {
        const auto semicolon = value.find(';');
        const std::string trimmed(Base::Trim(semicolon != std::string::npos
                                                 ? std::string_view(value).substr(0, semicolon)
                                                 : std::string_view(value)));
        const auto separator = trimmed.find(',');
        if (separator == std::string::npos) return {trimmed, std::string()};
        return {std::string(Base::Trim(std::string_view(trimmed).substr(0, separator))),
                std::string(Base::Trim(std::string_view(trimmed).substr(separator + 1)))};
    };

    std::vector<Formats::PersonCharacter::Pair> parts(5);
    parts[0] = pair(strings[1]);
    parts[4] = pair(strings[2]);
    return Formats::PersonCharacter{0, 0, std::move(parts), {}, {"", "", ""}, 3, std::vector<float>(9)};
}

std::uint32_t SavedLotObjectLoader::SavedTreeFingerprint(const ITreeTable* scope, std::uint16_t root) {
    if (scope == nullptr) return 0;
    std::vector<std::uint16_t> pending;
    std::unordered_set<std::uint16_t> seen;
    pending.push_back(root);
    const auto rootTree = scope->Find(static_cast<std::int16_t>(root));
    std::uint32_t result = (rootTree ? rootTree->TreeVersion() : 0u) << 16;
    while (!pending.empty()) {
        const std::uint16_t id = pending.back();
        pending.pop_back();
        if (!seen.insert(id).second) continue;
        const auto tree = scope->Find(static_cast<std::int16_t>(id));
        if (!tree) continue;
        result += tree->TreeVersion();
        for (const auto& instruction : tree->Instructions()) {
            const auto call = static_cast<std::uint16_t>(instruction.Opcode & 0x7fff);
            if (call > 255) pending.push_back(call);
        }
    }
    return result;
}

SavedLotObjectLoader::RoomMaps SavedLotObjectLoader::ReadRoomMaps(const Formats::IffFile& lot, int simulationVersion,
                                                                  int minLevels) {
    RoomMaps result;
    const int maxLevel = std::clamp(std::max(minLevels, World::LotTiles::BuiltStories(lot)), 1,
                                    LotGeometry::MaxSupportedStories);
    for (int level = 1; level <= LotGeometry::MaxSupportedStories; level++) {
        if (level <= maxLevel
                ? (level == 1 ? World::RoomMap::HasLevel(lot, 1)
                              : World::RoomMap::HasLevel(lot, 1) || World::RoomMap::HasLevel(lot, level))
                : World::RoomMap::HasLevel(lot, level)) {
            result.Add(level, std::make_shared<World::RoomMap>(
                                  World::RoomMap::Build(lot, level, LotGeometry::LotDimension,
                                                        LotGeometry::LotDimension,
                                                        level == 1 || simulationVersion > 0x16)));
        }
    }
    return result;
}

Base::Bytes SavedLotObjectLoader::ReadPlacementEligibilityGrid(const Formats::IffFile& lot, int simulationVersion) {
    Base::Bytes result(LotGeometry::LotDimension * LotGeometry::LotDimension, 0xff);
    if (simulationVersion < 0x35) return result;
    const auto* chunk = lot.Find(Formats::ResourceType::Parse("Arry"), 10);
    if (chunk == nullptr) return result;

    const auto array = Formats::LotArray::Read(lot, *chunk);
    if (array.Rows() < LotGeometry::LotDimension || array.Width() < LotGeometry::LotDimension ||
        array.ElementSize() != 1)
        throw Base::InvalidDataException("Arry 10 eligibility grid must contain a 64 by 64 byte plane.");
    for (int x = 0; x < LotGeometry::LotDimension; x++)
        for (int y = 0; y < LotGeometry::LotDimension; y++)
            result[x * LotGeometry::LotDimension + y] = array.Element(x, y)[0];
    return result;
}

std::unique_ptr<SimulationWorld> SavedLotObjectLoader::Restore(
    const std::vector<Formats::LotObject>& savedObjects, const std::vector<Formats::ObjectTypeEntry>& savedTypes,
    const std::function<std::shared_ptr<const Content::ObjectEntry>(std::uint32_t)>& findDefinition,
    const std::function<std::shared_ptr<const ITreeTable>(const Content::ObjectEntry&)>& findBehaviorScope,
    const TypeAttributeMap* attributesByGuid, int objectManagerVersion, const Registry& typeRegistry,
    const Formats::Neighbors* savedNeighbors, const Formats::SimulationState* savedSimulationState,
    std::uint8_t language, const FamilyNumberMap* familyNumbersByGuid) {
    if (!findDefinition) throw Base::ArgumentNullException("findDefinition");
    if (!findBehaviorScope) throw Base::ArgumentNullException("findBehaviorScope");

    Base::Dictionary<std::int16_t, Formats::ObjectTypeEntry> typesByIndex;
    for (const auto& type : savedTypes)
        if (!typesByIndex.TryAdd(type.TypeIndex, type))
            throw Base::InvalidDataException("Lot object type index " + std::to_string(type.TypeIndex) +
                                             " appears more than once.");

    auto world = std::make_unique<SimulationWorld>();
    int maxSavedHeight = 2;
    for (const auto& savedObj : savedObjects) {
        if (!savedObj.Decoded) continue;
        const int h = savedObj.Decoded->Value0x110 & 0xff;
        if (h > maxSavedHeight && h <= LotGeometry::MaxSupportedStories) maxSavedHeight = h;
    }
    world->MaxIndexedLevel = maxSavedHeight;
    world->SavedSimulationState =
        savedSimulationState != nullptr ? std::make_shared<const Formats::SimulationState>(*savedSimulationState)
                                        : nullptr;
    world->SavedObjectManagerVersion = objectManagerVersion;
    if (typeRegistry) {
        for (const auto& entry : typeRegistry->Entries()) {
            if (entry->Definition[ObjdField::Type] != XPerson::PersonType) continue;
            world->PersonRecordKeys.push_back(static_cast<int>(entry->Guid()));
        }
        world->PersonRecordManagerPresent = true;
    }
    if (savedSimulationState != nullptr) {
        const auto& globals = savedSimulationState->Globals();
        for (std::size_t global = 0; global < std::min(globals.size(), world->Globals.size()); global++)
            world->Globals[global] = globals[global];
        world->UseSimulationGlobalsForCurrentDate();
        const std::int16_t hour = (*world)[SimulationGlobal::Hour];
        const std::int16_t minute = (*world)[SimulationGlobal::Minute];
        const std::int16_t second = (*world)[SimulationGlobal::Second];
        world->Clock.Restore(hour, minute, second);
        if (savedSimulationState->Version() > 0x0d)
            world->ObjectManagerRandomState = static_cast<std::uint32_t>(savedSimulationState->Field0xAC());
    } else {
        world->SetCurrentDate(SimulationDate::Initial());
    }
    (*world)[SimulationGlobal::GameEdition] =
        static_cast<std::int16_t>(typeRegistry ? typeRegistry->GameEditionMask() : 0xff);
    if (FanSeasons::IsInstalled(typeRegistry.get())) {
        (*world)[SimulationGlobal::GameEdition] =
            static_cast<std::int16_t>((*world)[SimulationGlobal::GameEdition] | FanSeasons::EditionBit);
        const auto catalog = WardrobeSuitService::FanCatalog(typeRegistry);
        const int rainwearArt = FanSeasons::RainwearArtFor(WardrobeSuitService::AppearanceNames(typeRegistry));
        const bool vacation = (typeRegistry->GameEditionMask() & 0x08) != 0;
        world->FanSeasons = std::make_shared<FanSeasons>(
            FanSeasonsOptions::Current(), rainwearArt, vacation, [catalog](XPerson* person) {
                return catalog != nullptr &&
                       FanRainwear::Resolve(FanRainwear::WearerOf(person), *catalog).has_value();
            });
        world->FanSeasons->Update(*world);
    }
    if (savedNeighbors != nullptr) {
        world->SavedNeighbors = std::make_shared<const Formats::Neighbors>(*savedNeighbors);
        RestoreNeighbors(*world, *savedNeighbors, typeRegistry, familyNumbersByGuid);
    } else if (typeRegistry) {
        RestoreCatalogNeighbors(*world, typeRegistry, familyNumbersByGuid);
    }
    std::unordered_map<int, const Formats::PersonState*> personStateByTypeIndex;
    for (const auto& savedObj : savedObjects) {
        if (savedObj.Decoded && savedObj.Decoded->Person)
            personStateByTypeIndex.try_emplace(savedObj.TypeIndex, &*savedObj.Decoded->Person);
    }
    for (const auto& [key, type] : typesByIndex) {
        world->SavedObjectTypes.Add(type.TypeIndex, type);
        world->CodeOwnerTypeGuids.Add(type.TypeIndex, type.Guid);
        auto typeEntry = findDefinition(type.Guid);
        if (!typeEntry) {
            const auto found = personStateByTypeIndex.find(type.TypeIndex);
            const auto* personState = found == personStateByTypeIndex.end() ? nullptr : found->second;
            if (const auto placeholderGuid = PlaceholderGuid(type, personState))
                typeEntry = findDefinition(*placeholderGuid);
        }
        const auto typeScope = typeEntry ? findBehaviorScope(*typeEntry) : nullptr;
        world->CodeOwnerScopes.Add(type.TypeIndex, typeScope);
        if (typeEntry) {
            const auto actionFuncs = SafeActionFunctions(*typeEntry);
            const auto tree0 = SavedTreeFingerprint(typeScope.get(), ElementAtOrDefault(actionFuncs, 0));
            const auto tree1 = SavedTreeFingerprint(typeScope.get(), ElementAtOrDefault(actionFuncs, 1));
            if (tree0 != type.TreeValue0 || tree1 != type.TreeValue1) {
                world->ChangedCodeTypeGuids.Add(type.Guid);
                Formats::ObjectTypeEntry current = type;
                current.TreeValue0 = tree0;
                current.TreeValue1 = tree1;
                world->CurrentObjectTypes.Set(type.TypeIndex, std::move(current));
            }
        }
    }
    if (typeRegistry) {
        for (const auto& registered : typeRegistry->Entries()) {
            const auto count = static_cast<std::int16_t>(registered->Definition[ObjdField::NumTypeAttributes]);
            if (count > 0 && count <= 31999) world->GetOrCreateTypeAttributes(registered->Definition.Guid(), count);
        }
    }
    if (attributesByGuid != nullptr) {
        for (const auto& [guid, attributes] : *attributesByGuid) {
            const auto target = world->GetOrCreateTypeAttributes(guid, static_cast<int>(attributes.size()));
            CopyTo(attributes, *target);
        }
    }
    std::unordered_set<std::int16_t> seenIds;
    std::vector<std::pair<XPerson*, const Formats::PersonState*>> pendingPersonStates;
    for (const auto& saved : savedObjects) {
        if (!seenIds.insert(saved.ObjectId).second)
            throw Base::InvalidDataException("Lot object id " + std::to_string(saved.ObjectId) +
                                             " appears more than once.");
        const auto* savedType = typesByIndex.Find(saved.TypeIndex);
        if (savedType == nullptr)
            throw Base::InvalidDataException("Lot object " + std::to_string(saved.ObjectId) +
                                             " refers to missing object type index " +
                                             std::to_string(saved.TypeIndex) + ".");

        auto entry = findDefinition(savedType->Guid);
        if (!entry) {
            const Formats::PersonState* savedPerson =
                saved.Decoded && saved.Decoded->Person ? &*saved.Decoded->Person : nullptr;
            if (const auto placeholderGuid = PlaceholderGuid(*savedType, savedPerson))
                entry = findDefinition(*placeholderGuid);
        }
        if (!entry)
            throw Base::InvalidDataException("Lot object " + std::to_string(saved.ObjectId) +
                                             " needs missing definition " + Hex8(savedType->Guid) +
                                             " and its placeholder.");
        const auto objectClass = Formats::LotObjects::ClassOf(entry->Definition);
        if (!objectClass) continue;

        if (!saved.Decoded)
            throw Base::InvalidDataException("Lot object " + std::to_string(saved.ObjectId) + " (" +
                                             Hex8(savedType->Guid) + ") has no decoded " + ClassName(*objectClass) +
                                             " state.");
        const Formats::ObjectState& state = *saved.Decoded;
        if (state.Values0x108.size() != 6)
            throw Base::InvalidDataException("Lot object " + std::to_string(saved.ObjectId) + " has " +
                                             std::to_string(state.Values0x108.size()) +
                                             " common position/bounds fields; expected 6.");
        if (*objectClass == ObjectClass::Person && !state.Person)
            throw Base::InvalidDataException("Lot person " + std::to_string(saved.ObjectId) +
                                             " has no person-state block.");

        auto definition = DefinitionWords(*entry);

        const int stateAttributes = static_cast<int>(state.Attributes.size());
        XObject* instance = nullptr;
        if (*objectClass == ObjectClass::Person)
            instance = world->New<XPerson>(saved.ObjectId, std::move(definition), stateAttributes);
        else
            instance = world->New<XObject>(saved.ObjectId, std::move(definition), stateAttributes);
        instance->RuntimeClass = *objectClass;
        instance->SetRequestKey(saved.ObjectId);
        const int instanceAttributeCount = InstanceAttributeCount(*entry);
        instance->Attributes = std::vector<std::int16_t>(
            static_cast<std::size_t>(std::max(instanceAttributeCount, stateAttributes)));
        CopyTo(state.Attributes, instance->Attributes);
        RestoreSlotDefinitions(instance, *entry);
        CopyTo(state.Temps, instance->Temporaries);
        CopyTo(state.Data, instance->Data);
        const int dynamicSpriteCount = static_cast<int>(entry->Definition[ObjdField::NumDynamicSprites]);
        instance->DynamicSpriteFlags = std::vector<std::int16_t>(static_cast<std::size_t>(
            std::max(dynamicSpriteCount, static_cast<int>(state.Values0x34.size()))));
        CopyTo(state.Values0x34, instance->DynamicSpriteFlags);
        instance->Slots.insert(instance->Slots.end(), state.Slots.begin(), state.Slots.end());
        PadSlotVector(instance);
        // Serialized Slots[0] is a sentinel; FootprintSlots map to Slots[1..].
        for (std::size_t footprintIndex = 0; footprintIndex < instance->FootprintSlots.size(); footprintIndex++) {
            const std::size_t relationIndex = footprintIndex + 1;
            if (relationIndex >= instance->Slots.size()) break;
            instance->FootprintSlots[footprintIndex]->OccupantObjectId = instance->Slots[relationIndex];
        }
        instance->Position = ObjectPosition{state.Values0x108[4], state.Values0x108[5], state.Value0x110};
        instance->FootprintBounds = FootprintBounds{state.Values0x108[3], state.Values0x108[2], state.Values0x108[1],
                                                    state.Values0x108[0]};
        instance->FootprintBoundsDirection = (*instance)[ObjectData::Direction];
        instance->Flags = static_cast<std::uint32_t>(state.Value0x114.value_or(0x80));
        instance->SavedStack.insert(instance->SavedStack.end(), state.Stack.begin(), state.Stack.end());
        instance->SavedStackSize = state.StackSize;
        instance->SavedMultiTileState = state.MultiTile;
        if (state.MultiTile)
            instance->MultiTileMasterId = state.MultiTile->LeadObject == saved.ObjectId ? static_cast<std::int16_t>(0)
                                                                                        : state.MultiTile->LeadObject;

        for (const auto& relationship : state.Relationships) {
            if (!relationship) continue;
            const std::int16_t target = CheckedShort(relationship->Value0x0C);
            const int count = static_cast<int>(relationship->Values.size());
            instance->Relationships.Resize(target, count);
            for (int index = 0; index < count; index++)
                instance->Relationships.Set(target, index, relationship->Values[index]);
        }

        const std::uint32_t typeAttributeGuid = entry->Definition.TypeAttributesGuid() != 0
                                                    ? entry->Definition.TypeAttributesGuid()
                                                    : savedType->Guid;
        const int typeAttributeCount = TypeAttributeCount(*entry, typeAttributeGuid, typeRegistry);
        instance->TypeAttributes = world->GetOrCreateTypeAttributes(typeAttributeGuid, typeAttributeCount);

        const auto behaviorScope = findBehaviorScope(*entry);
        const auto* resourceScope = dynamic_cast<const Content::BehaviorScope*>(behaviorScope.get());
        const auto treeTableId = entry->Definition[ObjdField::TreeTableId];
        const auto alternativeType = typeRegistry ? typeRegistry->FindAlternativeType(*entry) : nullptr;
        std::shared_ptr<const Formats::InteractionTable> interactionTable;
        if (treeTableId != 0 && !entry->HasNoMasterInteractionTable())
            interactionTable = SafeFindInteractionTable(*entry, resourceScope, language, alternativeType);
        const auto functionEntries = SafeFunctionEntries(*entry);
        auto record = std::make_shared<TypeRecord>(static_cast<int>(savedType->Guid));
        record->ObjectType = static_cast<std::int16_t>(entry->Definition[ObjdField::Type]);
        record->SubIndex = static_cast<std::int16_t>(entry->Definition[ObjdField::SubIndex]);
        record->ObjectVersion = static_cast<std::int16_t>(entry->Definition[ObjdField::ObjectVersion]);
        record->AnimatorBodyStringMode = AnimatorBodyStringMode(*entry, language);
        record->FootprintMask = entry->Definition[ObjdField::FootprintMask];
        record->Name = entry->Chunk->Label;
        record->CatalogName = SafeCatalogString(*entry, 0, language);
        record->CatalogDescription = SafeCatalogString(*entry, 1, language);
        record->FunctionTable.emplace();
        for (const auto& function : functionEntries) record->FunctionTable->push_back(function.Action);
        record->FunctionCheckTable.emplace();
        for (const auto& function : functionEntries) record->FunctionCheckTable->push_back(function.Guard);
        record->BehaviorScope = behaviorScope;
        record->Interactions = interactionTable;
        if (alternativeType) {
            record->AlternativeTypeKey = static_cast<int>(alternativeType->Guid());
            record->AlternativeObjectPrice =
                static_cast<std::int16_t>(alternativeType->Definition[ObjdField::Price]);
            record->AutonomyAlternativeTypeFlag =
                static_cast<std::int16_t>(alternativeType->Definition[ObjdField::BuildModeType]);
        }
        instance->TypeRecord = std::move(record);

        InitializeGenericSimsCallPersonTypeRecords(instance, typeRegistry, language);

        if (auto* person = dynamic_cast<XPerson*>(instance)) {
            const Formats::PersonState& personState = *state.Person;
            CopyTo(personState.PersonData, person->PersonData);
            if (personState.Values0x78C.size() != person->Motives.size())
                throw Base::InvalidDataException("Lot person " + std::to_string(saved.ObjectId) + " has " +
                                                 std::to_string(personState.Values0x78C.size()) +
                                                 " motive values; expected " +
                                                 std::to_string(person->Motives.size()) + ".");
            CopyTo(personState.Values0x78C, person->Motives);
            if (personState.Values0x7CC.size() == person->SavedPersonValues7CC.size())
                CopyTo(personState.Values0x7CC, person->SavedPersonValues7CC);
            person->SavedCharacter = personState.Character;
            const std::int16_t genderFlags = (*person)[PersonData::Gender];
            const auto recordMode = instance->TypeRecord->AnimatorBodyStringMode;
            person->AnimatorBodyStringMode =
                recordMode ? *recordMode
                : (genderFlags & 2) != 0 ? static_cast<std::int16_t>(2 + (genderFlags & 1))
                : (genderFlags & 4) != 0 ? static_cast<std::int16_t>(4 + (genderFlags & 1))
                                         : static_cast<std::int16_t>(genderFlags & 1);
            if ((genderFlags & 2) != 0 &&
                (person->AnimatorBodyStringMode < 2 || person->AnimatorBodyStringMode > 3))
                person->AnimatorBodyStringMode = static_cast<std::int16_t>(2 + (genderFlags & 1));
            else if ((genderFlags & 4) != 0 &&
                     (person->AnimatorBodyStringMode < 4 || person->AnimatorBodyStringMode > 5))
                person->AnimatorBodyStringMode = static_cast<std::int16_t>(4 + (genderFlags & 1));
            person->SavedPersonActionStorageCount = personState.Count0xAF0;
            person->SavedCurrentAction = personState.First;
            person->SavedQueuedAction = personState.Second;
            person->SavedActions.insert(person->SavedActions.end(), personState.Actions.begin(),
                                        personState.Actions.end());
            person->RestoreMotiveChanges(personState.Values);
            pendingPersonStates.emplace_back(person, &personState);
        }

        world->Add(instance);
        world->LoadedObjectInstances.Set(saved.ObjectId, instance);
        ApplyLoadedClockEligibility(*world, instance, entry->Definition.Guid(), objectManagerVersion,
                                    state.ManagerFlags);
    }

    // ObjM saves only MultiTileMasterId, so rebuild MultiTileNextId links in walk order.
    for (XObject* part : world->WalkOrder) {
        if (part->MultiTileMasterId == 0 || part->MultiTileMasterId == part->Id) continue;
        XObject* master = world->ObjectById(part->MultiTileMasterId);
        if (master == nullptr) continue;
        XObject* tail = master;
        std::unordered_set<std::int16_t> visited{master->Id};
        while (tail->MultiTileNextId != 0) {
            XObject* next = world->ObjectById(tail->MultiTileNextId);
            if (next == nullptr || !visited.insert(next->Id).second) {
                tail = nullptr;
                break;
            }
            tail = next;
        }
        if (tail != nullptr) tail->MultiTileNextId = part->Id;
    }

    for (XObject* instance : world->WalkOrder) {
        XObject* root = InteractionMenus::Target(*world, instance);
        world->InitializeAutonomyCandidate(instance, root,
                                           root->TypeRecord ? root->TypeRecord->Interactions.get() : nullptr);
    }

    for (const auto& [person, state] : pendingPersonStates) {
        if ((savedNeighbors != nullptr || typeRegistry) &&
            !Formats::LotObjects::IsPlaceholder(
                static_cast<std::uint32_t>(person->TypeRecord ? person->TypeRecord->Key : 0)))
            world->BindPersonToNeighborRecord(person);
        person->RestoreActionState(*state, *world);
    }

    for (const auto& [person, state] : pendingPersonStates) {
        for (const auto& savedReference : state->Objects) {
            XObject* target = savedReference.Object == 0 ? nullptr : world->ObjectById(savedReference.Object);
            person->SavedPersonObjectReferences.push_back(
                PersonObjectReference{savedReference.Object, target, savedReference.Value, savedReference.Flag});
            if (target != nullptr) person->InteractingObjects.push_back(target);
        }
    }

    // Restore stack frames after all objects and type scopes are registered so cross-object references resolve.
    SimulationWorld* restored = world.get();
    for (XObject* owner : world->WalkOrder) {
        if (owner->SavedStack.empty()) continue;
        RepairLegacyZeroCodeOwners(*world, owner);
        world->SavedExecutionStacks.Add(
            owner->Id, TreeRunner::RestoreSavedStack(*world, owner, [restored](std::int16_t codeOwner) {
                return restored->CodeOwnerScopes.GetValueOrDefault(codeOwner);
            }));
    }

    RestorePendingActionRequests(*world);
    RepairLegacyMissingMotiveChanges(*world);
    world->OffLotTransit.CaptureBaseline(*world);
    return world;
}

void SavedLotObjectLoader::RestorePendingActionRequests(SimulationWorld& world) {
    for (XObject* item : world.WalkOrder) {
        auto* person = dynamic_cast<XPerson*>(item);
        if (person == nullptr) continue;
        if (!person->PendingActionRequests.empty()) continue;
        XObject* activeOwner = person->CurrentActionRecord ? person->CurrentActionRecord->Owner : nullptr;
        if (activeOwner == nullptr) continue;
        const auto stack = world.SavedExecutionStacks.GetValueOrDefault(person->Id);
        if (!stack) continue;

        const int frameCount = static_cast<int>(stack->Frames.size());
        const PersonObjectReference* matchedRef = nullptr;
        for (const auto& objRef : person->SavedPersonObjectReferences) {
            if (objRef.Target == nullptr || objRef.Value <= 0 || objRef.Value > frameCount) continue;
            if (objRef.Target == activeOwner || objRef.Target == person->CurrentActionRecord->Secondary) {
                matchedRef = &objRef;
                break;
            }
        }

        if (matchedRef != nullptr && matchedRef->Target != nullptr) {
            person->PendingActionRequests.push_back(
                PersonActionRequest{matchedRef->Target, matchedRef->Value, matchedRef->Flag});
            continue;
        }

        int resolvedDepth = 0;
        for (int i = 0; i < frameCount - 1; i++) {
            const auto& frame = stack->Frames[i];
            if (frame->TreeId == 0x0119 && frame->WaitState == 1) {
                resolvedDepth = i + 2;
                break;
            }
        }

        if (resolvedDepth == 0) {
            const auto expectedTree = static_cast<std::int16_t>(person->CurrentActionRecord->ActionTree);
            const std::int16_t expectedOwner = world.ResolveCodeOwner(activeOwner);
            for (int i = 0; i < frameCount; i++) {
                const auto& frame = stack->Frames[i];
                if (frame->TreeId <= 0) continue;
                if ((expectedTree != 0 && frame->TreeId == expectedTree) ||
                    (expectedOwner != 0 && frame->CodeOwner == expectedOwner)) {
                    resolvedDepth = i + 1;
                    break;
                }
            }
        }

        if (resolvedDepth > 0)
            person->PendingActionRequests.push_back(PersonActionRequest{activeOwner, resolvedDepth, false});
    }
}

void SavedLotObjectLoader::RepairLegacyMissingMotiveChanges(SimulationWorld& world) {
    for (XObject* item : world.WalkOrder) {
        auto* person = dynamic_cast<XPerson*>(item);
        if (person == nullptr) continue;
        if (!person->MotiveChanges.empty() || (*person)[PersonData::Gender] >= 2 ||
            !world.SavedExecutionStacks.ContainsKey(person->Id))
            continue;

        const auto& current = person->CurrentActionRecord;
        XObject* lastInteracting =
            person->InteractingObjects.empty() ? nullptr : person->InteractingObjects.back();
        if ((*person)[Motive::SleepState] < 0) {
            XObject* sleepTarget = current && current->Secondary != nullptr ? current->Secondary
                                   : current && current->Owner != nullptr   ? current->Owner
                                                                            : lastInteracting;
            const auto sleepScope =
                sleepTarget != nullptr && sleepTarget->TypeRecord
                    ? std::dynamic_pointer_cast<const Content::BehaviorScope>(sleepTarget->TypeRecord->BehaviorScope)
                    : nullptr;
            if (sleepScope) {
                std::int16_t treeId = sleepScope->FindNamedTree("set motive deltas for sleep");
                if (treeId == 0) treeId = sleepScope->FindNamedTree("CT - nap motive deltas");
                if (treeId == 0) treeId = sleepScope->FindNamedTree("set nap motive deltas");
                if (treeId != 0)
                    TryRunLegacyMotiveDeltaSetup(world, person, sleepScope, treeId, sleepTarget->StackObjectKey());
            }
        } else if ((*person)[PersonData::IsPersonAtWorkSchool] != 0 && world.CareerHost != nullptr) {
            XObject* portalTarget = current && current->Owner != nullptr ? current->Owner : lastInteracting;
            const auto workScope =
                portalTarget != nullptr && portalTarget->TypeRecord
                    ? std::dynamic_pointer_cast<const Content::BehaviorScope>(portalTarget->TypeRecord->BehaviorScope)
                    : nullptr;
            if (workScope) {
                const std::string treeName = PersonAgeCategory::IsChild(person) ? "start motive deltas for school"
                                                                                : "start motives delta";
                const std::int16_t treeId = workScope->FindNamedTree(treeName);
                if (treeId != 0)
                    TryRunLegacyMotiveDeltaSetup(world, person, workScope, treeId, portalTarget->StackObjectKey());
            }
        }
    }
}

void SavedLotObjectLoader::TryRunLegacyMotiveDeltaSetup(SimulationWorld& world, XPerson* person,
                                                        const std::shared_ptr<const Content::BehaviorScope>& scope,
                                                        std::int16_t treeId, std::int16_t stackObject) {
    const auto savedTemps = person->Temporaries;
    const auto restoreTemps = [&] { CopyTo(savedTemps, person->Temporaries); };
    try {
        try {
            TreeRunner::RunWithParameters(world, person, scope, treeId, stackObject, {});
        } catch (const SimulationException&) {
        }
    } catch (...) {
        restoreTemps();
        throw;
    }
    restoreTemps();
}

void SavedLotObjectLoader::RepairLegacyZeroCodeOwners(SimulationWorld& world, XObject* owner) {
    if (world.CodeOwnerScopes.ContainsKey(0)) return;
    bool hasZeroFrame = false;
    for (const auto& frame : owner->SavedStack) {
        if (frame.Tree != UINT16_MAX && frame.CodeOwner == 0) {
            hasZeroFrame = true;
            break;
        }
    }
    if (!hasZeroFrame) return;

    const auto scopeHasTree = [&world](std::int16_t codeOwner, std::int16_t treeId) {
        const auto scope = world.CodeOwnerScopes.GetValueOrDefault(codeOwner);
        return scope && scope->Find(treeId) != nullptr;
    };

    std::int16_t currentCodeOwner = 0;
    for (std::size_t i = 0; i < owner->SavedStack.size(); i++) {
        const Formats::ObjectStackFrame& saved = owner->SavedStack[i];
        if (saved.Tree == UINT16_MAX) {
            currentCodeOwner = 0;
            continue;
        }

        if (saved.CodeOwner != 0) {
            currentCodeOwner = saved.CodeOwner;
            continue;
        }

        const auto treeId = static_cast<std::int16_t>(saved.Tree & 0x7fff);
        const int depth = static_cast<int>(i) + 1;
        std::int16_t resolved = 0;

        if (auto* person = dynamic_cast<XPerson*>(owner)) {
            for (int r = static_cast<int>(person->SavedPersonObjectReferences.size()) - 1; r >= 0; r--) {
                const auto& objRef = person->SavedPersonObjectReferences[r];
                XObject* refTarget = objRef.Target;
                if (objRef.Value != depth || refTarget == nullptr) continue;
                const std::int16_t refOwner = world.ResolveCodeOwner(refTarget);
                if (refOwner != 0 && scopeHasTree(refOwner, treeId)) {
                    resolved = refOwner;
                    break;
                }
            }
        }

        if (resolved == 0 && currentCodeOwner != 0 && scopeHasTree(currentCodeOwner, treeId))
            resolved = currentCodeOwner;

        if (resolved == 0 && saved.StackObject != 0) {
            if (XObject* stackObj = world.ObjectById(saved.StackObject)) {
                const std::int16_t stackOwner = world.ResolveCodeOwner(stackObj);
                if (stackOwner != 0 && scopeHasTree(stackOwner, treeId)) resolved = stackOwner;
            }
        }

        if (resolved != 0) {
            owner->SavedStack[i].CodeOwner = resolved;
            currentCodeOwner = resolved;
        }
    }
}

void SavedLotObjectLoader::InitializeGenericSimsCallPersonTypeRecords(XObject* instance, const Registry& typeRegistry,
                                                                      std::uint8_t language) {
    auto* person = dynamic_cast<XPerson*>(instance);
    if (person == nullptr) return;
    using Records = std::vector<GenericSimsCallPersonTypeRecord>;
    std::shared_ptr<const Records> records;
    if (typeRegistry && typeRegistry->DerivedCache && typeRegistry->DerivedCacheLanguage == language) {
        records = std::static_pointer_cast<const Records>(typeRegistry->DerivedCache);
    } else if (typeRegistry) {
        auto built = std::make_shared<Records>();
        for (const auto& entry : typeRegistry->Entries()) {
            const auto objectType = static_cast<std::int16_t>(entry->Definition[ObjdField::Type]);
            if (!GenericSimsCallPersonRecordTypes.Contains(objectType)) continue;
            const std::int16_t index = CheckedShort(static_cast<int>(built->size()) + 1);
            built->emplace_back(entry->Index, index, static_cast<int>(entry->Guid()), objectType,
                                entry->CatalogString(0, language), entry->Chunk->Label);
        }
        built->shrink_to_fit();
        records = std::move(built);
        typeRegistry->DerivedCache = records;
        typeRegistry->DerivedCacheLanguage = language;
    }
    person->GenericSimsCallPersonTypeRecords = records;

    person->GenericSimsCallPersonTypeRecordIndex = 0;
    if (!records || !instance->TypeRecord) return;
    for (const auto& record : *records) {
        if (record.TypeRecordKey == instance->TypeRecord->Key) {
            if (record.Index > 0) person->GenericSimsCallPersonTypeRecordIndex = record.Index;
            break;
        }
    }
}

std::shared_ptr<Formats::IffFile> SavedLotObjectLoader::OpenAdjacentNeighborhoodFile(const Formats::IffFile& lot) {
    if (Base::Trim(lot.Source()).empty()) return nullptr;
    const auto houses = Base::Path::GetDirectoryName(Base::GetFullPath(lot.Source()));
    const auto neighborhood = houses ? Base::Path::GetDirectoryName(*houses) : std::nullopt;
    std::optional<std::string> path;
    if (neighborhood) path = Base::Path::Combine(*neighborhood, "Neighborhood.iff");
    if (path && !Base::FileExists(*path))
        path = Base::Path::Combine(Base::Path::Combine(*neighborhood, "UserData"), "Neighborhood.iff");
    if ((!path || !Base::FileExists(*path)) && houses) path = Base::Path::Combine(*houses, "Neighborhood.iff");
    if (!path || !Base::FileExists(*path)) return nullptr;
    return std::make_shared<Formats::IffFile>(Formats::IffFile::Open(*path));
}

int SavedLotObjectLoader::TypeAttributeCount(const Content::ObjectEntry& entry, std::uint32_t typeAttributeGuid,
                                             const Registry& registry) {
    auto count = static_cast<std::int16_t>(entry.Definition[ObjdField::NumTypeAttributes]);
    if (count < 0 || count > 31999) count = 0;
    if (registry && typeAttributeGuid != 0 && typeAttributeGuid != entry.Definition.Guid()) {
        if (const auto proxyEntry = registry->Find(typeAttributeGuid)) {
            const auto proxyCount =
                static_cast<std::int16_t>(proxyEntry->Definition[ObjdField::NumTypeAttributes]);
            if (proxyCount > 0 && proxyCount <= 31999 && proxyCount > count) count = proxyCount;
        }
    }
    return count > 0 ? count : entry.Definition[ObjdField::NumAttributes];
}

std::optional<SavedLotObjectLoader::TypeAttributeMap> SavedLotObjectLoader::ReadMergedTypeAttributes(
    const Formats::IffFile& lot, const Formats::IffFile* neighborhood) {
    std::optional<TypeAttributeMap> merged;
    std::shared_ptr<Formats::IffFile> opened;
    const Formats::IffFile* neighborhoodFile = neighborhood;
    if (neighborhoodFile == nullptr) {
        opened = OpenAdjacentNeighborhoodFile(lot);
        neighborhoodFile = opened.get();
    }
    const auto findAttributes = [](const Formats::IffFile& file) -> const Formats::IffChunk* {
        if (const auto* chunk = file.Find(TypeAttributesType, 1)) return chunk;
        const auto chunks = file.OfType(TypeAttributesType);
        return chunks.empty() ? nullptr : chunks.front();
    };
    const auto merge = [&merged](const Formats::IffFile& file, const Formats::IffChunk& chunk) {
        const auto read = Formats::TypeAttributes::Read(file, chunk);
        for (const auto& [guid, values] : read.AttributesByGuid()) merged->Set(guid, values);
    };
    if (neighborhoodFile != nullptr) {
        if (const auto* neighborhoodChunk = findAttributes(*neighborhoodFile)) {
            merged.emplace();
            merge(*neighborhoodFile, *neighborhoodChunk);
        }
    }

    if (const auto* lotChunk = findAttributes(lot)) {
        if (!merged) merged.emplace();
        merge(lot, *lotChunk);
    }

    return merged;
}

std::shared_ptr<Formats::Neighbors> SavedLotObjectLoader::ReadAdjacentNeighbors(
    const Formats::IffFile& lot, const Formats::IffFile* neighborhood) {
    std::shared_ptr<Formats::IffFile> opened;
    const Formats::IffFile* file = neighborhood;
    if (file == nullptr) {
        opened = OpenAdjacentNeighborhoodFile(lot);
        file = opened.get();
    }
    if (file == nullptr) return nullptr;
    const auto chunks = file->OfType(Formats::ResourceType::Parse("NBRS"));
    if (chunks.empty()) return nullptr;
    auto neighbors = std::make_shared<Formats::Neighbors>(
        Formats::Neighbors::ReadRecoveringSupportedPrefix(*file, *chunks.front()));
    if (!neighbors->IsComplete()) {
        std::cerr << "Native load: recovered " << neighbors->CompleteSlotPrefix()
                  << " complete slots from malformed neighbor roster in " << file->Source()
                  << "; remaining slots are unknown and the roster will not be saved.\n";
    }
    return neighbors;
}

std::optional<SavedLotObjectLoader::FamilyNumberMap> SavedLotObjectLoader::ReadAdjacentFamilyNumbers(
    const Formats::IffFile& lot, const Formats::IffFile* neighborhood) {
    std::shared_ptr<Formats::IffFile> opened;
    const Formats::IffFile* file = neighborhood;
    if (file == nullptr) {
        opened = OpenAdjacentNeighborhoodFile(lot);
        file = opened.get();
    }
    if (file == nullptr) return std::nullopt;

    FamilyNumberMap result;
    for (const auto* chunk : file->OfType(Formats::ResourceType::Parse("FAMI"))) {
        if (chunk->Id == 0) continue;
        const auto family = Formats::Family::Read(*file, *chunk);
        for (const auto member : family.Members()) result.Set(member, chunk->Id);
    }
    return result;
}

void SavedLotObjectLoader::RestoreNeighbors(SimulationWorld& world, const Formats::Neighbors& savedNeighbors,
                                            const Registry& registry, const FamilyNumberMap* familyNumbersByGuid) {
    world.NeighborRosterComplete = savedNeighbors.IsComplete();
    world.CompleteNeighborSlotPrefix = savedNeighbors.CompleteSlotPrefix();
    std::unordered_map<int, const Formats::Neighbor*> bySlot;
    bySlot.reserve(savedNeighbors.Entries().size());
    for (const auto& savedNeighbor : savedNeighbors.Entries()) bySlot.try_emplace(savedNeighbor.Slot, &savedNeighbor);
    for (int slot = 0; slot < savedNeighbors.SlotCount(); slot++) {
        const auto found = bySlot.find(slot);
        if (found == bySlot.end()) {
            world.NeighborWalkOrder.push_back(nullptr);
            continue;
        }
        const Formats::Neighbor& saved = *found->second;

        const auto entry = registry ? registry->Find(saved.Guid) : nullptr;
        if (registry && !entry) {
            world.NeighborWalkOrder.push_back(nullptr);
            continue;
        }
        std::vector<std::int16_t> definition;
        if (entry) {
            for (const auto value : entry->Definition.Fields())
                definition.push_back(static_cast<std::int16_t>(value));
        }
        auto neighbor = std::make_shared<NeighborState>(saved.NeighborId, std::move(definition));
        neighbor->Name = saved.Name;
        neighbor->TypeRecordKey = static_cast<int>(saved.Guid);
        neighbor->PersonRecordVersion = !saved.PersonData ? 0 : saved.RecordVersion;
        if (entry) neighbor->FriendEligibilityObjectFlagsB4 = entry->Scan == Content::ObjectScan::People ? 4u : 0u;
        neighbor->RelationshipsChangedFlag24 = true;
        if (saved.PersonData)
            std::copy_n(saved.PersonData->begin(), std::min(saved.PersonData->size(), neighbor->PersonData.size()),
                        neighbor->PersonData.begin());
        // FAMI membership is authoritative over saved NBRS PersonData.FamilyNumber, which can be stale.
        if (familyNumbersByGuid != nullptr) {
            const int* familyNumber = familyNumbersByGuid->Find(saved.Guid);
            neighbor->PersonData.at(static_cast<std::size_t>(PersonData::FamilyNumber)) =
                familyNumber != nullptr ? static_cast<std::int16_t>(*familyNumber) : static_cast<std::int16_t>(0);
        }
        for (const auto& [otherId, values] : saved.Relationships) {
            const std::int16_t targetId = CheckedShort(otherId);
            const int count = static_cast<int>(values.size());
            neighbor->Relationships.Resize(targetId, count);
            for (int index = 0; index < count; index++) neighbor->Relationships.Set(targetId, index, values[index]);
        }
        world.Neighbors.Set(saved.NeighborId, neighbor);
        world.NeighborWalkOrder.push_back(neighbor);
    }

    if (registry && world.NeighborRosterComplete) RestoreCatalogNeighbors(world, registry, familyNumbersByGuid);
}

void SavedLotObjectLoader::RestoreCatalogNeighbors(SimulationWorld& world, const Registry& registry,
                                                   const FamilyNumberMap* familyNumbersByGuid) {
    for (const auto& entry : registry->Entries()) {
        const auto objectType = static_cast<std::int16_t>(entry->Definition[ObjdField::Type]);
        if (!GenericSimsCallPersonRecordTypes.Contains(objectType)) continue;
        if (entry->Definition[ObjdField::MasterId] != 0 && entry->Definition[ObjdField::SubIndex] != UINT16_MAX)
            continue;
        if (entry->Definition[ObjdField::Disabled] != 0) continue;

        const int key = static_cast<int>(entry->Guid());
        if (std::any_of(world.NeighborWalkOrder.begin(), world.NeighborWalkOrder.end(),
                        [key](const std::shared_ptr<NeighborState>& existing) {
                            return existing && existing->TypeRecordKey == key;
                        }))
            continue;

        int slot = -1;
        for (int i = 0; i < static_cast<int>(world.NeighborWalkOrder.size()); i++) {
            if (!world.NeighborWalkOrder[i] && !world.Neighbors.ContainsKey(CheckedShort(i + 1))) slot = i;
        }
        if (slot < 0) {
            slot = static_cast<int>(world.NeighborWalkOrder.size());
            world.NeighborWalkOrder.push_back(nullptr);
        }
        while (world.Neighbors.ContainsKey(CheckedShort(slot + 1))) {
            slot = static_cast<int>(world.NeighborWalkOrder.size());
            world.NeighborWalkOrder.push_back(nullptr);
        }

        const std::int16_t neighborId = CheckedShort(slot + 1);
        std::vector<std::int16_t> definition;
        for (const auto value : entry->Definition.Fields()) definition.push_back(static_cast<std::int16_t>(value));
        auto neighbor = std::make_shared<NeighborState>(neighborId, std::move(definition));
        neighbor->TypeRecordKey = key;
        neighbor->FriendEligibilityObjectFlagsB4 = entry->Scan == Content::ObjectScan::People ? 4u : 0u;
        neighbor->RelationshipsChangedFlag24 = true;
        if (familyNumbersByGuid != nullptr) {
            if (const int* familyNumber = familyNumbersByGuid->Find(entry->Guid()))
                neighbor->PersonData.at(static_cast<std::size_t>(PersonData::FamilyNumber)) =
                    static_cast<std::int16_t>(*familyNumber);
        }
        world.Neighbors.Set(neighborId, neighbor);
        world.NeighborWalkOrder[slot] = neighbor;
    }
}

void SavedLotObjectLoader::ApplyLoadedClockEligibility(SimulationWorld& world, XObject* instance,
                                                       std::uint32_t effectiveGuid, int version,
                                                       std::optional<int> savedFlags) {
    if (version <= 0x35) return;

    const int position = instance->ClockManagerIndex - 1;
    if (position < 0 || position >= static_cast<int>(world.ClockManager.Entries.size()))
        throw Base::ArgumentOutOfRangeException("Index was out of range.");
    SimulationClockManagerEntry& entry = *world.ClockManager.Entries[position];
    std::uint32_t flags = Formats::LotObjects::IsPlaceholder(effectiveGuid)
                              ? entry.Flags | 0x00010000u
                              : static_cast<std::uint32_t>(savedFlags.value_or(static_cast<int>(entry.Flags)));

    if (version < 0x39) {
        flags &= 0x0000ffff;
        flags |= 0x00010000;
    }

    entry.Flags = flags;
}

Formats::ResourceFormatException SavedLotObjectLoader::MissingChunk(const Formats::IffFile& lot,
                                                                    Formats::ResourceType type) {
    return Formats::ResourceFormatException(lot.Source(), type.ToString(), 0,
                                            "required saved-lot chunk is missing");
}

void SavedLotObjectLoader::PadSlotVector(XObject* instance) {
    const std::size_t length = 1 + instance->FootprintSlots.size();
    while (instance->Slots.size() < length) instance->Slots.push_back(0);
}

void SavedLotObjectLoader::RestoreSlotDefinitions(XObject* instance, const Content::ObjectEntry& entry) {
    RestoreObjectSlotDefinitions(instance, entry);
    if (dynamic_cast<XPerson*>(instance) == nullptr) return;
    for (const int heightCode : {6, 0, 1, 1, 1}) {
        auto footprint = std::make_shared<ObjectFootprintSlot>();
        footprint->HeightCode = heightCode;
        instance->FootprintSlots.push_back(std::move(footprint));
    }
    if (instance->RuntimeSlots.empty()) {
        auto slot = std::make_shared<ObjectRuntimeSlot>();
        slot->WriteWord(0x08, std::bit_cast<int>(2.0f));
        slot->WriteWord(0x0c, -1);
        slot->WriteWord(0x14, -1);
        instance->RuntimeSlots.push_back(std::move(slot));
    }
}

void SavedLotObjectLoader::RestoreObjectSlotDefinitions(XObject* instance, const Content::ObjectEntry& entry) {
    const auto slotsId = entry.Definition[ObjdField::SlotsId];
    if (slotsId == 0) return;
    const Formats::IffChunk* chunk = nullptr;
    for (const auto* candidate : entry.File->OfType(SlotsType)) {
        if (candidate->Id == slotsId) {
            chunk = candidate;
            break;
        }
    }
    if (chunk == nullptr) return;
    std::optional<Formats::SlotTable> table;
    try {
        table = Formats::SlotTable::Read(*entry.File, *chunk);
    } catch (const Formats::ResourceFormatException&) {
        return;
    }
    const auto& slots = table->Slots();
    for (std::size_t slotIndex = 0; slotIndex < slots.size(); slotIndex++) {
        const auto& slot = slots[slotIndex];
        instance->DefinitionSlots.push_back(slot);
        switch (slot.Type) {
            case 0:
                instance->FootprintSlots.push_back(ObjectFootprintSlot::FromDefinition(slot));
                break;
            case 1:
                instance->RuntimeSlots.push_back(
                    ObjectRuntimeSlot::FromObjectSlot(slot, static_cast<int>(slotIndex)));
                break;
            case 3:
                instance->RoutingSlots.push_back(RoutingSlotRequest::FromDefinition(slot));
                break;
        }
    }
}

std::optional<std::uint32_t> SavedLotObjectLoader::PlaceholderGuid(const Formats::ObjectTypeEntry& type,
                                                                   const Formats::PersonState* person) {
    if (type.ObjectType != 2) return 0x3C08965F;
    if (type.Guid == 0x4A70DF92 || static_cast<std::uint32_t>(type.Field0x8C) == 0x4A70DF92) return 0x4A70DF92;
    if (type.Guid == 0x7BEA0977 || static_cast<std::uint32_t>(type.Field0x8C) == 0x7BEA0977) return 0x7BEA0977;
    if (person != nullptr && person->PersonData.size() > static_cast<std::size_t>(PersonData::Gender)) {
        const std::int16_t gender = person->PersonData[static_cast<std::size_t>(PersonData::Gender)];
        if ((gender & 2) != 0) return 0x4A70DF92;
        if ((gender & 4) != 0) return 0x7BEA0977;
    }
    return 0x7FD96B54;
}

}  // namespace SimsEngine::Simulation
