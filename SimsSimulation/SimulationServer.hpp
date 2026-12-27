#pragma once

// SimulationServer.cs and its partials: the protocol server that owns the running world. Each C# file is the
// .cpp of the same name. Protocol requests and replies are Base::Json. Pack plugins are stubbed (PluginHost).
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

#include "Base/Shortage.hpp"
#include "Base/Collections.hpp"
#include "Base/Json.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/FameTuning.hpp"
#include "SimsEngine/Formats/Family.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/SimulationState.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/TutorialEvents.hpp"
#include "SimsEngine/World/FloorCatalog.hpp"
#include "SimsEngine/World/WallCatalog.hpp"
#include "SimsEngine/World/WallpaperCatalog.hpp"
#include "SimsEngine/World/LotFloors.hpp"
#include "SimsEngine/World/LotPool.hpp"
#include "SimsEngine/World/LotRoofCoverage.hpp"
#include "SimsEngine/World/LotRoofPlan.hpp"
#include "SimsEngine/World/LotTiles.hpp"
#include "SimsEngine/World/LotWater.hpp"
#include "SimsEngine/World/RoomMap.hpp"
#include "SimsSimulation/AtomicSaveCommitter.hpp"
#include "SimsSimulation/AutonomyHost.hpp"
#include "SimsSimulation/AvatarSceneGeometry.hpp"
#include "SimsSimulation/DirectPackOverlay.hpp"
#include "SimsSimulation/InputWaiter.hpp"
#include "SimsSimulation/ObjectCatalog.hpp"
#include "SimsSimulation/PanelImages.hpp"
#include "SimsSimulation/PluginHost.hpp"
#include "SimsSimulation/RuntimeAdapters.hpp"
#include "SimsSimulation/SceneExporter.hpp"
#include "SimsSimulation/SimAppearanceTransitionService.hpp"
#include "SimsSimulation/SimOutfits.hpp"
#include "SimsSimulation/SimulationServer.SaveState.hpp"
#include "SimsSimulation/WorldBootstrap.hpp"

namespace SimsSDL {
class DirectState;
}

namespace SimsSimulation {

class SimulationServer {
public:
    // Whether a new server builds the voxel (orthogonal depth shadow) map until the client says otherwise. A client with no
    // pass that reads it sets this to false before Load, so the first export does not build 18 MB for nothing.
    static inline bool DefaultVoxelMap = true;

    // Whether a save also keeps the slot's own copies of the house and the neighbourhood beside the game's files, and
    // the envelope that holds them once more. A console with a memory card to fill sets this to false; loading the slot
    // then reads the game's files.
    static inline bool SlotCopies = true;

    // Not in the C#. A client in the same thread that reads the running world between steps (SimsSDL::DirectState)
    // sets this: State() is then empty and no state is streamed.
    bool DirectClient = false;
    // The longest of each thing Step does that cannot be interrupted, in seconds, since they were last taken.
    struct StepTimes {
        double Tick = 0, Command = 0, Export = 0, Animation = 0;
        std::string SlowestCommand;
    };
    StepTimes Worst;
    using FilePointer = std::shared_ptr<const SimsEngine::Formats::IffFile>;
    using Family = SimsEngine::Formats::Family;
    using Json = Base::Json;
    using World = SimsEngine::Simulation::SimulationWorld;
    using XObject = SimsEngine::Simulation::XObject;
    using XPerson = SimsEngine::Simulation::XPerson;
    using ObjectPosition = SimsEngine::Simulation::ObjectPosition;

    static std::unique_ptr<SimulationServer> Load(const std::string& game, const std::string& session,
                                                  const std::string& profile, std::int16_t house, std::ostream& output,
                                                  std::uint8_t language = 1,
                                                  const std::optional<std::string>& installRoot = std::nullopt,
                                                  std::shared_ptr<const DirectPackOverlay> packOverlay = nullptr);
    ~SimulationServer();
    SimulationServer(const SimulationServer&) = delete;
    SimulationServer& operator=(const SimulationServer&) = delete;

    // Reads requests from `input` (or standard input) until "quit" or the input ends.
    void Run(std::shared_ptr<LineChannel> input = nullptr);
    // Run as separate calls, for a client that steps the server from its own loop. Begin announces the server and
    // exports the lot; Step does one pass of the loop; End releases the audio.
    void Begin(std::shared_ptr<LineChannel> input);
    // Experimental (ps2/client.cpp): drops the exported scene, its files and every cache that drawing it fills, then
    // exports again. The world is not touched. Between calls of Step.
    void DropRebuildable();
    void RebuildScene();
    // With a budget (seconds), no further request or tick is started once it is used up, and a tick longer than it
    // is followed by as long without one, so that the caller's frames go on. A tick, a request and an export are not
    // interrupted. Returns the seconds until there is more to do, or nothing once the server has quit.
    std::optional<double> Step(double budget = 0);
    void End();
    int BatchRun(int requestedTicks);
    bool Handle(const std::string& line);
    World* CurrentWorld() { return world; }

