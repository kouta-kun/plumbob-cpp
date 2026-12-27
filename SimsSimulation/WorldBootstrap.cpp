#include "SimsSimulation/WorldBootstrap.hpp"
#include "Base/MemMark.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <set>

#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/Number.hpp"
#include "Base/Path.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Formats/FarArchive.hpp"
#include "SimsEngine/Formats/ObjectTypeTable.hpp"
#include "SimsEngine/Formats/ResourceReader.hpp"
#include "SimsEngine/Formats/SimulationState.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "SimsEngine/Simulation/SavedLotObjectLoader.hpp"
#include "SimsEngine/Simulation/TutorialEvents.hpp"
#include "SimsSimulation/AvatarAnimations.hpp"
#include "SimsSimulation/AvatarSceneGeometry.hpp"
#include "SimsSimulation/NeighborhoodEdits.hpp"
#include "SimsSimulation/Neighborhoods.hpp"
#include "SimsSimulation/SimCareerCatalog.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Formats;
using namespace SimsEngine::Simulation;
using SimsEngine::Content::GlobalLibrary;
using SimsEngine::Content::ObjectRegistry;

namespace {

constexpr std::int16_t LastMaxisCareer = 21;
constexpr int VillageControllerGuid = static_cast<int>(0xDDEBF1B8);
constexpr int VillageNpcControllerGuid = static_cast<int>(0xC2F1EBCE);
constexpr int NeighborhoodPedMarkerGuid = static_cast<int>(0x3F79F92C);
constexpr int VisitorTrolleyGuid = 0x5DA82330;
constexpr int HelpSystemGuid = static_cast<int>(0x8963D7C1);
constexpr int DowntownHelpSystemGuid = static_cast<int>(0xF9EDB066);
constexpr int MagicHelpSystemGuid = static_cast<int>(0xD557147B);
constexpr int StudioTownHelpSystemGuid = static_cast<int>(0x96149594);
constexpr int NeighborhoodHelpSystemGuid = 0x69347D77;
constexpr int VacationHelpSystemGuid = 0x48EEAD1C;
constexpr int HelpSystemLotLoadedAttribute = 26;

// The process-wide caches are keyed without regard to case.
template <typename T>
using PathCache = std::map<std::string, T, Base::OrdinalIgnoreCaseLess>;
std::mutex cacheLock;

bool EndsWith(std::string_view value, std::string_view suffix) {
    return value.size() >= suffix.size() && Base::EqualsOrdinalIgnoreCase(value.substr(value.size() - suffix.size()), suffix);
}

int KeyOf(const XObject* item) { return item->TypeRecord ? item->TypeRecord->Key : 0; }

bool ContainsKey(const SimulationWorld& world, int key) {
    return std::any_of(world.WalkOrder.begin(), world.WalkOrder.end(), [key](const XObject* item) { return KeyOf(item) == key; });
}

std::vector<XPerson*> People(const SimulationWorld& world) {
    std::vector<XPerson*> people;
    for (XObject* item : world.WalkOrder)
        if (auto* person = dynamic_cast<XPerson*>(item)) people.push_back(person);
    return people;
}

void WarmSemiGlobals(GlobalLibrary& library) {
    if (!library.Folder() || !Base::Directory::Exists(*library.Folder())) return;
    auto paths = Base::Directory::EnumerateFiles(*library.Folder());
    std::stable_sort(paths.begin(), paths.end(), Base::OrdinalIgnoreCaseLess());
    for (const auto& path : paths) {
        if (EndsWith(path, ".far")) {
            const auto archive = FarArchive::Open(path);
            for (const auto& entry : archive->Entries()) {
                std::string name(entry.Name);
                std::replace(name.begin(), name.end(), '\\', '/');
                name = Base::Path::GetFileName(name);
                if (EndsWith(name, ".iff")) library.Load(name);
            }
        } else if (EndsWith(path, ".iff")) {
            library.Load(Base::Path::GetFileName(path));
        }
    }
}

std::shared_ptr<const IffFile> ReadGlobalSprites(const std::string& gameRoot) {
    std::vector<std::string> folders;
    if (Base::Directory::Exists(gameRoot)) {
        for (const auto& path : Base::Directory::EnumerateDirectories(gameRoot)) {
            if (!Base::EqualsOrdinalIgnoreCase(Base::Path::GetFileName(path), "GameData")) continue;
            folders.push_back(path);
            break;
        }
    }
    folders.push_back(gameRoot);
    for (const auto& folder : folders) {
        for (const auto& file : Base::Directory::EnumerateFiles(folder)) {
            if (Base::EqualsOrdinalIgnoreCase(Base::Path::GetFileName(file), "Sprites.iff"))
#ifdef _EE
                // Speech and thought balloons' art: read a picture at a time, when one is first drawn.
                return std::make_shared<const IffFile>(IffFile::OpenLazyReadOnly(file));
#else
                return std::make_shared<const IffFile>(IffFile::Open(file));
#endif
        }
    }
    return nullptr;
}

std::shared_ptr<const IffFile> LoadGlobalSprites(const std::string& gameRoot) {
    static PathCache<std::shared_ptr<const IffFile>> cache;
    const auto key = Base::GetFullPath(gameRoot);
    const std::lock_guard lock(cacheLock);
    if (const auto cached = cache.find(key); cached != cache.end()) return cached->second;
    auto loaded = ReadGlobalSprites(gameRoot);
    if (loaded) cache.emplace(key, loaded);
    return loaded;
}

void RetireMissingCareers(SimulationWorld& world) {
    auto* careers = world.CareerHost;
    if (careers == nullptr) return;
    for (XPerson* person : People(world)) {
        if ((*person)[PersonData::JobType] <= LastMaxisCareer || careers->CareerExists((*person)[PersonData::JobType])) continue;
        for (const auto field : {PersonData::JobType, PersonData::JobPromotionLevel, PersonData::JobPerformance}) (*person)[field] = 0;
        if (auto* neighbor = world.Neighbors.Find((*person)[PersonData::NeighborId])) {
            for (const auto field : {PersonData::JobType, PersonData::JobPromotionLevel, PersonData::JobPerformance})
                (*neighbor)->PersonData.at(static_cast<std::size_t>(field)) = 0;
        }
    }
}

int ParseHouseNumber(const std::string& path) {
    const auto name = Base::Path::GetFileNameWithoutExtension(path);
    if (name.size() < 5 || !Base::EqualsOrdinalIgnoreCase(name.substr(0, 5), "House")) return 0;
    return Base::TryParseInt32(std::string_view(name).substr(5)).value_or(0);
}

void RunLoadEntry(SimulationWorld& world, XObject* item) {
    const int guid = KeyOf(item);
    if (guid == HelpSystemGuid || !SimulationWorld::HasFunction(item, 2)) return;
    world.RunFunctionToCompletion(item, 2);
    // BHAV 4157 wakes Idle(30/100) for lot entry, but also sets MyAttribute[26]=1 so pre-EP6 controllers re-fire after Idle(20000).
    const bool expansionHelp = guid == DowntownHelpSystemGuid || guid == MagicHelpSystemGuid || guid == StudioTownHelpSystemGuid ||
                               guid == NeighborhoodHelpSystemGuid || guid == VacationHelpSystemGuid;
    if (expansionHelp && item->Attributes.size() > HelpSystemLotLoadedAttribute) item->Attributes[HelpSystemLotLoadedAttribute] = 0;
}

void PruneCommunityOnlyObjectsOnNonCommunityLot(SimulationWorld& world) {
    const auto lotNumber = static_cast<std::int16_t>(world.ActiveLotNumber);
    if (lotNumber <= 0 || world.StateClass(lotNumber) == 2 || (lotNumber >= 93 && lotNumber <= 98)) return;

    std::vector<std::int16_t> staleIds;
    for (const XObject* item : world.WalkOrder) {
        const int key = KeyOf(item);
        if (key == VillageControllerGuid || key == VillageNpcControllerGuid || key == NeighborhoodPedMarkerGuid || key == VisitorTrolleyGuid)
            staleIds.push_back(item->Id);
    }
    for (const auto id : staleIds) world.KillObject(id);
}

}  // namespace

std::shared_ptr<GlobalLibrary> WorldBootstrap::GetOrLoadGlobalLibrary(const std::string& gameRoot) {
    static PathCache<std::shared_ptr<GlobalLibrary>> cache;
    const auto key = Base::GetFullPath(gameRoot);
    const std::lock_guard lock(cacheLock);
    if (const auto cached = cache.find(key); cached != cache.end()) return cached->second;
    auto library = GlobalLibrary::Open(key);
    WarmSemiGlobals(*library);
    cache.emplace(key, library);
    return library;
}

std::shared_ptr<CareerCatalog> WorldBootstrap::GetOrLoadCareers(const std::string& gameRoot) {
    static PathCache<std::shared_ptr<CareerCatalog>> cache;
    const auto key = Base::GetFullPath(gameRoot);
    const std::lock_guard lock(cacheLock);
    if (const auto cached = cache.find(key); cached != cache.end()) return cached->second;
    auto loaded = SimCareerCatalog::Load(gameRoot);
    if (!loaded) return nullptr;
    auto shared = std::make_shared<CareerCatalog>(std::move(*loaded));
    cache.emplace(key, shared);
    return shared;
}

WorldBootstrap WorldBootstrap::Load(const std::string& gameRoot, const std::string& lotPath, const Options& options) {
    const bool profile = std::getenv("SIMS_PROFILE") != nullptr;
    auto stageStarted = std::chrono::steady_clock::now();
    const auto mark = [&](const std::string& stage) {
        Base::MemMark(("bootstrap: " + stage).c_str());
        if (!profile) return;
        const auto now = std::chrono::steady_clock::now();
        std::fprintf(stderr, "Native load: %s %.0f ms\n", stage.c_str(),
                     std::chrono::duration<double, std::milli>(now - stageStarted).count());
        stageStarted = now;
    };

    const std::uint8_t language = options.Language;
    const auto fullLotPath = Base::GetFullPath(lotPath);
    std::string userData;
    if (options.UserDataPath) {
        userData = Base::GetFullPath(*options.UserDataPath);
    } else {
        const auto houses = Base::Path::GetDirectoryName(fullLotPath);
        const auto parent = houses ? Base::Path::GetDirectoryName(*houses) : std::nullopt;
        if (!parent) throw Base::InvalidDataException("Cannot locate profile UserData for " + lotPath + ".");
        userData = *parent;
    }

    WorldBootstrap result;
    result.Registry = options.ExistingRegistry
                          ? options.ExistingRegistry
                          : ObjectRegistry::Scan(gameRoot, options.PeopleFolder.value_or(Base::Path::Combine(userData, "Characters")));
    auto& registry = *result.Registry;
    mark("object registry scan (" + std::to_string(registry.Entries().size()) + " entries)");
    if (std::getenv("SIMS_MEM_TRACE")) {
        std::set<const IffFile*> files;
        std::size_t chunks = 0, lazy = 0, ownedChunks = 0, ownedBytes = 0, lazyBytes = 0;
        for (const auto& entry : registry.Entries())
            if (files.insert(entry->File.get()).second) {
                chunks += entry->File->Chunks().size();
                for (const auto& chunk : entry->File->Chunks()) {
                    if (chunk.OwnsBytes()) ownedChunks++, ownedBytes += static_cast<std::size_t>(chunk.BodyLength());
                    else lazy++, lazyBytes += static_cast<std::size_t>(chunk.BodyLength());
                }
            }
        std::fprintf(stderr, "MEMMARK registry: %zu entries, %zu distinct IFF files, %zu chunks (sizeof IffChunk %zu, ObjectEntry %zu)\n",
                     registry.Entries().size(), files.size(), chunks, sizeof(IffChunk), sizeof(SimsEngine::Content::ObjectEntry));
        std::fprintf(stderr, "MEMMARK registry chunks: %zu own their bytes (%.1f MB of body), %zu read on demand (%.1f MB on disk)\n", ownedChunks,
                     static_cast<double>(ownedBytes) / 1048576.0, lazy, static_cast<double>(lazyBytes) / 1048576.0);
    }
    result.Library = GetOrLoadGlobalLibrary(gameRoot);
    auto& library = *result.Library;
    if (std::getenv("SIMS_EXIT_AFTER_REGISTRY")) {
        std::fflush(nullptr);
        std::exit(0);  // heap profiling of the registry scan alone (exit, not _Exit: the profiler flushes at exit)
    }
    mark("global library open");
#ifdef _EE
    // A saved lot is mostly its two thumbnails, which only a save wants (copying them).
    const auto openLot = [&] { return IffFile::OpenDeferring(fullLotPath, ResourceType::Bmp); };
#else
    const auto openLot = [&] { return IffFile::Open(fullLotPath); };
#endif
    FilePointer lot = options.PreloadedLot ? options.PreloadedLot : std::make_shared<const IffFile>(openLot());
    SimulationWorld::ByShort<SimulationWorld::GuidRemap> remappedByTypeIndex;
    if (options.ObjectMigrations != nullptr && options.ObjectMigrations->Count() > 0) {
        const auto tables = lot->OfType(ResourceType::Parse("objt"));
        if (!tables.empty()) {
            const IffChunk& objtChunk = *tables.front();
            const auto table = ObjectTypeTable::Read(*lot, objtChunk);
            std::vector<ObjectTypeEntry> updatedEntries;
            for (const auto& entry : table.Entries()) {
                const auto* toGuid = options.ObjectMigrations->Find(entry.Guid);
                auto updated = entry;
                if (toGuid != nullptr && registry.Find(*toGuid)) {
                    remappedByTypeIndex.Set(entry.TypeIndex, {entry.Guid, *toGuid});
                    updated.Guid = *toGuid;
                    updated.TreeValue0 = 0xFFFFFFFF;
                    updated.TreeValue1 = 0xFFFFFFFF;
                }
                updatedEntries.push_back(std::move(updated));
            }
            if (remappedByTypeIndex.Count() > 0) {
                const auto data = objtChunk.Data();
                const auto body = data.Span();
                const bool swap = !body.empty() && body[0] != 0;
                const std::string tag = body.size() >= 12 ? std::string(body.begin() + 8, body.begin() + 12) : "tjbo";
                lot = std::make_shared<const IffFile>(lot->WithChunkDataResized(
                    objtChunk.Type, objtChunk.Id, Base::ReadOnlyMemory(table.Write(swap, tag, &updatedEntries))));
            }
        }
    }
    result.Lot = lot;
    mark("lot file read");
    auto neighborhoodPath = Base::Path::Combine(userData, "Neighborhood.iff");
    if (!Base::FileExists(neighborhoodPath))
        neighborhoodPath = Base::Path::Combine(Base::Path::Combine(userData, "UserData"), "Neighborhood.iff");
    FilePointer neighborhood = options.PreloadedNeighborhood;
    if (!neighborhood && Base::FileExists(neighborhoodPath))
        neighborhood = std::make_shared<const IffFile>(IffFile::Open(neighborhoodPath));
    mark("neighborhood read");
    result.World = SavedLotObjectLoader::Load(*lot, result.Registry, library, language, neighborhood.get());
    auto& world = *result.World;
    world.GlobalSprites = LoadGlobalSprites(gameRoot);
    if (const auto magicMaster = registry.Find(0xB6C90029)) {
        if (const auto* spellRows = magicMaster->File->Find(ResourceType::Str, 15)) {
            const auto rows = StringTable::Read(*magicMaster->File, *spellRows).ForLanguage(language);
            world.MagicMasterSpellItemIds.clear();
            for (std::size_t i = 1; i < rows.size(); i++)
                {
                const auto itemId = Base::TryParseInt32(rows[i]);
                if (itemId && *itemId >= -32768 && *itemId <= 32767)
                    world.MagicMasterSpellItemIds.push_back(static_cast<std::int16_t>(*itemId));
            }
        }
    }
    mark("world restore");
    result.Careers = GetOrLoadCareers(gameRoot);
    world.CareerHost = result.Careers.get();
    RetireMissingCareers(world);
    SavedLotObjectLoader::RepairLegacyMissingMotiveChanges(world);
    mark("career catalog load");
    Neighborhoods::LoadScriptVariables(world, neighborhood.get(), neighborhoodPath);
    const int house = options.LotKey ? *options.LotKey : ParseHouseNumber(fullLotPath);
    world.ActiveLotNumber = house;
    const bool isNonResidentialLot =
        (house > 0 && Neighborhoods::IsCommunityLot(userData, static_cast<std::int16_t>(house))) || (house >= 21 && house <= 31) ||
        (house >= 40 && house <= 49) || (house >= 81 && house <= 89) || (house >= 93 && house <= 99);
    const auto savedCurrentFamily = static_cast<std::uint16_t>(world[SimulationGlobal::CurrentFamily]);
    std::uint16_t familyId = 0;
    for (XPerson* person : People(world)) {
        const auto id = static_cast<std::uint16_t>((*person)[PersonData::FamilyNumber]);
        if (id != 0 && id != NeighborhoodEdits::StrayFamilyId) {
            familyId = id;
            break;
        }
    }
    std::optional<std::pair<std::uint16_t, Family>> active;
    if (neighborhood) {
        std::vector<std::pair<std::uint16_t, Family>> records;
        for (const auto* chunk : neighborhood->OfType(ResourceType::Parse("FAMI")))
            if (chunk->Id != 0) records.emplace_back(chunk->Id, Family::Read(*neighborhood, *chunk));
        const auto first = [&](const auto& matches) {
            for (const auto& record : records) {
                if (matches(record)) {
                    active = record;
                    return true;
                }
            }
            return false;
        };
        const bool residential = house != 0 && !isNonResidentialLot;
        const bool anywhere = house == 0 || isNonResidentialLot;
        // FAMI chunk 0 is a neighborhood sentinel. On residential lots, resident FAMI takes precedence
        // over WalkOrder so visiting neighbors do not hijack the active household.
        bool found = options.ActiveFamilyChunkId && *options.ActiveFamilyChunkId != 0 &&
                     first([&](const auto& r) { return r.first == *options.ActiveFamilyChunkId; });
        if (!found && residential)
            found = first([&](const auto& r) { return r.second.HouseNumber() == house && (r.second.Flags() & 1) != 0; }) ||
                    first([&](const auto& r) { return r.second.HouseNumber() == house; });
        if (!found && anywhere && savedCurrentFamily != 0 && savedCurrentFamily != NeighborhoodEdits::StrayFamilyId) {
            const auto people = People(world);
            if (std::any_of(people.begin(), people.end(), [&](XPerson* p) {
                    return static_cast<std::uint16_t>((*p)[PersonData::FamilyNumber]) == savedCurrentFamily;
                }))
                found = first([&](const auto& r) { return r.first == savedCurrentFamily; });
        }
        if (!found && familyId != 0) {
            for (const auto& record : records) {
                if (record.first != familyId) continue;
                if (anywhere || record.second.HouseNumber() == 0) active = record;
                break;
            }
        }
    }
    if (active) result.ActiveFamily = active->second;
    const Family* activeFamily = result.ActiveFamily ? &*result.ActiveFamily : nullptr;
    const std::optional<std::uint16_t> activeChunkId = active ? std::optional(active->first) : std::nullopt;
    const auto homeFamily = static_cast<std::int16_t>(activeChunkId ? *activeChunkId : (neighborhood ? std::uint16_t{0} : familyId));
    // NGBH slot 2 stores active house number so visitor generators reject current household members.
    if (activeFamily != nullptr) world.NeighborhoodData.at(2) = static_cast<std::int16_t>(house);
    result.Budget = std::make_unique<FamilyBudget>(world, result.ActiveFamily, activeChunkId);
    world.FamilyBudget = result.Budget.get();
    result.Families = std::make_unique<NeighborhoodFamilies>(world, neighborhood.get(), activeChunkId);
    world.NeighborhoodFamilies = result.Families.get();
    SyncFamilyBridgeState(world, activeFamily, activeChunkId);
    WireNeighborhoodDelegates(world, [neighborhood] { return neighborhood.get(); });
    if (!world.LiveLotValuationProvider) {
        world.LiveLotValuationProvider = [&world] {
            const auto& s = world.SavedSimulationState;
            return s ? SimulationWorld::LotValuation{s->Field0xA0(), s->Field0xA4()} : SimulationWorld::LotValuation{};
        };
    }
    if (activeFamily != nullptr) {
        for (const auto guid : activeFamily->Members()) world.NeighborInteractionManagerTypeKeys.push_back(static_cast<int>(guid));
    }
    result.MenuTexts = std::make_unique<MenuTextSources>(MenuTextSources::Load(world, gameRoot, language, neighborhood.get()));
    world.MenuTextSources = result.MenuTexts.get();
    for (auto& entry : Neighborhoods::StateClasses(userData)) world.StateClasses.push_back(entry);
    world[SimulationGlobal::CurrentFamily] = homeFamily;
    world[SimulationGlobal::CurrentHouse] = static_cast<std::int16_t>(house);
    world.NeighborInteractionGlobalStateValue = static_cast<std::int16_t>(house);
    const auto savedSelectedId = world[SimulationGlobal::SelectedPersonID];
    if (savedSelectedId == 0 || dynamic_cast<XPerson*>(world.ObjectById(savedSelectedId)) == nullptr) {
        std::int16_t selected = 0;
        for (XPerson* p : People(world)) {
            if ((*p)[PersonData::PersonType] == 0 && (homeFamily == 0 || (*p)[PersonData::FamilyNumber] == homeFamily)) {
                selected = p->Id;
                break;
            }
        }
        world[SimulationGlobal::SelectedPersonID] = selected;
    }
    if (activeFamily == nullptr && (isNonResidentialLot || !HasResidentHouseholdSim(world)))
        world[SimulationGlobal::SimlessBuildMode] = 1;
    world.RefreshNeighborInteractionManager();
    AvatarAnimations::Populate(world, library.Global().get(), gameRoot, userData, result.Registry);
    world.LocomotionStrideResolver = [gameRoot, shared = result.Registry](XPerson* person, const std::string& animationName)
        -> std::optional<SimulationWorld::LocomotionStride> {
        const auto strides = AvatarSceneGeometry::For(gameRoot, shared.get())->LocomotionStrides(person, animationName);
        if (!strides) return std::nullopt;
        return SimulationWorld::LocomotionStride{strides->first, strides->second};
    };
    world.AnchorBoneWorldResolver = [gameRoot, shared = result.Registry](XPerson* person, const std::string& boneName) {
        return AvatarSceneGeometry::For(gameRoot, shared.get())->ResolveAnchorBoneAvatarPosition(person, boneName);
    };
    mark("avatar animation catalog");
    if (std::getenv("SIMS_EXIT_AFTER_ANIMATIONS")) {
        std::fflush(nullptr);
        std::exit(0);  // heap profiling of the animation tables (exit, not _Exit: the profiler flushes at exit)
    }
    world.SetAutonomyForced(options.AutonomyForced);
    result.Global = library.Global();
    if (result.Global) {
        result.Autonomy = std::make_unique<AutonomyHost>(
            world, house, options.IsPaused ? options.IsPaused : std::function<bool()>([] { return false; }), options.ScoreAutonomy,
            options.DirectsAutonomy, options.SelectAutonomy);
        world.AutonomyHost = result.Autonomy.get();
    }
    if (remappedByTypeIndex.Count() > 0 || options.StripMissingObjects) {
        auto migration = world.ApplyPackObjectMigration(result.Registry, remappedByTypeIndex, options.StripMissingObjects);
        LotMigrationSummary summary;
        for (const auto& r : migration.RemovedObjects) summary.RemovedObjects.push_back({r.Guid, r.ObjectId, r.Name, r.Refund});
        for (const auto& m : migration.MigratedObjects) summary.MigratedObjects.push_back({m.From, m.To, m.ObjectId});
        summary.Refund = migration.Refund;
        summary.ResetEntityIds = std::move(migration.ResetEntityIds);
        result.LotMigration = std::move(summary);
    }
    // Ordering invariant: ResetObjectsWithChangedCode trees read CareerHost, neighborhood, and AutonomyHost.
    world.ResetObjectsWithChangedCode();
    TutorialEvents::EnsureController(world);
    ExpansionBootstrap::RunSavedObjectLoadEntries(world);
    ExpansionBootstrap::EnsureGlobalSimObjects(world, registry);
    ExpansionBootstrap::EnsureSpellboundController(world, userData, house, activeFamily);
    ExpansionBootstrap::EnsurePhonePlugins(world);
    mark("host setup");
    result.NeighborhoodPath = neighborhoodPath;
    result.Neighborhood = neighborhood;
    result.ActiveFamilyChunkId = activeChunkId;
    return result;
}