    // Set by an in-process client that takes animation frames as data instead of scene files.
    std::function<void(const SceneExporter::DirectAnimationFrame&)> DirectAnimationSink;
    std::function<bool()> DirectAnimationReady;

    static std::optional<std::string> TryReadSavedInstallRoot(const std::string& root);
    static std::string ModeMusic(const std::string& mode, std::int16_t house, bool isCommunityLot = false);

private:
    struct SuspendedHomeLot {
        std::int16_t HomeHouse = 0;
        std::optional<std::uint16_t> HomeFamilyChunkId;
        Base::Bytes LotBytes;
        SaveRuntimeMetadata Runtime;
        int Speed = 0;
    };

    // ---- SimulationServer.cs ----
    struct LoadResult;
    SimulationServer(std::ostream& output, std::string session, std::string profile, std::string game, std::int16_t house,
                     std::unique_ptr<WorldBootstrap> setup, std::optional<std::string> loadError, std::uint8_t language,
                     std::optional<std::string> installRoot, std::shared_ptr<const DirectPackOverlay> packOverlay);
    void AdoptSetup(std::unique_ptr<WorldBootstrap> setup);
    void RestoreWallModeAfterRoofs();
    void ResetAppearanceTransitions();
    static bool IsExplicitNativeEnv();
    std::string SceneDirectory() const;
    void AttachTutorialFlash(World& targetWorld);
    SimsEngine::Content::ObjectRegistry& EnsureRegistry();
    SimAppearanceTransitionService* EnsureAppearanceTransitions();
    std::string ResolveInstallRoot() const;
    void AttachNoticeListener(World& target);
    static Family UpdateFamilyFields(const Family& family, std::uint16_t chunkId, std::optional<int> field0x120 = {},
                                     std::optional<std::uint32_t> flags = {}, std::optional<int> value = {});
    int RecountFamilyFriends(World& currentWorld, const Family& family, std::int16_t familyNumber);
    void SyncNeighborhoodStateInMemory(bool commitVacationField);
    FilePointer BuildUpdatedNeighborhoodInMemory(bool commitVacationField);
    // The bytes belong to registry entries, which `keep` holds until the commit.
    std::vector<AtomicSaveCommitter::StagedWrite> StageDirtyCharacterWrites(
        const std::optional<std::string>& userData, std::vector<FilePointer>& keep,
        const Base::HashSet<std::uint32_t>* excludedGuids = nullptr);
    static std::pair<std::int16_t, std::optional<std::uint16_t>> ResolveVacationRedirect(const std::string& userData,
                                                                                       std::int16_t requestedHouse);
    static void HydrateTypeAttributesFromNeighborhood(World& targetWorld, const FilePointer& lotFile,
                                                      const FilePointer& neighborhoodFile, bool overwriteExisting = false);
    void AttachAutonomyHost(World& targetWorld, std::int16_t targetHouse);
    Json HelloMessage() const;
    Json SaveLotToSlot(const std::string& slot, bool isCanonical, bool saveLot);
    Json CloseLotInternal(bool save = false);
    struct SpawnCenter {
        std::optional<int> X;
        std::optional<int> Y;
    };
    Json OpenLotInternal(std::int16_t requestedHouse, std::optional<std::uint16_t> moveInFamily = {},
                         std::optional<std::uint16_t> activeFamilyOverride = {}, SpawnCenter spawnCenter = {},
                         std::optional<std::string>* memberInstantiation = nullptr);
    std::string Saves() const;
    static bool HasBlockingDialog(const World* world);
    void SetSimulationSpeed(int value, bool blockingDialog = false);
    void MarkSaveDirtyIfChanged(const Json& result);
    static void WriteReplace(const std::string& path, Base::ByteSpan bytes);
    static int CountVisibleDialogs(const World& targetWorld);
    void AdvancePausedTick();
    bool AdvanceOneTick(bool allowAutoSpeed = true);
    void LogNewThreadErrors();
    std::string DescribeObject(std::int16_t id) const;
    void LogNewInteractionGuardErrors();
    CatalogLotType CurrentCatalogLotType() const;
    std::optional<Base::HashSet<std::uint32_t>> ResolveHiddenCatalogGuids() const;

    // ---- SimulationServer.HouseholdAndTravel.cs ----
    std::string ReloadAfterHouseholdCreation(std::uint16_t familyChunkId, int spawnCenterX, int spawnCenterY);
    std::string EnsureSelectedHouseholdMember(const Family* family, int centerX, int centerY);
    static void SyncSelectedSimFlags(World& target, std::int16_t simId);
    void RemoveTileCursor();
    static Json PlacementTiles(XObject* item, const std::vector<XObject*>* group, ObjectPosition destination);
    static void PositionPreviewMembers(World& current, XObject* root, const std::vector<XObject*>& members,
                                       ObjectPosition destination, XObject* referenceObject = nullptr,
                                       int referenceSlot = -1);
    static int Coordinate(const Json& request, const char* property);
    static int TileCoordinate(const Json& request, const char* property);
    XPerson& SelectedPerson();
    static std::uint8_t MenuIndex(const SimsEngine::Simulation::ActionQueueSlot& choice);
    XObject& RequestObject(const Json& request, const char* property);
    bool GroundSnow() const;
    std::pair<ObjectPosition, XObject*> GroundPreview(const Json& request, bool persistent = false);
    static std::string Slot(const Json& request);
    std::string SaveEnvelopePath(const std::string& slot) const;
    std::string SavePath(const std::string& slot) const;
    std::string SaveRuntimePath(const std::string& slot) const;
    std::string SaveNeighborhoodPath(const std::string& slot) const;
    static std::string CanonicalRuntimePath(const std::string& housePath);
    void UpdatePreSaveState(World& current, const FilePointer& currentLot);
    void UpdatePreSaveState(World& current, const FilePointer& currentLot, std::optional<std::uint16_t> targetFamilyChunkId);
    void StageUnhousedCharacterDeletes(const std::string& userData, std::vector<std::string>& stagedDeletes,
                                       Base::HashSet<std::uint32_t>& removedGuids);
    Json CreateHousehold(const Json& request);
    Json MoveInFamily(const Json& request);
    struct MoveInResult {
        std::uint16_t FamilyId = 0;
        std::int16_t House = 0;
        int Budget = 0;
        int Members = 0;
        std::string MemberInstantiation;
    };
    MoveInResult MoveInFamilyCore(std::uint16_t requestedFamilyId, int centerX, int centerY);
    static void SetLanguageStringEntry(std::vector<SimsEngine::Formats::StringEntry>& entries, int oneBasedIndex,
                                       const std::string& value);
    static Base::Bytes UpdateCtssStrings(const SimsEngine::Formats::StringTable& table, const std::string& name,
                                         const std::string& bio);
    Base::Bytes UpdateBodystrings(const SimsEngine::Formats::StringTable* table, bool isChild, bool isFemale,
                                  const std::optional<std::string>& bodyChoice,
                                  const std::optional<std::string>& headChoice, const std::string& skin);
    static Base::Bytes CreateFAMsChunk(const std::string& familyName);
    bool IsAwayLot(const std::string& userData, std::int16_t targetHouse) const;
    std::int16_t EffectiveHomeHouse() const;
    bool IsVisitingAwayLot() const;
    bool IsEmergencyBuyBuildLocked() const;
    void EnsureLotEditingAllowed() const;
    void ClampAwayLotEditingState(bool forceAway = false);
    static SaveRuntimeMetadata CaptureRuntimeMetadata(World& currentWorld, Base::ByteSpan lotBytes, int saveSpeed,
                                                      std::shared_ptr<const SavedSuspendedHomeLot> suspendedHome = nullptr);
    static int TravelFilterSlotForMode(int mode);
    static void SetInMemoryFamilyVacationField(World& targetWorld, std::uint16_t familyChunkId, int vacationHouse);
    void ReconcileCommittedVacationFieldOnDisk();
    void RestoreTravelRuntimeState(World& targetWorld, const std::string& userData, std::int16_t loadedHouse,
                                   std::optional<std::uint16_t> loadedFamilyChunkId, const Family* loadedFamily,
                                   const SaveRuntimeMetadata& runtime, const SaveEnvelope* envelope = nullptr);
    bool RefreshPendingPersonPortraits();
    static std::unique_ptr<XPerson> CreatePortraitPersonFromEntry(const SimsEngine::Content::ObjectEntry& entry,
                                                                  std::uint8_t language);
    std::pair<std::optional<std::uint16_t>, std::optional<Family>> ResolveTravellingFamily(
        World& sourceWorld, const World::LotSwitchRequest& request);
    void UpdateFamilyVacationField(std::uint16_t familyChunkId, int vacationHouse);
    using ScopeMap = Base::Dictionary<std::int16_t, std::shared_ptr<SimsEngine::Simulation::InteractionScopeTable>>;
    static std::pair<std::optional<int>, std::optional<int>> ConsumeArrivalClock(ScopeMap& clonedScopes,
                                                                               std::int16_t targetHouse);
    static std::vector<int> CollectTravelScopeKeys(const Base::Dictionary<int, std::int16_t>& sourceSlots,
                                                   ScopeMap& clonedScopes);
    static void SyncPersonFromNeighborRecord(World& targetWorld, XPerson& person);
    static bool ApplyTransferredScopeState(World& targetWorld, XPerson& person);
    void InstantiateMissingFamilyMembersOnReturnHome(World& targetWorld, const Family* activeFamily);
    static void TransferScopes(World& destWorld, const Base::Dictionary<int, std::int16_t>& sourceSlots,
                               ScopeMap& clonedScopes);
    bool TryApplyPendingLotSwitch(World& sourceWorld, const World::LotSwitchRequest& request);
    static SaveRuntimeMetadata ReadSavedRuntimeMetadata(const std::string& path, Base::ByteSpan lotBytes);
    static void RestorePersonAnimationRuntime(
        World& world, const std::vector<SimsEngine::Simulation::PersonAnimationRuntimeSnapshot>* states);
    static void RestoreDialogRecords(World& world, const std::vector<SavedDialogSnapshot>* dialogs);
    std::string ModeMusic(const std::string& mode) const;
    bool AutoSpeedCommunityLot();
    void UpdateAutoSpeed(World& current);