bool WorldBootstrap::HasResidentHouseholdSim(const SimulationWorld& world) {
    const auto people = People(world);
    return std::any_of(people.begin(), people.end(), [](XPerson* p) {
        const auto family = (*p)[PersonData::FamilyNumber];
        return family > 0 && family != NeighborhoodEdits::StrayFamilyId;
    });
}

void WorldBootstrap::SyncFamilyBridgeState(SimulationWorld& world, const Family* activeFamily,
                                           std::optional<std::uint16_t> activeChunkId) {
    std::optional<std::int16_t> familyNumber;
    if (activeFamily != nullptr) {
        familyNumber = static_cast<std::int16_t>(activeChunkId && *activeChunkId != 0 ? static_cast<int>(*activeChunkId)
                                                                                      : activeFamily->FamilyNumber());
    }
    const auto* budget = dynamic_cast<const FamilyBudget*>(world.FamilyBudget);
    const bool soloRestricted =
        budget != nullptr && budget->RestrictedActivePersonKeys() && !budget->RestrictedActivePersonKeys()->empty();
    world.StoredSlotPersonId = soloRestricted ? std::nullopt : familyNumber;
    world.LotUpkeepManagerPresent = activeFamily != nullptr;
    world.GlobalPerson.LotUpkeepMatchWord22 = familyNumber.value_or(0);
}