    // ---- SimulationServer.Protocol.cs ----
    bool HandleCore(const Json& request, const std::string& id, const std::string& op);
    Json Cheat(const Json& request);     // the "cheat" command
    Json LoadSlot(const Json& request);  // the "load" command

    // ---- SimulationServer.StateAndDialogs.cs ----
    using SoundFrames = std::map<std::int16_t, std::pair<std::string, float>>;
    void DispatchRouteAnimationSounds(World& current, const SoundFrames& before);
    void HandleAnimationSound(std::int16_t ownerId, const SimsEngine::Simulation::AvatarAnimationSoundEvent& cue);
    struct FootstepSurfaceCache {
        FilePointer Lot;
        std::optional<SimsEngine::World::LotPool> Pool;
        std::optional<SimsEngine::World::LotWater> Water;
        std::map<int, std::optional<SimsEngine::World::LotFloors>> Floors;
    };
    FootstepSurfaceCache& FootstepCache(const FilePointer& current);
    const SimsEngine::World::LotPool& FootstepPool(const FilePointer& current);
    const SimsEngine::World::LotWater& FootstepWater(const FilePointer& current);
    const SimsEngine::World::LotFloors* FootstepFloors(const FilePointer& current, int level);
    std::string ResolveFootstepCue(XPerson& person);
    static std::optional<std::string> ResolveObjectSurfaceFootstepCue(World* currentWorld, int tx, int ty, int level);
    char GetFloorSoundCode(std::uint16_t pattern);
    static std::optional<char> ReadNonEmptyFloorSoundCode(const SimsEngine::Formats::IffFile& iff,
                                                          std::initializer_list<std::uint16_t> ids);
    Json PhoneBook(const SimsEngine::Simulation::SimulationDialogRecord& record);
    static bool IsInternalUserLabel(const std::string& value);
    const Family* ActiveFamily() const;
    std::uint32_t PersonGuid(const XPerson& person) const;
    bool IsHouseholdPerson(const XPerson& person) const;
    bool IsValidSelectedSim(World* target, std::int16_t simId) const;
    bool ReconcileSelectedSim(World& target);
    static bool IsControllableHuman(const XPerson& person);
    std::int16_t DefaultSelectedSimId() const;
    std::vector<XPerson*> PanelPeople() const;
    static Json PersonalityOf(const std::vector<std::int16_t>& data);
    static Json Skills(const XPerson& person);
    static Json PetSkills(const XPerson& person);
    int FamilyFriends();
    Json Relationships(XPerson& person);
    Json CareerPanel(XPerson& person, std::optional<int> cachedFamilyFriends = {});
    Json FamePanel(XPerson& person);
    bool IsFamePanelEligible(const XPerson& person) const;
    struct FameData {
        SimsEngine::Formats::FameTuning Tuning;
        std::vector<std::string> Titles;
    };
    const FameData& FameResources();
    void InitializeFameCallbackTarget(World& targetWorld);
    bool HasSuperstarPack() const;
    Json PictureInPictureEvents(World& lotWorld);
    std::uint64_t ComputeObjectsSignature();
    Json State(bool includeArchitectureGrids = true, bool includeObjects = true);
    struct Valuation {
        int FurnishingsValue = 0;
        int ArchitectureValue = 0;
    };
    Json BudgetReport(const std::optional<Valuation>& precomputedValuation = {});
    void ResetLotValuationBaseline();
    Valuation CurrentLotValuation(const SimsEngine::Formats::SimulationState& saved);
    Valuation ComputeLotValuation(const SimsEngine::Formats::SimulationState& saved);
    std::pair<int, int> SumPlacedObjectValues(World* target);
    int SumArchitectureLayerValue(const FilePointer& targetLot);
    int ComputeArchitectureLayerValue(const SimsEngine::Formats::IffFile& targetLot);
    struct RoofInformation {
        std::string Style;
        float Pitch = 0;
        int StyleIndex = 0;
    };
    RoofInformation RoofInfo(const FilePointer& currentLot);
    const std::vector<std::pair<float, float>>* FurnishingsCurvePoints();
    Json Actions(XPerson& person);
    Json DescribeAction(const SimsEngine::Simulation::ActionQueueSlot& action, XPerson& person, bool active);
    int BuiltStories() const;
    int BuildableStories() const;
    bool HasBasement() const;
    bool LevelExists(int level, int stories) const;
    int FallbackViewLevel(int stories) const;
    int Stories() const;
    Json HousePanel(const std::optional<Valuation>& precomputedValuation = {});
    std::optional<int> HouseFurnishingsScore(const std::optional<Valuation>& precomputedValuation = {});
    int HouseLotSizeIndex() const;
    std::optional<std::pair<int, int>> HouseRoomCounts();
    std::optional<int> HouseSquareFeet();
    std::optional<int> HouseYardScore();
    std::optional<int> HouseUpkeepScore();
    std::optional<int> HouseLayoutScore();
    static int HouseSizeScore(int squareFeet, int householdSize);
    int LotWidth() const;
    int LotHeight() const;
    SimsEngine::World::LotTiles EffectiveLotTiles(const SimsEngine::Formats::IffFile& currentLot, World* activeWorld);
    Json Buildable();
    Json BuildableLevel2();
    const std::vector<bool>& BuildableTiles();
    const std::vector<bool>& BuildableLevel2Tiles();
    Json Dialogs();
    Json Inventory(XPerson& person);
    Json StateFloors();
    Json StateWalls();
    std::string Export(bool includeState = true);
    // Runs work that draws the world (Base::Redo). Given up for want of memory, what it had half made is dropped.
    template <class Work>
    bool Drawing(Work&& work) {
        if (Base::Redo(work)) return true;
        animationState = {};
        stateFloorsCache.reset();
        stateWallsCache.reset();
        return false;
    }
    void ExportCutawayChange(bool includeState);
    void RefreshDynamicOrExport();
    std::optional<std::pair<int, int>> CutawaySimTile();
    std::int64_t CutawaySimKey();
    void InitializeViewLevelFromSelectedSim();
    void ApplyCutawayTarget(const Json& request);
    void ClearCutaway();
    std::string PlaceholderScene();
    void Write(const Json& message);

    // ---- SimulationServer.WallPreview.cs ----
    FilePointer ExportedLot();
    Json WallPreview(const Json& request);

    // ---- SimulationServer.BuildAndCatalog.cs ----
    using PortalWallEdit = std::tuple<int, int, int, std::uint8_t, std::uint8_t>;  // Level, OwnerX, OwnerY, Bit, Style
    struct BuildObjectToken {
        std::int16_t CurrentId = 0;
    };
    using Token = std::shared_ptr<BuildObjectToken>;
    struct DemolishedOpeningRecord {
        SimulationServer::Token Token;
        std::uint32_t Guid = 0;
        ObjectPosition Position;
        std::uint8_t DirectionFlag = 0;
        std::int16_t SavedCurrentValue = 0;
        std::vector<PortalWallEdit> ResetWallEdits;
    };
    struct BuildHistoryEntry {
        virtual ~BuildHistoryEntry() = default;
        virtual int Charge() const = 0;
    };
    struct ArchitectureEdit : BuildHistoryEntry {
        FilePointer Before;
        FilePointer After;
        int Cost = 0;
        std::optional<std::string> StrokeId;
        std::optional<std::vector<DemolishedOpeningRecord>> DemolishedOpenings;
        int Charge() const override { return Cost; }
    };
    struct BuildBuyEdit : BuildHistoryEntry {
        SimulationServer::Token Token;
        std::uint32_t Guid = 0;
        ObjectPosition Position;
        std::uint8_t DirectionFlag = 0;
        int Cost = 0;
        FilePointer LotBefore;
        FilePointer LotAfter;
        int Charge() const override { return Cost; }
    };
    struct BuildMoveEdit : BuildHistoryEntry {
        SimulationServer::Token Token;
        ObjectPosition OldPosition;
        std::uint8_t OldDirectionFlag = 0;
        ObjectPosition NewPosition;
        std::uint8_t NewDirectionFlag = 0;
        FilePointer LotBefore;
        FilePointer LotAfter;
        int Charge() const override { return 0; }
    };
    struct BuildSellEdit : BuildHistoryEntry {
        SimulationServer::Token Token;
        std::uint32_t Guid = 0;
        ObjectPosition Position;
        std::uint8_t DirectionFlag = 0;
        std::int16_t SavedCurrentValue = 0;
        int Cost = 0;
        FilePointer LotBefore;
        FilePointer LotAfter;
        int Charge() const override { return Cost; }
    };
    using HistoryStack = std::vector<std::unique_ptr<BuildHistoryEntry>>;  // back() is the top