void WorldBootstrap::WireNeighborhoodDelegates(SimulationWorld& world, std::function<const IffFile*()> getNeighborhood) {
    // Calls `use` on each family saved in the neighborhood that the world has not changed or made active.
    const auto saved = [&world, getNeighborhood](const std::function<bool(const Family&)>& use) {
        const IffFile* ngh = getNeighborhood();
        if (ngh == nullptr) return;
        const auto* budget = dynamic_cast<const FamilyBudget*>(world.FamilyBudget);
        const auto* families = dynamic_cast<const NeighborhoodFamilies*>(world.NeighborhoodFamilies);
        for (const auto* chunk : ngh->OfType(ResourceType::Parse("FAMI"))) {
            if (chunk->Id == 0) continue;
            if (budget != nullptr && budget->FamilyChunkId() == chunk->Id) continue;
            if (families != nullptr && families->Changed().ContainsKey(chunk->Id)) continue;
            if (use(Family::Read(*ngh, *chunk))) return;
        }
    };

    world.TryLookupFamilyValuation = [&world, saved](std::int16_t familyNumber, int& houseNumber, int& budget, int& value) {
        houseNumber = budget = value = 0;
        if (familyNumber == 0) return false;
        bool found = false;
        const auto take = [&](const Family& family) {
            if (family.FamilyNumber() != familyNumber) return false;
            houseNumber = family.HouseNumber();
            budget = family.Budget();
            value = family.Value();
            return found = true;
        };
        const auto* familyBudget = dynamic_cast<const FamilyBudget*>(world.FamilyBudget);
        if (familyBudget != nullptr && familyBudget->ActiveFamily() && take(*familyBudget->ActiveFamily())) return true;
        if (const auto* families = dynamic_cast<const NeighborhoodFamilies*>(world.NeighborhoodFamilies)) {
            for (const auto& [chunkId, changed] : families->Changed()) {
                if (familyBudget != nullptr && familyBudget->FamilyChunkId() == chunkId) continue;
                if (take(changed)) return true;
            }
        }
        saved(take);
        return found;
    };

    world.OccupiedVacationHousesProvider = [&world, saved] {
        // HashSet's enumeration order with no removals is insertion order.
        std::vector<int> occupied;
        const auto add = [&occupied](const Family& family) {
            const int house = family.Field0x13C();
            if (house >= 40 && house <= 48 && std::find(occupied.begin(), occupied.end(), house) == occupied.end())
                occupied.push_back(house);
            return false;
        };
        const auto* familyBudget = dynamic_cast<const FamilyBudget*>(world.FamilyBudget);
        if (familyBudget != nullptr && familyBudget->ActiveFamily()) add(*familyBudget->ActiveFamily());
        if (const auto* families = dynamic_cast<const NeighborhoodFamilies*>(world.NeighborhoodFamilies)) {
            for (const auto& [chunkId, changed] : families->Changed()) {
                if (familyBudget != nullptr && familyBudget->FamilyChunkId() == chunkId) continue;
                add(changed);
            }
        }
        saved(add);
        return occupied;
    };

    world.TryLookupActiveFamilyUpkeep = [&world](std::int16_t& familyNumber, bool& hasMembers,
                                                 std::vector<std::int16_t>& minResources) {
        familyNumber = 0;
        hasMembers = false;
        minResources.clear();
        const auto* familyBudget = dynamic_cast<const FamilyBudget*>(world.FamilyBudget);
        if (familyBudget == nullptr || !familyBudget->ActiveFamily()) return false;
        const Family& active = *familyBudget->ActiveFamily();
        if (active.Version() <= 8 || active.Field0x14E().size() != 6) return false;
        familyNumber = static_cast<std::int16_t>(active.FamilyNumber() != 0 ? active.FamilyNumber()
                                                                            : familyBudget->FamilyChunkId().value_or(0));
        hasMembers = !active.Members().empty();
        minResources = active.Field0x14E();
        return true;
    };
}