    // Passes reads through and drops charges (foundation quotes).
    class QuotingFamilyBudget : public SimsEngine::Simulation::IFamilyBudget {
    public:
        explicit QuotingFamilyBudget(SimsEngine::Simulation::IFamilyBudget& funds) : funds_(&funds) {}
        int ReadFamilyBudget() override { return funds_->ReadFamilyBudget(); }
        void AlterFamilyBudget(int, int) override {}
        void AdvanceBudgetDay() override {}

    private:
        SimsEngine::Simulation::IFamilyBudget* funds_;
    };
    class UnconstrainedFamilyBudget : public SimsEngine::Simulation::IFamilyBudget {
    public:
        int ReadFamilyBudget() override { return INT32_MAX / 2; }
        void AlterFamilyBudget(int, int) override {}
        void AdvanceBudgetDay() override {}
    };

    XObject* BuyObject(const Json& request, int& catalogPrice);
    Json SellObject(const Json& request);
    std::uint32_t ResolveCatalogSpawnGuid(XObject& lead);
    static std::vector<XObject*> MultiTileMembers(World& current, XObject* item);
    static std::vector<PortalWallEdit> CapturePortalWallEdits(World& current, XObject* item, bool resetToDefault);
    void ApplyPortalWallEdits(const std::vector<PortalWallEdit>& edits);
    static FilePointer ApplyPortalWallEditsToLot(const FilePointer& currentLot, const std::vector<PortalWallEdit>& edits);
    static int DefaultBasementFloor(const SimsEngine::World::FloorCatalog& catalog);
    Json FoundationPreview(const Json& request);
    bool TryPrepareFireplaceFloors(World& current, const FilePointer& currentLot, XObject* lead,
                                   const std::vector<XObject*>& members, ObjectPosition destination,
                                   FilePointer& updatedLot, int& netFloorCost);
    int ObjectBuildModeType(XObject& item);
    std::shared_ptr<const SimsEngine::Content::ObjectEntry> ResolveCatalogEntry(World& current, XObject& item);
    std::string ObjectCatalogName(World& current, XObject& item);
    Json ObjectDisposePreview(World& current, XObject& item);
    void FlushPendingLotUpdates(World& current);
    bool TryResolveStairUpperLandingDestination(World& current, XObject* lead, const std::vector<XObject*>& members,
                                                ObjectPosition hoveredDestination, ObjectPosition& resolvedDestination,
                                                XObject*& referenceObject, int& referenceSlot);
    bool TryResolveStairUpperLandingWithFloorPrep(World& current, const FilePointer& currentLot, XObject* lead,
                                                  const std::vector<XObject*>& members,
                                                  ObjectPosition hoveredDestination,
                                                  ObjectPosition& resolvedDestination, FilePointer& updatedLot,
                                                  int& netFloorCost);
    std::map<int, std::shared_ptr<SimsEngine::World::RoomMap>> ReadRoomMaps(const SimsEngine::Formats::IffFile& currentLot);
    void RefreshWorldRoomMaps(World& current, const SimsEngine::Formats::IffFile& currentLot);
    void ClearBuildHistory();
    XObject* CreateAndPlaceBuildObject(World& current, std::uint32_t guid, ObjectPosition destination,
                                       std::uint8_t directionFlag, const FilePointer& lotWithFloors);
    Json RoofSettings(const Json& request);
    std::optional<SimsEngine::World::DrawnRoof> SelectedRoof() const;
    Json SelectedRoofState() const;
    FilePointer SelectionLot(const FilePointer& current);
    std::optional<SimsEngine::World::DrawnRoof> PickRoof(const SimsEngine::Formats::IffFile& currentLot,
                                                         const SimsEngine::World::LotRoofPlan& plan, const Json& samples,
                                                         float lotPitch);
    SimsEngine::World::LotRoofCoverage* RoofCoverage(const FilePointer& currentLot, int level);
    struct DormerPlacement {
        std::optional<SimsEngine::World::DrawnRoof> Roof;
        std::optional<SimsEngine::World::DrawnRoof> Replaced;
        std::optional<std::string> Refusal;
    };
    DormerPlacement PlaceDormer(const FilePointer& currentLot, const SimsEngine::World::LotRoofPlan& plan,
                                const SimsEngine::World::DrawnRoof& target, std::uint32_t window, float pitch);
    static std::uint32_t ReadDormerWindow(const Json& value);
    std::optional<ObjectCatalogEntry> DormerWindowEntry(std::uint32_t guid);
    int DormerWindowPrice(std::uint32_t guid);
    std::optional<std::pair<int, int>> DormerWindowSize(std::uint32_t guid);
    static std::optional<std::string> RoofSupportRefusal(const SimsEngine::Formats::IffFile& lot,
                                                         const SimsEngine::World::DrawnRoof& roof);
    SimsEngine::World::DrawnRoof ReadRoofRectangle(const Json& value, std::optional<SimsEngine::World::RoofShape> fixedShape);
    Json ArchitectureHistory(bool undo);
    Json ArchitectureBatch(const Json& request);
    static std::pair<int, std::optional<Base::Dictionary<std::uint16_t, std::string>>> ResolveDynamicLotMaterial(
        const SimsEngine::Formats::IffFile& currentLot, SimsEngine::Formats::ResourceType mapType, int requestedPattern,
        const std::vector<SimsEngine::World::DynamicMaterialEntry>& catalogEntries,
        const std::function<void(int)>& ensureDynamicPrice);
    void PushArchitectureEdit(const FilePointer& before, const FilePointer& after, int charge);
    void ApplyArchitectureLot(const FilePointer& updated);
    Json ArchitectureCommand(const Json& request);
    Json MoveObject(const Json& request);
    Json PreviewObject(const Json& request, bool cursor = false);
    void EnsureTileCursor(World& current);

    static constexpr int MaxViewerDialogs = 8;
    static constexpr std::uint32_t WallCursorGuid = 0x439u;
    static constexpr std::uint32_t TerrainCursorGuid = 0x2F39B7A6u;
    static constexpr int TileCursorGuid = 0x437;
    static constexpr int OriginalWindowCategory = 9;
    static constexpr int RoofOverhang = 1;

    // ---- State ----
    std::ostream& output;
    std::string session;
    std::string profile;
    std::string dataRoot;
    std::string game;
    std::int16_t house = 0;
    std::uint8_t language = 1;
    std::vector<std::unique_ptr<WorldBootstrap>> retired_;  // worlds still on the call stack; freed between requests
    std::unique_ptr<WorldBootstrap> setup_;                 // owns the world and its hosts
    World* world = nullptr;
    std::optional<FameData> fameData;
    FilePointer lot;
    std::shared_ptr<SimsEngine::Content::ObjectRegistry> registry;
    std::optional<SuspendedHomeLot> suspendedHomeLot;
    std::optional<std::pair<std::uint16_t, int>> committedVacationState;  // FamilyChunkId, VacationHouse
    std::optional<int> lastTravelNeighborhoodMode;
    Base::Dictionary<std::uint32_t, FilePointer> refreshedPersonFiles;
    std::unique_ptr<PanelImages> images;
    FilePointer global;
    std::optional<std::string> neighborhoodPath;
    FilePointer neighborhood;
    std::optional<std::uint16_t> activeFamilyChunkId;
    std::optional<std::string> loadError;
    std::int64_t updates = 0;
    std::int64_t revision = 0;
    std::int64_t previewRevision = 0;
    bool running = true;
    bool streaming = false;
    bool simulatorBlocked = false;
    SceneExporter::AnimationState animationState;
    std::int64_t animationSequence = 0;
    int speed = 0;
    int lastRunningSpeed = 1;
    int autoSpeedSaved = -1;
    std::optional<std::map<std::uint16_t, char>> floorSoundCodes;
    std::string wallMode = "down";
    std::optional<std::string> wallModeBeforeRoofs;
    bool editingView = false;
    bool doorWindowBuildToolActive = false;
    bool wallpaperBuildToolActive = false;
    bool roofsVisible = false;
    bool voxelMapEnabled = DefaultVoxelMap;
    std::optional<std::pair<int, int>> cutawayTile;
    std::vector<std::uint16_t> cutawayRooms;
    std::int64_t exportedCutawaySimKey = -1;
    std::optional<std::string> exportedFanGroundKey;
    int cutawayZoom = 2;
    int cameraOrientation = 0;
    SimsEngine::Simulation::TutorialEvents tutorialEvents;
    std::int16_t viewerMode = 0;
    std::int16_t viewerScale = 0;
    std::optional<int> lastButtonImage;
    std::int16_t lastButtonPerson = 0;
    bool saveDirty = false;
    int dialogResumeSpeed = 0;
    std::optional<std::string> simulationError;
    int loggedThreadErrors = 0;
    int loggedInteractionGuardErrors = 0;
    std::int16_t selectedSim = 0;
    bool familyMembershipChangedDuringTick = false;
    const bool profile_;
    std::chrono::nanoseconds tickTime{};
    std::chrono::nanoseconds animationTime{};
    double maxTickMs = 0;
    double maxAnimationMs = 0;
    std::chrono::steady_clock::time_point profileWindowStart{};
    int animationsTimed = 0;
    double nextAnimation = 0;
    float lastSubTickAlpha = 0;
    int ticksTimed = 0;
    struct PieHead {
        std::int16_t Sim = 0;
        std::int64_t Tick = 0;
        std::vector<AvatarSceneGeometry::PosedHeadMesh> Meshes;
    };
    std::optional<PieHead> pieHead;
    int viewLevel = 1;
    const bool traceActions;
    const bool testFixtureEnabled;
    bool testFixtureStartPositionUsed = false;
    std::unique_ptr<PluginHost> plugins;
    std::string packFingerprint;
    std::optional<std::string> corePackFingerprint;
    std::optional<std::string> explicitInstallRoot;
    std::unique_ptr<HitAudioRuntime> audio;
    std::unique_ptr<SimOutfits> engineOutfits;
    std::unique_ptr<SimAppearanceTransitionService> appearanceTransitions;
    std::optional<std::string> lastCheatCommand;
    std::pair<int, int> initialObjectValuation{};  // FurnishingsObjects, ArchitectureObjects
    FilePointer initialValuationLot;
    bool lotValuationEdited = false;
    std::shared_ptr<const DirectPackOverlay> packOverlay;
    // Worlds are told apart by address; an entry is dropped when its world is retired.
    std::map<const World*, std::size_t> neighborInventoryHandlers;
    std::map<const World*, std::shared_ptr<SimsEngine::Simulation::SimulationNoticeListener>> attachedNoticeWorlds;
    SimsEngine::Simulation::PictureInPictureOptions pictureInPicture;
    std::optional<FootstepSurfaceCache> footstepCache;
    std::map<const SimsEngine::Formats::IffFile*, std::pair<FilePointer, int>> architectureLayerValueCache;
    FilePointer cachedRoofLot;
    RoofInformation cachedRoofInfo;
    std::optional<std::vector<std::string>> cachedRoofStyles;
    FilePointer basementLot;
    bool basementCached = false;
    bool furnishingsCurveLoaded = false;
    std::optional<std::uint64_t> lastStreamedObjectsSignature;
    // Run's locals.
    struct Loop {
        std::shared_ptr<LineChannel> Input;
        std::chrono::steady_clock::time_point Start;
        double NextUpdate = 0, NextAudioTick = 0, NextScene = 0, TickEnd = 0;
        int ScheduledSpeed = 0;
        std::string LastDialogToken;
        std::optional<std::string> Pending;
    };
    Loop loop_;
    std::string VisibleDialogTokens() const;
    friend class SimsSDL::DirectState;
    FilePointer buildableLot;
    std::optional<SimsEngine::World::LotTiles> cachedEffectiveTiles;
    std::optional<std::vector<bool>> buildableMask;
    std::optional<std::vector<bool>> buildableLevel2Mask;
    int buildableUpperLevel = 0;
    std::vector<bool> unbuiltMask;  // what the two tile queries give without a lot
    FilePointer stateFloorsLot;
    std::optional<std::vector<int>> stateFloorsCache;
    int stateFloorsLevel = 0;
    FilePointer stateWallsLot;
    // The first eight bytes of each tile's wall record; the Json is several MB and is built when asked for.
    std::optional<std::vector<std::array<std::uint8_t, 8>>> stateWallsCache;
    int stateWallsLevel = 0;
    std::optional<std::vector<std::pair<float, float>>> cachedFurnishingsCurve;
    struct AutoSpeedLot {
        std::int16_t House = 0;
        std::chrono::steady_clock::time_point CheckedAt;
        bool Community = false;
    };
    std::optional<AutoSpeedLot> autoSpeedCommunityLot;
    struct WallPreviewCache {
        FilePointer Base;
        FilePointer Lot;
        std::string Key;
    };
    std::optional<WallPreviewCache> wallPreview;