void ExpansionBootstrap::RunSavedObjectLoadEntries(SimulationWorld& world) {
    const std::vector<XObject*> items = world.WalkOrder;
    for (XObject* item : items) {
        if (std::find(world.WalkOrder.begin(), world.WalkOrder.end(), item) == world.WalkOrder.end()) continue;
        try {
            RunLoadEntry(world, item);
        } catch (const SimulationException& error) {
            std::fprintf(stderr, "Native load: load entry failed for 0x%08X (object %d): %s\n",
                         static_cast<unsigned>(KeyOf(item)), static_cast<int>(item->Id), error.what());
        }
    }
}

void ExpansionBootstrap::EnsureGlobalSimObjects(SimulationWorld& world, const ObjectRegistry& registry) {
    PruneCommunityOnlyObjectsOnNonCommunityLot(world);

    if (!world.ObjectFactory || world[SimulationGlobal::IsTutorialHouseNoYes] != 0 || world.ActiveLotNumber == 7) return;

    for (const auto& entry : registry.Entries()) {
        const auto& definition = entry->Definition;
        const auto masterId = definition[ObjdField::MasterId];
        const auto type = definition[ObjdField::Type];
        if (definition[ObjdField::Disabled] != 0 || (type != 7 && type != 12) || definition[ObjdField::IsGlobalSimObject] == 0 ||
            (masterId != 0 && definition[ObjdField::SubIndex] != 0xFFFF))
            continue;

        const int guid = static_cast<int>(entry->Guid());
        std::vector<std::int16_t> existing;
        for (const XObject* item : world.WalkOrder)
            if (KeyOf(item) == guid) existing.push_back(item->Id);
        for (std::size_t i = 1; i < existing.size(); i++) world.Remove(existing[i]);
        if (!existing.empty()) continue;

        XObject* instance = nullptr;
        const auto skip = [&](const std::exception& error) {
            if (instance != nullptr) world.Remove(instance->Id);
            std::fprintf(stderr, "Native load: skipping incompatible global object %s (0x%08X) in %s: %s\n", entry->Chunk->Label.c_str(),
                         static_cast<unsigned>(entry->Guid()), entry->File->Source().c_str(), error.what());
        };
        try {
            if (masterId != 0 && world.ObjectGroupFactory) {
                world.ObjectGroupFactory(guid);
                continue;
            }

            instance = world.ObjectFactory(guid);
            if (instance == nullptr) continue;
            if (std::find(world.WalkOrder.begin(), world.WalkOrder.end(), instance) == world.WalkOrder.end()) world.Add(instance);
            world.InitializeCreatedObject(instance);
            RunLoadEntry(world, instance);
        } catch (const Base::FormatException& error) {
            skip(error);
        } catch (const Base::InvalidDataException& error) {
            skip(error);
        } catch (const Base::NotSupportedException& error) {
            skip(error);
        } catch (const Base::ArgumentException& error) {
            skip(error);
        }
    }
    if (!world.PendingRemovals.empty()) {
        std::vector<std::int16_t> ids;
        for (const auto id : world.PendingRemovals)
            if (std::find(ids.begin(), ids.end(), id) == ids.end()) ids.push_back(id);
        for (const auto id : ids) world.KillObject(id);
        world.PendingRemovals.clear();
    }
}

XObject* ExpansionBootstrap::EnsureSpellboundController(SimulationWorld& world, const std::string& userData, int house,
                                                        const Family* activeFamily) {
    if (activeFamily == nullptr || house <= 0) return nullptr;
    if (Neighborhoods::IsCommunityLot(userData, static_cast<std::int16_t>(house))) return nullptr;
    if (ContainsKey(world, SpellboundControllerGuid) || ContainsKey(world, MagicStarterKitGuid)) return nullptr;

    XObject* controller = world.ObjectFactory ? world.ObjectFactory(SpellboundControllerGuid) : nullptr;
    if (controller == nullptr) return nullptr;
    world.Add(controller);
    world.InitializeCreatedObject(controller);
    return controller;
}

void ExpansionBootstrap::EnsurePhonePlugins(SimulationWorld& world) {
    if (!world.ObjectFactory) return;
    for (const int guid : ExpansionPhonePluginGuids) {
        if (ContainsKey(world, guid)) continue;
        XObject* plugin = world.ObjectFactory(guid);
        if (plugin == nullptr) continue;
        world.Add(plugin);
        world.InitializeCreatedObject(plugin);
        (*plugin)[ObjectData::Category] = 1;
    }
}

}  // namespace SimsSimulation