    bool foundationQuoteOnly = false;
    HistoryStack undoStack;
    HistoryStack redoStack;
    std::map<std::int16_t, Token> liveTokens;
    std::unique_ptr<SimsEngine::World::FloorCatalog> floorCatalog;
    std::unique_ptr<SimsEngine::World::WallpaperCatalog> wallpaperCatalogCache;
    std::unique_ptr<SimsEngine::World::WallCatalog> wallCatalogCache;
    struct RoofPreviewCache {
        FilePointer Base;
        FilePointer Lot;
        SimsEngine::World::DrawnRoof Roof;
        float Pitch = 0;
        std::string Style;
        bool Refused = false;
    };
    std::optional<RoofPreviewCache> roofPreview;
    std::optional<SimsEngine::World::DrawnRoof> roofSelection;
    struct RoofSelectionLotCache {
        FilePointer Base;
        SimsEngine::World::DrawnRoof Roof;
        FilePointer Lot;
    };
    std::optional<RoofSelectionLotCache> roofSelectionLot;
    struct RoofCoverageCache {
        FilePointer Lot;
        std::map<int, std::shared_ptr<SimsEngine::World::LotRoofCoverage>> Levels;
    };
    std::optional<RoofCoverageCache> roofCoverage;
    std::map<std::uint32_t, std::optional<std::pair<int, int>>> dormerWindowSizes;
    XObject* tileCursor = nullptr;
};

}  // namespace SimsSimulation
