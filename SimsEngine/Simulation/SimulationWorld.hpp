#pragma once

// partial class SimulationWorld: SimulationWorld.cs, World.cs, World.*.cs, PictureInPicture.cs and
// SavedLotSerialization.cs.

#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <functional>
#include <set>
#include <span>

#include "SimsEngine/Formats/Neighbors.hpp"
#include "SimsEngine/Formats/ObjectState.hpp"
#include "SimsEngine/Formats/ObjectTypeTable.hpp"
#include "SimsEngine/Simulation/AvatarInventory.hpp"
#include "SimsEngine/Simulation/DialogPrimitive.hpp"
#include "SimsEngine/Simulation/GenericSimsCallRequestQueue.hpp"
#include "SimsEngine/Simulation/HeadlessSpecialEffectService.hpp"
#include "SimsEngine/Simulation/InteractionLifecycle.hpp"
#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/Simulation/OffLotTransit.hpp"
#include "SimsEngine/Simulation/PictureInPicture.hpp"
#include "SimsEngine/Simulation/SavedLotSerialization.hpp"
#include "SimsEngine/Simulation/SimulationClock.hpp"
#include "SimsEngine/Simulation/SimulationClockManager.hpp"
#include "SimsEngine/Simulation/UiEffectPrimitive.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"

namespace SimsEngine::Simulation {

// ---- World.OverheadFeedback.cs ----

enum class OverheadFeedbackKind {
    Currency,
    SkillUp,
    Magenta,
};

struct OverheadFeedbackEvent {
    std::int16_t PersonId = 0;
    OverheadFeedbackKind Kind{};
    std::string Text;
    std::uint32_t BackgroundRgb = 0;
    std::uint32_t ForegroundRgb = 0;
    int Delta = 0;
    int StartTick = 0;
    int ExpiresAtTick = 0;
    int StackIndex = 0;
};

// ---- SimulationWorld.cs ----

class FamePromotionChecks {
public:
    static const std::vector<int> DefaultFameStarThresholds;
    static const std::vector<int> DefaultFameFriendThresholds;
    static const std::vector<std::vector<int>> DefaultFameSkillThresholds;

    std::vector<int> FameStarThresholds;
    std::vector<std::vector<int>> FameSkillThresholds;
    std::vector<int> FameFriendThresholds;

    FamePromotionChecks();
    explicit FamePromotionChecks(const Formats::FameTuning& tuning);

    GenericSimsCallRecordTarget ToTarget() const;
    operator GenericSimsCallRecordTarget() const { return ToTarget(); }
    bool EvaluateFamePromotion(std::int16_t personId, const std::vector<std::int16_t>& personRecord,
                               SimulationWorld& world);
    bool TryDecrementFameStarPower(std::int16_t personId, const std::vector<std::int16_t>& personRecord,
                                   SimulationWorld& world);
};

// ---- Keys of the animation tables (tuples in the C#) ----

struct AvatarAnimationKey {
    std::uint8_t Source = 0;
    bool Child = false;
    int Index = 0;
    friend bool operator==(const AvatarAnimationKey&, const AvatarAnimationKey&) = default;
};
struct CustomWalkAnimationKey {
    std::uint32_t ObjectGuid = 0;
    int Index = 0;
    friend bool operator==(const CustomWalkAnimationKey&, const CustomWalkAnimationKey&) = default;
};
struct StandardWalkAnimationKey {
    std::uint16_t TableId = 0;
    int Index = 0;
    friend bool operator==(const StandardWalkAnimationKey&, const StandardWalkAnimationKey&) = default;
};
struct ObjectAnimationKey {
    int ObjectKey = 0;
    std::uint16_t TableId = 0;
    int Index = 0;
    friend bool operator==(const ObjectAnimationKey&, const ObjectAnimationKey&) = default;
};
struct ReachAnimationKey {
    bool Child = false;
    int Index = 0;
    friend bool operator==(const ReachAnimationKey&, const ReachAnimationKey&) = default;
};
struct TileKey {
    int X = 0;
    int Y = 0;
    int Level = 0;
    friend bool operator==(const TileKey&, const TileKey&) = default;
};
struct RelationshipPairKey {
    std::int16_t SourceNeighborId = 0;
    std::int16_t TargetNeighborId = 0;
    friend bool operator==(const RelationshipPairKey&, const RelationshipPairKey&) = default;
};

// Hash for the keys above.
struct SimulationKeyHash {
    static std::size_t Mix(std::size_t seed, std::size_t value) { return seed * 1000003u ^ value; }
    std::size_t operator()(const AvatarAnimationKey& k) const {
        return Mix(Mix(k.Source, k.Child), static_cast<std::size_t>(k.Index));
    }
    std::size_t operator()(const CustomWalkAnimationKey& k) const {
        return Mix(k.ObjectGuid, static_cast<std::size_t>(k.Index));
    }
    std::size_t operator()(const StandardWalkAnimationKey& k) const {
        return Mix(k.TableId, static_cast<std::size_t>(k.Index));
    }
    std::size_t operator()(const ObjectAnimationKey& k) const {
        return Mix(Mix(static_cast<std::size_t>(k.ObjectKey), k.TableId), static_cast<std::size_t>(k.Index));
    }
    std::size_t operator()(const ReachAnimationKey& k) const {
        return Mix(k.Child, static_cast<std::size_t>(k.Index));
    }
    std::size_t operator()(const TileKey& k) const {
        return Mix(Mix(static_cast<std::size_t>(k.X), static_cast<std::size_t>(k.Y)), static_cast<std::size_t>(k.Level));
    }
    std::size_t operator()(const RelationshipPairKey& k) const {
        return Mix(static_cast<std::size_t>(k.SourceNeighborId), static_cast<std::size_t>(k.TargetNeighborId));
    }
};

// A table of animation clips that can fill itself one object at a time. The per-object tables (custom walks, object animations) hold
// a clip for every name in a string table of every object file: about 16 MB for the base game, and a lot only uses a few objects.
// `Find` loads the group (all keys of one object guid) the first time it is asked for. `Count`, iteration and `Any` are for diagnostics
// and the pet walk check: iteration and `Count` load everything. The pointers `Find` returns stay valid until `Count` or iteration.
template <typename Key>
class LazyClipTable {
public:
    using ClipPtr = std::shared_ptr<const AvatarAnimationClip>;
    using Add = std::function<void(const Key&, ClipPtr)>;
    struct Source {
        std::function<void(std::uint32_t group, const Add&)> LoadGroup;
        std::function<void(const Add&)> LoadAll;  // every group, in the order the eager version added them
        std::function<bool()> Any;                // is there at least one key (null: ask LoadAll)
    };

    void Set(const Key& key, ClipPtr clip) { eager_.Set(key, std::move(clip)); }
    void SetSource(Source source) {
        std::lock_guard guard(lock_);
        source_ = std::move(source);
        lazy_.clear();
        loaded_.clear();
        allLoaded_ = false;
    }

    const ClipPtr* Find(const Key& key) const {
        if (const auto* hit = eager_.Find(key)) return hit;
        std::lock_guard guard(lock_);
        if (!source_.LoadGroup || allLoaded_) return nullptr;
        const auto group = GroupOf(key);
        if (loaded_.insert(group).second)
            source_.LoadGroup(group, [&](const Key& k, ClipPtr clip) { lazy_[k] = std::move(clip); });
        const auto found = lazy_.find(key);
        return found == lazy_.end() ? nullptr : &found->second;
    }

    bool Any() const {
        if (eager_.Count() > 0) return true;
        std::lock_guard guard(lock_);
        if (allLoaded_ || !source_.LoadAll) return !lazy_.empty();
        if (!anyKnown_) {
            if (source_.Any) {
                any_ = source_.Any();
            } else {
                any_ = false;
                source_.LoadAll([&](const Key&, ClipPtr) { any_ = true; });
            }
            anyKnown_ = true;
        }
        return any_ || !lazy_.empty();
    }

    std::size_t Count() const {
        LoadEverything();
        return eager_.Count();
    }
    auto begin() const {
        LoadEverything();
        return eager_.begin();
    }
    auto end() const { return eager_.end(); }

private:
    static std::uint32_t GroupOf(const CustomWalkAnimationKey& key) { return key.ObjectGuid; }
    static std::uint32_t GroupOf(const ObjectAnimationKey& key) { return static_cast<std::uint32_t>(key.ObjectKey); }

    void LoadEverything() const {
        std::lock_guard guard(lock_);
        if (allLoaded_ || !source_.LoadAll) return;
        source_.LoadAll([&](const Key& k, ClipPtr clip) { eager_.Set(k, std::move(clip)); });
        lazy_.clear();
        allLoaded_ = true;
    }

    mutable Base::Dictionary<Key, ClipPtr, SimulationKeyHash> eager_;
    mutable std::unordered_map<Key, ClipPtr, SimulationKeyHash> lazy_;
    mutable std::unordered_set<std::uint32_t> loaded_;
    mutable std::mutex lock_;
    mutable bool allLoaded_ = false, anyKnown_ = false, any_ = false;
    Source source_;
};

class SimulationWorld {
private:
    // Owns every XObject and XPerson. Declared first so that it is destroyed last.
    std::vector<std::unique_ptr<XObject>> arena_;

public:
    SimulationWorld();
    SimulationWorld(const SimulationWorld&) = delete;
    SimulationWorld& operator=(const SimulationWorld&) = delete;
    ~SimulationWorld();

    // ---- Arena (C++ only) ----
    template <typename T, typename... Args>
    T* New(Args&&... args) {
        return Own(std::make_unique<T>(std::forward<Args>(args)...));
    }
    template <typename T>
    T* Own(std::unique_ptr<T> item) {
        T* result = item.get();
        arena_.push_back(std::move(item));
        return result;
    }

    template <typename TValue>
    using ByShort = Base::Dictionary<std::int16_t, TValue>;
    using ClipPointer = std::shared_ptr<const AvatarAnimationClip>;
    using Registry = std::shared_ptr<Content::ObjectRegistry>;
    using FilePointer = std::shared_ptr<const Formats::IffFile>;
    using TablePointer = std::shared_ptr<const ITreeTable>;
    using InventoryMap = ByShort<std::vector<Formats::NeighborhoodData::InventoryItem>>;

    // ---- SimulationWorld.cs ----
    void CancelDirectPositionRoutes(XPerson* person);
    void CancelSyntheticDirectPositionRouteFor(XPerson* person);
    void CancelSyntheticDirectPositionRoutes();
    void OnStarPowerChange(std::int16_t personId, std::int16_t oldStars, std::int16_t newStars);
    bool EvaluateFamePromotion(std::int16_t personId);
    bool TryDecrementFameStarPower(std::int16_t personId);

    // ---- PictureInPicture.cs ----
private:
    static constexpr std::int16_t PictureInPictureCaptionTable = 0x131;
    static constexpr std::uint8_t PictureInPictureForceFlag = 0x08;
    static constexpr std::uint8_t PictureInPictureSnapshotFlag = 0x10;
    static std::int64_t s_pictureInPictureSequence;  // use std::atomic_ref

public:
    std::optional<PictureInPictureOptions> PictureInPicture;
    std::vector<PictureInPictureEvent> PictureInPictureEvents;
    bool AllowsPictureInPicture(XObject* me, std::uint8_t flags);

private:
    static bool TileInsideLotEdge(XObject* target);

public:
    void RecordPictureInPicture(XObject* me, XObject* stackObject, const SpecialEffectRequest& request,
                                const Content::BehaviorScope* scope = nullptr, std::int16_t treeId = 0);

private:
    std::optional<std::string> ScopeStringTableEntry(const Content::BehaviorScope* scope, std::int16_t treeId,
                                                     std::int16_t table, int index);

    // ---- SavedLotSerialization.cs ----
public:
    ByShort<Formats::ObjectTypeEntry> SavedObjectTypes;
    ByShort<XObject*> LoadedObjectInstances;
    std::unique_ptr<SavedObjectTypeRegistrationScope> BeginSavedObjectTypeRegistrationScope();
    void RollbackSavedObjectTypeRegistrations(SavedObjectTypeRegistrationScope& scope);
    std::int16_t RegisterSavedObjectType(const Formats::ObjectTypeEntry& definition, Formats::ObjectClass objectClass,
                                         const TablePointer& scope);

private:
    std::vector<Formats::LotObject> BuildLiveSavedObjectList(const Formats::LotObjects& source);
    Formats::ObjectState BuildLiveObjectState(XObject* live, std::int16_t typeIndex, int version,
                                              const Formats::ObjectState* baseState);
    Formats::LotObject FreshSavedObject(XObject* live, const Formats::ObjectTypeEntry& type, int version);

    // ---- World.CollisionIndex.cs ----
    class PersonCollisionIndex {
    public:
        std::vector<XObject*> Objects;
        bool IsCurrent(const SimulationWorld& world, int level) const;
        void Build(SimulationWorld& world, int level);
        std::span<const int> Query(const FootprintBounds& bounds);

    private:
        static constexpr int GridSize = LotGeometry::LotDimension;
        static constexpr int GridLimit = GridSize * 16;
        int stamp_ = -1;
        int level_ = 0;
        int count_ = 0;
        int personCount_ = 0;
        int unbucketedCount_ = 0;
        std::vector<int> persons_;
        std::vector<int> unbucketed_;
        std::array<int, GridSize * GridSize + 1> cellStart_{};
        std::array<int, GridSize * GridSize> cellCursor_{};
        std::vector<int> cellItems_;
        std::vector<int> gather_;
        std::vector<FootprintBounds> bounds_;
        std::vector<std::uint8_t> kind_;
    };
    std::unique_ptr<PersonCollisionIndex> personCollisionIndex_;

public:
    int PlacementMutationStamp = 0;
    int PersonCollisionIndexScopes = 0;
    void NotePlacementMutation() { PlacementMutationStamp++; }
    void EnterPersonCollisionScope();
    void ExitPersonCollisionScope() { PersonCollisionIndexScopes--; }

    // ---- World.GenericCalls.cs ----
    void RunGenericSimsCall11Native(XObject* me, std::int16_t temporary0, std::int16_t temporary1,
                                    std::int16_t temporary2, std::int16_t temporary3);

private:
    static void StoreGenericSimsCall11State(InteractionScopeTable& scope, XObject* source);

public:
    bool HasVisitorInventoryEntry(XPerson* person);
    void InitializePersonTypeRecord(XPerson* person);
    std::optional<std::int16_t> ActivePersonRecordId(int index);
    std::vector<GenericSimsCallChooserCandidate> GenericSimsCallChooserCandidates(
        XPerson* requestOwner, std::optional<int> viewerCenterX = std::nullopt,
        std::optional<int> viewerCenterY = std::nullopt);

private:
    std::optional<std::int16_t> TryMaterializeGenericSimsCallPerson(int typeRecordKey, int centerX, int centerY);

public:
    bool TryChooseGenericSimsCallPerson(std::int64_t requestId, int personRecordIndex);
    std::optional<std::int16_t> ScopedNeighborPersonRecordId(int personRecordKey);
    int PersonRecordIndex(XObject* item);
    std::vector<std::int16_t>* PersonRecordData(int personRecordIndex);
    void ApplySimulatorConstants(const Formats::SimulatorConstants& constants);
    bool InitializeAutonomyCandidate(XObject* item, XObject* root, const Formats::InteractionTable* interactions);

private:
    std::shared_ptr<NeighborState> PersonRecordNeighbor(int personRecordIndex);

public:
    int FameFriendStarPower(int personRecordIndex);
    bool MeetsFameFriendPowerGate(int personRecordIndex, int requiredFriendPower);
    std::optional<FamePromotionCandidate> EvaluateFamePromotion(int personRecordIndex,
                                                                const GenericSimsCallRecordTarget& target);
    static void ApplyFamePromotion(const FamePromotionCandidate& candidate);
    bool TryDecrementFameStarPower(int personRecordIndex, const std::vector<int>& fameStarThresholds);
    std::optional<PersonRecordSelection> EvaluatePersonRecordSelection(int index);
    void ApplyPersonRecordSelection(XObject* selected, ISimulationHost* host = nullptr);

private:
    void SetPersonSelectionFlags(XObject* person, std::uint8_t lowFiveBits, ISimulationHost* host);
    void SetMultiTilePersonSelectionFlags(XObject* person, std::uint8_t lowFiveBits, ISimulationHost* host);

public:
    std::int16_t EffectiveStateValue(XObject* item);
    int StateClass(std::int16_t state);
    void RunLotUpkeep(XObject* runningObject);
    void UpdatePersonRoomMotive(XPerson* person);
    void RefreshPersonRoomStateAfterMovement(XPerson* person);
    void RefreshPersonPlacementCallbacksAfterMovement(XPerson* person);

private:
    static void InvalidateAnimatorRootGrid(XPerson* person);
    void SetRoomLightsEnabled(std::uint16_t roomId, bool enabled);

public:
    bool SleepWritesWaitCell(XObject* item);
    void RefreshNeighborInteractionManager();
    XObject* ObjectById(std::int16_t id) const { return Objects.GetValueOrDefault(id); }
    void MaintainLotList(XObject* owner);
    void RemoveFromLotList(XObject* owner);
    XObject* FindInteractionObjectByTableWord(std::int16_t id);
    XObject* NeighborTableEntry(std::int16_t index);
    void SetNeighborTableEntry(std::int16_t index, XObject* item);
    int StackObjectCreateKey(std::int16_t index);
    int GenericSimsCall05Amount(XObject* item);
    bool TryGetGenericSimsCall05FamilyAmount(std::int16_t familyNumber, int& amount);

private:
    static int MultiplyAndTruncateX87(int value, float factor);

public:
    XObject* ObjectByStackObject(XObject* me, std::int16_t key);
    void SavePersonRecord(XPerson* person);
    void SaveAllPersistentPersonData();
    XObject* ObjectByTypeRecordKey(int key);
    void UpdateGenericSimsCallRequests();
    int TickSavedExecutionStacks(std::optional<int> tickCounter = std::nullopt);
    static void UpdateAnimatorBodyScale(XPerson* person, int simulationTick);

private:
    void FinishObjectSimulation(XObject* item);
    void ApplyPersonPostUpdate(XPerson* person, int tickCounter);

public:
    int AdvanceSimulationTick(bool advanceGameTime = false);
    int AdvanceSimulationTick(const SimulationClockControl& control, std::int16_t clockState28, int clockTickCounter,
                              const std::function<bool(XObject*, int)>& tickClockObject);
    void AdvanceClock(bool advanceGameTime = true, bool simulationTickCompleted = true);

private:
    void RefreshPendingRoomGroups();
    void CommitPendingObjectRemovals();

    // ---- World.InteractionsAndDialogs.cs ----
public:
    bool CancelInteractionAction(XPerson* person, int sequence);
    void ApplyStartedInteractionAction(XPerson* person, const std::shared_ptr<ActionQueueSlot>& action);
    bool RequestInteractionExit(XPerson* person, int actionSequence);
    void ApplyPersonObjectReferenceActionChanges(XPerson* person, XObject* subject);
    static bool TryDequeueInteractionAction(XPerson* person, std::shared_ptr<ActionQueueSlot>& action);
    float InteractionAttenuation(XPerson* person, const Formats::Interaction& interaction);
    // `item` is already owned by this world's arena, or owned by the caller for longer than the world.
    template <typename T>
    T* Add(T* item) {
        AddObject(item);
        return item;
    }
    template <typename T>
    T* Add(std::unique_ptr<T> item) {
        return Add(Own(std::move(item)));
    }

private:
    void AddObject(XObject* item);  // the body of Add<T>

public:
    bool Remove(std::int16_t id);
    bool KillObject(std::int16_t id);
    int RoomArea(std::int16_t roomId);
    bool FacingClear(int tileX, int tileY, int level, int facing);
    std::shared_ptr<const InteractionBehaviorActionList> GetInteractionBehaviorActions(XObject* me, int listIndex);
    ISimulationHost& RequireHost();
    ISimulationHost& RequireHost(const std::string& operation);
    ISimulationCareerHost& RequireCareerHost(const std::string& operation);
    ISimulationAutonomyHost& RequireAutonomyHost();
    IFamilyBudget& RequireFamilyBudget();
    FilePointer UiTextFile;
    std::optional<std::string> UiTextString(std::uint16_t tableId, int index);
    DialogWords Dialog;
    std::vector<std::shared_ptr<SimulationDialogRecord>> DialogRecords;

private:
    std::int64_t dialogSequence_ = 0;
    std::optional<int> dialogOwnedGenericSimsCall03PrimaryHandle_;

public:
    void SyncGenericSimsCall03DialogHandle();
    void DismissVisibleDialogRecords();
    std::shared_ptr<SimulationDialogRecord> DialogRecord(XObject* owner);
    std::optional<int> DialogRecordState(XObject* owner);
    bool HasVisibleBlockingDialog() const;
    bool HasVisibleDialog() const;
    XObject* DeferringDialogSoundOwner = nullptr;
    bool BlockedOnVisibleDialogThisSlice = false;
    std::vector<DeferredDialogSoundCue> TransientSliceSounds;
    ByShort<std::vector<DeferredDialogSoundCue>> DeferredDialogSounds;
    void FlushDeferredDialogSounds(SimulationDialogRecord& record);
    std::shared_ptr<SimulationDialogRecord> CreateMessageDialog(
        XObject* owner, XObject* icon, const std::string& title, const std::string& message,
        const std::optional<std::string>& yes, const std::optional<std::string>& no,
        const std::optional<std::string>& cancel, std::uint8_t kind = 0, bool blocking = true,
        bool awaitsResponse = true);
    std::shared_ptr<SimulationDialogRecord> CreateBookDialog(XPerson* owner, std::uint8_t style);

private:
    std::vector<SimulationBookAvailability> QuerySpellBookAvailability(XPerson* owner, std::uint8_t mode);
    bool RunMagicMadeQuery(XPerson* owner, const std::shared_ptr<const Content::BehaviorScope>& scope,
                           std::int16_t contextItemId, std::int16_t itemId);

public:
    void DismissDialogRecord(XObject* owner);
    void RespondMessageDialog(const std::string& token, std::uint8_t code,
                              const std::optional<std::string>& responseText = std::nullopt);
    void CompleteDialogRecord(const std::shared_ptr<SimulationDialogRecord>& record);

private:
    void ShowNextDialogRecord();

public:
    XObject* TutorialOwner = nullptr;
    Base::Dictionary<std::shared_ptr<StackFrame>, int> PrimitiveTicks;

    // ---- World.LifecycleAndHazards.cs ----
    int ComputeSaveHouseInfo(bool& lotHasHouse, int& lotSize, int& transitFilterFlags, int& familyFlagsMask);
    int ComputeSaveHouseInfo();

private:
    bool ComputeLotHasHouse(int lotSize);
    int CountNeighborInteractions(XObject* interactionObject);

public:
    int FriendshipThreshold = 25;
    float HouseYardScoreMultiplier = 0.33f;
    int HouseUpkeepPenaltyPerDirtyObject = 6;
    int HouseUpkeepPenaltyPerBrokenObject = 15;
    int HouseLayoutHistoryFillValue = 200;
    FindBestInteractionTuning SimulatorTuning;
    std::shared_ptr<const World::RoomScoreTuning> RoomScoreTuning;  // never null; set by the constructor

private:
    std::optional<bool> autonomyForced_;

public:
    std::optional<bool> AutonomyForced() const;
    void SetAutonomyForced(std::optional<bool> value);
    ByShort<std::int16_t> GlobalObjectTableEffectWords;
    std::vector<std::shared_ptr<RoutingSlotRequest>> LotRoutingSlots;
    bool RoutingEnabled = true;
    GlobalPersonState GlobalPerson;
    bool LotUpkeepManagerPresent = false;
    XObject* NeighborInteractionSubject = nullptr;
    std::vector<int> NeighborInteractionManagerTypeKeys;
    std::int16_t NeighborInteractionGlobalStateValue = 0;
    GenericSimsCall03ManagerState GenericSimsCall03State;
    XObject* GenericSimsCall23PersonSlotBase = nullptr;
    std::vector<XObject*> NeighborTableEntries;
    std::vector<int> ActivePersonRecordKeys;
    std::vector<int> PersonRecordKeys;
    std::vector<std::optional<std::int16_t>> PersonRecordNeighborIds;
    bool ActivePersonManagerPresent = false;
    std::optional<std::int16_t> StoredSlotPersonId;
    bool PersonRecordManagerPresent = false;
    std::optional<GenericSimsCallRecordTarget> GenericSimsCallRecordCallbackTarget;
    bool PersonSelectionOverride = false;
    static constexpr int GlobalCount = 0x40;
    std::vector<std::int16_t> Globals = std::vector<std::int16_t>(GlobalCount);
    std::vector<std::int16_t> NeighborhoodData = std::vector<std::int16_t>(16);
    std::optional<int> GenericSimsCall05ManagerWord164;
    std::optional<float> ArchitectureValueMultiplier;
    std::optional<int> ObjectValueGlobalWord50;
    std::optional<int> ObjectValueGlobalWord90;
    std::optional<int> ObjectValueGlobalWord9C;
    std::optional<int> ObjectValueGlobalWordA0;
    std::optional<int> ObjectValueGlobalWordA4;
    // Never null; InteractionTestEvaluator swaps in its own array and back.
    std::shared_ptr<std::vector<std::int16_t>> CheckTreeAds = std::make_shared<std::vector<std::int16_t>>();
    std::vector<StateClassEntry> StateClasses;
    Base::Dictionary<AvatarAnimationKey, ClipPointer, SimulationKeyHash> AvatarAnimationTable;
    LazyClipTable<CustomWalkAnimationKey> CustomWalkAvatarAnimationTable;
    Base::Dictionary<StandardWalkAnimationKey, ClipPointer, SimulationKeyHash> StandardWalkFallbackAnimationTable;
    LazyClipTable<ObjectAnimationKey> ObjectAvatarAnimationTable;
    std::function<void(std::int16_t, const AvatarAnimationSoundEvent&)> AnimationSound;
    bool AvatarAnimationRootOnly = false;
    ByShort<std::shared_ptr<InteractionScopeTable>> InteractionScopes;
    Base::Dictionary<int, std::int16_t> PersonTypeRecordSlots;
    ISimulationHost* Host = nullptr;
    std::function<bool(const std::string&, std::int16_t, bool, bool)> PlaySoundEvent;
    std::function<void(std::int16_t)> StopOwnerSounds;
    std::vector<std::function<void(std::int16_t)>> ObjectSoundsStopped;  // event
    std::function<void(TutorialFlashKind, std::int16_t, bool)> TutorialFlash;
    Base::HashSet<std::int16_t> PositionalSoundOwners;
    void StopObjectSounds(std::int16_t id);
    ISimulationCareerHost* CareerHost = nullptr;
    ISimulationAutonomyHost* AutonomyHost = nullptr;

    struct ExecutionLocationSnapshot {
        XObject* Me = nullptr;
        std::int16_t TreeId = 0;
        int Instruction = 0;
        std::uint16_t Opcode = 0;
        std::array<std::uint8_t, 8> Operand{};
        std::int16_t StackObjectKey = 0;
        XObject* StackObject = nullptr;
    };
    struct ExecutionLocationState {
        std::optional<ExecutionLocationSnapshot> Snapshot;
        std::optional<std::string> Override;
    };

private:
    std::optional<ExecutionLocationSnapshot> executionLocationSnapshot_;
    std::optional<std::string> executionLocationOverride_;

public:
    void SetExecutionLocation(XObject* me, std::int16_t treeId, int instruction, std::uint16_t opcode,
                              const std::array<std::uint8_t, 8>& operand, std::int16_t stackObjectKey,
                              XObject* stackObject);
    ExecutionLocationState CaptureExecutionLocation() const {
        return {executionLocationSnapshot_, executionLocationOverride_};
    }
    void RestoreExecutionLocation(const ExecutionLocationState& state);
    std::optional<std::string> CurrentExecutionLocation() const;
    void SetCurrentExecutionLocation(const std::optional<std::string>& value);
    // error.Data["executionLocation"]: where the last error that left a tree or thread was raised.
    std::optional<std::string> FaultExecutionLocation;
    // error.Data["tickingObject"]
    std::optional<std::int16_t> FaultTickingObject;
    bool DisplayRefreshRequested = false;
    IFamilyBudget* FamilyBudget = nullptr;
    INeighborhoodFamilies* NeighborhoodFamilies = nullptr;

    struct LotSwitchRequest {
        std::int16_t RawTargetHouse = 0;
        int PersonGuid = 0;
        std::int16_t FamilyNumber = 0;
        int CompanionGuid = 0;
        friend bool operator==(const LotSwitchRequest&, const LotSwitchRequest&) = default;
    };
    std::optional<LotSwitchRequest> PendingLotSwitch;

    std::function<void()> PersistNeighborhoodStateImmediately;
    std::function<void()> PersistLotSimulationStateImmediately;
    std::function<void(int)> ReleaseGenericSimsCall03PrimaryHandle;
    std::function<void(int)> ReleaseGenericSimsCall03SecondaryHandle;

    // (familyNumber, out houseNumber, out budget, out value)
    using FamilyValuationLookup = std::function<bool(std::int16_t, int&, int&, int&)>;
    FamilyValuationLookup TryLookupFamilyValuation;
    struct LotValuation {
        int Furnishings = 0;
        int Architecture = 0;
    };
    std::function<LotValuation()> LiveLotValuationProvider;
    std::function<std::vector<int>()> OccupiedVacationHousesProvider;
    // (out familyNumber, out hasMembers, out minResources)
    using ActiveFamilyUpkeepLookup = std::function<bool(std::int16_t&, bool&, std::vector<std::int16_t>&)>;
    ActiveFamilyUpkeepLookup TryLookupActiveFamilyUpkeep;

    std::vector<XObject*> WorldLotListEntries;
    void RunGenericSimsCallInitialization(int mode);
    void PersistNeighborhoodState();
    ISimulationMenuTextSources* MenuTextSources = nullptr;
    std::vector<std::int16_t> PendingRemovals;
    GenericSimsCallRequestQueue GenericSimsCallRequests;
    bool AutoProcessGenericSimsCallRequests = false;
    bool SelfRemovalEndsRun = true;
    std::int16_t& operator[](SimulationGlobal global) { return Globals.at(static_cast<std::size_t>(global)); }
    std::int16_t operator[](SimulationGlobal global) const { return Globals.at(static_cast<std::size_t>(global)); }
    const std::vector<XObject*>& ObjectTableEntries() const { return *objectTableEntries_; }

private:
    Base::Dictionary<TileKey, std::int16_t, SimulationKeyHash> tileRoots_;

public:
    int TileValueAt(int tileX, int tileY, int level);
    std::uint8_t BuildModeType6PlacementFlagsAt(int tileX, int tileY, int level);
    bool HasPlacementEligibilityAt(int tileX, int tileY, int level);
    void SetPlacementEligibilityAt(int tileX, int tileY, std::uint8_t value);
    bool BlocksRouteDirectionAt(const World::RoomMap& map, int tileX, int tileY, int direction);

private:
    std::optional<TileKey> TileCell(ObjectPosition position);
    void ReconcileObjectTileIndexAfterMapLoad();
    bool IsInSlotSubtree(XObject* target, XObject* root);
    void InsertTileRoot(XObject* item, std::optional<ObjectPosition> at = std::nullopt);
    void RemoveTileRoot(XObject* item, std::optional<ObjectPosition> at = std::nullopt);
    void DetachDirectPlacementLink(XObject* item, std::optional<ObjectPosition> at = std::nullopt);
    void UnplaceObjectFromGridOrSlot(XObject* item, std::optional<ObjectPosition> at = std::nullopt);
    void DetachFromFootprintSlot(XObject* item);
    void MoveTileRoot(XObject* item, ObjectPosition destination, XObject* placementContainer = nullptr,
                      std::int16_t placementSlotNumber = 0,
                      const std::function<void(XObject*)>& onPriorContainerDetached = nullptr);

public:
    void UpdateAdjacentChairFlag(int tileX, int tileY, int level);

private:
    void SetBuildModeType6PlacementFlag(XObject* item, ObjectPosition position, bool present);

public:
    std::vector<XObject*> ObjectsAtTile(int tileX, int tileY, int level);

private:
    XObject* RootObjectAtTile(int tileX, int tileY, int level);
    std::vector<XObject*> EnumerateSlotSubtree(XObject* root, Base::HashSet<std::int16_t>& activePath);

public:
    static bool BurnSourceOnLot(XObject* source);
    bool TryBurnTile(int tileX, int tileY, std::int16_t height, bool strictFlags, TreeStack* checkStack = nullptr);
    bool TryBurnTile(ObjectPosition position, bool strictFlags, TreeStack* checkStack = nullptr);

private:
    bool TryCreateBurnFire(ObjectPosition position, TreeStack* checkStack = nullptr);

public:
    void BeginObjectRemoval(XObject* item, int argument);

private:
    void RefreshInteractionAfterObjectRemoval(XObject* removed);

public:
    void DetachMultiTilePart(XObject* item);

private:
    struct ResetObjectSnapshot {
        XObject* Item = nullptr;
        ObjectPosition PreviousPosition{};
        Base::Dictionary<ObjectData, std::int16_t> PreservedData;
        XObject* Parent = nullptr;
        std::int16_t ParentSlot = 0;
        bool RestoreParentSlot = false;
        bool ValidPriorTile = false;
        XObject* DirectParent = nullptr;
        std::int16_t DirectSlot = 0;
    };
    ResetObjectSnapshot CaptureResetObjectSnapshot(XObject* item);
    void DetachAndInitializeResetObject(const ResetObjectSnapshot& snapshot);
    void ResetObjectAfterScriptError(XObject* item, TreeStack* activeStack);
    static Base::Dictionary<ObjectData, std::int16_t> PreservedInitializerData(XObject* item);
    void InitializeObjectData(XObject* item, const Base::Dictionary<ObjectData, std::int16_t>& preservedData);
    void FinishObjectInitializer(XObject* item, bool runTick, bool finishMultiTileMember = false,
                                 XObject* autonomyRoot = nullptr);

public:
    void InitializeCreatedObject(XObject* item);
    std::shared_ptr<NeighborState> BindPersonToNeighborRecord(XPerson* person);

private:
    void SyncPersonScopeWithNeighborInventory(XPerson* person, std::int16_t neighborId);

public:
    void InitializeCreatedPerson(XPerson* person);
    void ArriveCreatedPerson(XPerson* person);

private:
    std::shared_ptr<NeighborState> AddCreatedPersonNeighbor(XPerson* person, int typeKey);
    void RandomizeCreatedPersonInterests(XPerson* person);

public:
    void InitializeCreatedObjectGroup(const std::vector<XObject*>& group);

private:
    void PrepareCreatedObject(XObject* item);

public:
    bool CanPickUpObject(XObject* item);
    bool MoveObject(XObject* item, ObjectPosition destination, std::int16_t direction);
    bool CanSellObject(XObject* item);
    std::int16_t ObjectSaleValue(XObject* item);
    int SellObject(XObject* item);
    static int HandResaleValue(int baseSaleValue, int buildModeType);
    static bool IsInsideLotEdge(XObject* target);
    void DemolishObject(XObject* item, bool runCleanup = false);

private:
    static void RecomputeObjectAge(XObject* item, const SimulationDate& currentDate);
    void DepreciateObjectForDay(XObject* item);

public:
    Base::HashSet<std::uint32_t> ChangedCodeTypeGuids;
    ByShort<Formats::ObjectTypeEntry> CurrentObjectTypes;
    void ResetObjectsWithChangedCode();

    struct RemovedPackObject {
        std::string Guid;
        std::int16_t ObjectId = 0;
        std::string Name;
        int Refund = 0;
    };
    struct MigratedPackObject {
        std::string From;
        std::string To;
        std::int16_t ObjectId = 0;
    };
    struct PackMigrationResult {
        std::vector<RemovedPackObject> RemovedObjects;
        std::vector<MigratedPackObject> MigratedObjects;
        int Refund = 0;
        Base::HashSet<std::int16_t> ResetEntityIds;
    };
    struct GuidRemap {
        std::uint32_t From = 0;
        std::uint32_t To = 0;
    };
    PackMigrationResult ApplyPackObjectMigration(const Registry& registry, const ByShort<GuidRemap>& remappedByTypeIndex,
                                                 bool stripMissingObjects);
    void NotifyPersonObjectReferenceRecipients(XObject* subject);
    void HierSever(XObject* item);
    void ResetObjectForChangedCode(XObject* item);
    void ResetPersonState(XPerson* person) { ResetPersonForChangedCode(person); }

private:
    void ResetPersonForChangedCode(XPerson* person, bool notificationGuardHeld = false, XObject* subject = nullptr);
    void ResetPersonPlacementAfterChangedCode(XPerson* person);
    void ResetPersonAnimatorForChangedCode(XPerson* person);

public:
    void RunFunctionToCompletion(XObject* item, std::int16_t function, std::int16_t stackObject = 0);

private:
    void RunObjectResetInitializer(XObject* item);

public:
    std::int16_t ResolveCodeOwner(XObject* codeOwnerObject, const TablePointer& scope = nullptr);
    void RequestDisplayRefresh();
    XObject* ObjectTableEntry(std::int16_t index);
    HolderValue PlacementSpec(XObject* item);
    float SlotHeight(XObject* holder, int slot);
    Base::Dictionary<ReachAnimationKey, ClipPointer, SimulationKeyHash> ReachAvatarAnimationTable;
    std::vector<XObject*> RemovalGroupParents(XObject* item);
    int ActivePersonIndex(int position);
    struct FunctionEntryResult {
        std::int16_t Tree = 0;
        std::int16_t Check = 0;
    };
    static std::int16_t FunctionTreeId(XObject* item, std::int16_t function);
    static FunctionEntryResult FunctionEntry(XObject* item, std::int16_t function);
    static bool HasFunction(XObject* item, std::int16_t function) { return FunctionTreeId(item, function) != 0; }
    int ActivePersonCount() const;
    XPerson* ActivePersonAt(int position);
    XPerson* ResolveOrCreateActivePerson(int position);
    std::shared_ptr<InteractionScopeTable> InteractionExecutorScope(XObject* item);

    // ---- World.OverheadFeedback.cs ----
    static constexpr int OverheadFeedbackDurationTicks = 100;

private:
    std::vector<OverheadFeedbackEvent> overheadFeedback_;

public:
    void ClearOverheadFeedback() { overheadFeedback_.clear(); }
    void ProcessPersonMoneyOverhead(XPerson* person);
    std::vector<OverheadFeedbackEvent> ActiveOverheadFeedback(std::optional<int> tickCounter = std::nullopt);

private:
    void PruneExpiredOverheadFeedback(int nowTick);
    int CountActiveOverheadForPerson(std::int16_t personId);

    // ---- World.Placement.cs ----
public:
    bool FindLocation(XObject* stackObject, const FindLocationParams& parameters, ObjectPosition& found,
                      TreeStack* checkStack = nullptr);
    bool FindGoodLocation(XObject* item, int centerX, int centerY, ObjectPosition& found);

private:
    bool PassesFindLocationWaterChecks(int x, int y, int height, std::uint8_t flagC);

public:
    bool IsPoolTile(ObjectPosition position);

private:
    static void AdvanceFindLocationOffset(std::int16_t direction, int& offsetX, int& offsetY);

public:
    bool CanPlaceObject(XObject* item, ObjectPosition at, TreeStack* checkStack = nullptr);

private:
    bool PassesMultiTileMemberPlacementChecks(XObject* item, ObjectPosition requested, TreeStack* checkStack,
                                              bool hasRelativeObject = false,
                                              std::int16_t relativeObjectClockManagerIndex = 0);

public:
    int LastPortalPlacementFailureCode = 0;
    int LastPlacementFailureCode = 0;
    void ResetPlacementFailure();
    std::int16_t LastPlacementBlockingObjectId = 0;

private:
    static bool PassesPortalPlacementAlignmentCheck(XObject* item, ObjectPosition requested);
    bool PassesPortalWallStyleCheck(XObject* item, ObjectPosition requested);

public:
    bool CanPlaceRouteCandidate(XObject* item, ObjectPosition at, XObject* referenceObject, int referenceSlotIndex = -1,
                                TreeStack* checkStack = nullptr);
    bool CanUserPlaceReferencedSlot(XObject* item, ObjectPosition at, XObject* referenceObject,
                                    int referenceSlotIndex = -1);
    bool CanPlaceRelativeObject(XObject* item, ObjectPosition at, XObject* referenceObject, int referenceSlotIndex);

private:
    bool CanPlaceReferencedSlot(XObject* item, ObjectPosition at, XObject* referenceObject, int referenceSlotIndex);
    bool HasRelativePlacementCycle(XObject* item, XObject* referenceObject);
    bool IsBasementStairLanding(XObject* item, int tileX, int tileY);
    bool PassesUpperFloorPlacementCheck(XObject* item, ObjectPosition at);

public:
    std::int16_t InitializePortalRouteCosts(XObject* routeOwner);
    int ActiveLotDimension() const;

private:
    bool PassesCommonPlacementChecks(XObject* item, ObjectPosition at, bool hasRelativeObject = false,
                                     TreeStack* checkStack = nullptr,
                                     std::int16_t relativeObjectClockManagerIndex = 0);
    bool PassesFootprintCollisionCheck(XObject* candidate, ObjectPosition at, TreeStack* checkStack);
    bool CollidesWithObject(XObject* candidate, XPerson* candidatePerson,
                            const std::vector<std::int16_t>* candidateChain, ObjectPosition at,
                            const FootprintBounds& bounds, XObject* other, TreeStack* checkStack);
    bool CollidesWithIndexedObject(XObject* candidate, XPerson* candidatePerson, ObjectPosition at,
                                   const FootprintBounds& bounds, TreeStack* checkStack);
    bool PlacementNeighborCallbackFilters(XObject* candidate, XObject* other);
    std::vector<std::int16_t> MultiTileChainIds(XObject* item);
    static int PlacementManagerState(XObject* item, bool useLegacyObjectIdField = false);
    static bool HasGhostPlacementParentContext(XPerson* person);
    bool PlacementFunctionFiveAllowsOverlap(XObject* candidate, XObject* other, TreeStack* checkStack);

public:
    static FootprintBounds PlacementFootprintBounds(XObject* item, ObjectPosition at);
    bool FootprintIntersectsWall(const FootprintBounds& bounds, int level);

private:
    bool PassesWallPlacementCheck(XObject* item, int tileX, int tileY, int level);

public:
    static std::uint32_t RotatePlacementWallBit(std::uint32_t bit, int turns);
    void PlaceObject(XObject* item, ObjectPosition at, TreeStack* checkStack = nullptr,
                     XObject* placementContainer = nullptr, std::int16_t placementSlotNumber = 0,
                     MultiTilePlacementCursorGroup* cursorGroup = nullptr);
    std::shared_ptr<MultiTilePlacementCursorGroup> CreatePlacementCursorGroup(XObject* item);
    EditorPlacementResult PreviewEditorMove(XObject* item, ObjectPosition at, std::uint8_t directionFlag,
                                            TreeStack* checkStack = nullptr);
    bool MoveObjectFromEditor(XObject* item, ObjectPosition at, std::uint8_t directionFlag, TreeStack& checkStack);
    bool CanPlaceObjectFromEditor(XObject* item, ObjectPosition at, XObject*& referenceObject, int& referenceSlot,
                                  TreeStack* checkStack = nullptr);

private:
    void ApplyEditorFacing(XObject* item, const std::vector<XObject*>& members, std::uint8_t directionFlag);

public:
    void FaceCreatedObject(XObject* root, const std::vector<XObject*>& members, std::int16_t direction);
    void RotateObjectForPlacement(XObject* item, int quarterSteps);

private:
    struct EditorFacing {
        std::int16_t Direction = 0;
        std::optional<Formats::MultiTileState> State;
    };
    void RestoreEditorFacing(const Base::Dictionary<XObject*, EditorFacing>& original);
    void RotateContainedSlotChildren(XObject* member, int delta);

public:
    std::vector<XObject*> EnumerateContainedSlotChildren(XObject* member);
    XObject* ResolveParentContainer(XObject* item);

private:
    std::vector<EditorPlacementTile> EditorTiles(XObject* item, ObjectPosition requested,
                                                 const std::vector<XObject*>& members);
    void PlaceObjectCore(XObject* item, ObjectPosition at, TreeStack* checkStack, XObject* placementContainer,
                         std::int16_t placementSlotNumber, bool directClassCallback,
                         MultiTilePlacementCursorGroup* cursorGroup = nullptr);

public:
    void RefreshSavedPortalWallStyles();

private:
    void RefreshPortalWallStyleOverlay(XObject* member, bool resetToDefault = false);
    void RefreshPlacementWallAdjacency(XObject* item, TreeStack* checkStack);

public:
    void PlaceCreatedObject(XObject* created, ObjectPosition at);
    void PlaceCreatedObjectFromEditor(XObject* created, ObjectPosition at, XObject* referenceObject = nullptr,
                                      int referenceSlot = -1);

private:
    void RunEditorUserPlacementCallbacks(const std::vector<XObject*>& members);

public:
    void WakeSimulateOnPauseObjects();

private:
    static constexpr std::uint32_t WeatherControlGuid = 0xE4B85D21;
    static constexpr std::uint32_t DyingObjectFlag = 0x40u;

public:
    bool PlaceCreatedObjectInHand(XObject* holder, XObject* created);
    bool TryPlaceInFirstRealSlot(XObject* holder, XObject* item);

private:
    std::vector<XObject*> PlaceObjectOrMultiTileGroup(
        XObject* item, ObjectPosition at, const std::function<void(XObject*)>& placementCallback = nullptr,
        std::int16_t sourceParam5 = 0, TreeStack* checkStack = nullptr, bool directClassCallback = false,
        MultiTilePlacementCursorGroup* cursorGroup = nullptr, XObject* placementContainer = nullptr,
        std::int16_t placementSlotNumber = 0, const std::function<void(XObject*)>& onPriorContainerDetached = nullptr);
    bool TryApplyAssociatedPlacement(XObject* mover, XObject* associated, ObjectPosition requested,
                                     TreeStack* checkStack, XObject*& referenceObject, int& referenceSlot);
    int AssociatedPlacementDirection(XObject* candidate, ObjectPosition requested);
    bool IsAssociatedOffsetTileClear(ObjectPosition position);
    void ApplyAssociatedPlacementAdjustment(XObject* mover, int directionDelta, TreeStack* checkStack);
    void RefreshMultiTileOffsetsAfterRotation(XObject* item);
    static bool IsInsidePlacementLot(ObjectPosition position);
    static void RefreshAssociatedPlacementHelper(XObject* associated);
    static void UpdateMultiTileMoveRequest(XObject* item, ObjectPosition requested, std::int16_t sourceParam5);

public:
    std::vector<XObject*> MultiTileMembers(XObject* item);

private:
    static ObjectPosition MultiTileOffset(XObject* part);

public:
    std::vector<ThreadError> ThreadErrors;
    std::vector<InteractionGuardError> InteractionGuardErrors;
    bool CaptureExecutionTrace = false;
    std::vector<SimulationTraceEntry> ExecutionTrace;
    std::vector<AutonomyAttemptDiagnostic> AutonomyAttemptTrace;
    std::vector<SimulationPrimitiveResultTrace> PrimitiveResultTrace;
    std::vector<SimulationRouteCandidateTrace> RouteCandidateTrace;
    std::string LastRouteCandidateFailureReason;
    std::vector<SimulationNativeRouteTrace> NativeRouteTrace;
    std::vector<SimulationRouteSearchTrace> RouteSearchTrace;
    std::vector<SimulationTreeCallTrace> TreeCallTrace;
    std::vector<SimulationNamedTreeLookupTrace> NamedTreeLookupTrace;
    std::vector<SimulationInteractionTestTrace> InteractionTestTrace;
    std::vector<SimulationMissingAnimationTrace> MissingAnimationTrace;
    void ClearExecutionTraces();
    std::uint8_t Language = 1;
    std::optional<std::string> StringTableEntry(XObject* stackObject, XObject* me, std::int16_t table, int index);
    std::int16_t NeighborObjectKey(std::int16_t oneBasedIndex);
    std::int16_t NeighborBelongsToHouse(std::int16_t oneBasedIndex);
    std::int16_t NeighborWordE8(std::int16_t oneBasedIndex);
    std::int16_t NeighborFriendCount(std::int16_t oneBasedIndex);
    std::int16_t NeighborInteractionValue(std::int16_t oneBasedIndex);
    std::int16_t NeighborInteractionFlag(std::int16_t oneBasedIndex, int flagBit);
    std::int16_t NeighborInteractionCount(std::int16_t oneBasedIndex);
    int CountFamilyFriends(INeighborhoodFamilies& families, std::int16_t familyNumber);
    static int CountFamilyFriends(const Formats::Family& family, const Formats::Neighbors& neighbors,
                                  int friendshipThreshold = 50);
    static int CountFamilyFriends(const std::vector<std::uint32_t>& familyMemberGuids,
                                  const std::vector<Formats::Neighbor>& neighbors, int friendshipThreshold = 50);
    int CountFamilyFriends(const Formats::Family& family);

    // ---- World.TickAndAnimations.cs ----
    int AdvanceSimulationTick(const SimulationClockControl& control, std::int16_t clockState28, int clockTickCounter);
    void TickAvatarAnimations(XPerson* person);

private:
    void TickAnchorRootPinning(XPerson* person);

public:
    static bool ApplyAnimationTimeProperty(XPerson* person, AvatarAnimationPlayback& playback,
                                           const AvatarAnimationSoundEvent& prop);

private:
    void TickHeadPosture(XPerson* person);

public:
    static constexpr int StopPracticeFadeDurationMilliseconds = 200;

private:
    static constexpr float LastPracticePruneWeightThreshold = 1e-6f;

public:
    void StopCurrentAnimation(XPerson* person);
    void BeginPrimaryAnimation(XPerson* person, const std::shared_ptr<AvatarAnimationPlayback>& next);
    void StopReachAnimation(XPerson* person);

private:
    static bool UpdateAnimatorRootDirection(SimulationWorld& world, XPerson* person);

public:
    void ApplyAnimatorRouteEntryGate(XPerson* person, bool routeHeadingClamped);

private:
    bool AnimatorOutOfBounds(XPerson* person);
    void TickRouteLocomotionFade(XPerson* person);
    static void TickRouteFollowTransition(XPerson* person);
    void TickDeferredEndFollow(XPerson* person);

public:
    void StartPoolSwimExitPractice(XPerson* person);

private:
    void TickPoolSwimExit(XPerson* person);
    static void UpdateAnimatorWalkingScale(XPerson* person);

public:
    void UpdateCarryPractice(XPerson* person);
    void UpdateBackgroundPractice(XPerson* person);
    bool StartDirectPositionRoute(XPerson* person, ObjectPosition destination);

private:
    void ContinueDirectPositionRoutes();

public:
    bool EnqueueInteractionAction(XPerson* person, XObject* owner, const Formats::Interaction& interaction,
                                  std::uint8_t interactionId, int priority, XObject* secondary, bool secondarySpecified,
                                  int recordFlags);
    std::shared_ptr<const Formats::InteractionTable> EffectiveInteractions(XObject* obj);
    bool IsImmediateMenuInteraction(const ActionQueueSlot& choice);
    bool RunImmediateMenuInteraction(XPerson* person, const std::shared_ptr<ActionQueueSlot>& choice);
    bool EnqueueInteractionAction(XPerson* person, const std::shared_ptr<ActionQueueSlot>& candidate,
                                  bool headContinuation = false);

private:
    void InheritActionRecordText(ActionQueueSlot& destination, const ActionQueueSlot* source);

public:
    void StartFoundAction(XPerson* person, XObject* target, int key, int priority);

private:
    static bool EnqueueHeadContinuation(XPerson* person, const std::shared_ptr<ActionQueueSlot>& action);

public:
    bool RemoveQueuedActionsReferencing(XPerson* person, XObject* subject);

    // ---- World.cs ----
    struct LocomotionStride {
        float MarkerOneStride = 0;
        float MarkerTwoStride = 0;
    };
    std::function<std::optional<LocomotionStride>(XPerson*, const std::string&)> LocomotionStrideResolver;
    std::function<std::optional<HeadSeekGeometry>(XPerson*, XObject*)> HeadSeekGeometryResolver;
    std::function<std::optional<Base::Vector3>(XPerson*, const std::string&)> AnchorBoneWorldResolver;
    std::function<std::optional<bool>(std::uint16_t, XObject*, std::int16_t, const std::vector<std::int16_t>*)>
        GlobalSubroutineInterceptor;

private:
    struct DirectPositionRoute {
        std::shared_ptr<StackFrame> Frame;
        std::shared_ptr<TreeStack> Stack;
    };
    static std::int64_t s_uiMessageSequence;  // use std::atomic_ref
    ByShort<DirectPositionRoute> directPositionRoutes_;
    int visitorAvatarAnimationKey_ = 0;

public:
    int ActiveLotNumber = 0;
    HeadlessSpecialEffectService HeadlessSpecialEffects;
    std::vector<SimulationUiMessage> UiMessages;
    void RecordUiMessage(int message, const std::string& text);
    std::uint32_t RandomState = 1;
    std::uint32_t ObjectManagerRandomState = 1;
    std::shared_ptr<const Formats::SimulationState> SavedSimulationState;
    FilePointer GlobalSprites;
    Registry ObjectRegistry;
    std::shared_ptr<Simulation::FanSeasons> FanSeasons;
    void ReplaceSavedBudgetDays(const std::vector<Formats::BudgetDay>& days);
    void ReplaceSavedValuation(int fieldA0, int fieldA4);
    void LoadNeighborhoodData(const Formats::NeighborhoodData& data);

private:
    ByShort<std::shared_ptr<AvatarInventory>> neighborInventories_;

public:
    using InventoryChangedHandler = std::function<void(std::int16_t, AvatarInventory&)>;
    std::vector<InventoryChangedHandler> NeighborInventoryChanged;  // event
    void RaiseNeighborInventoryChanged(std::int16_t neighborId, AvatarInventory& inventory) {
        for (const auto& handler : NeighborInventoryChanged) handler(neighborId, inventory);
    }
    std::shared_ptr<AvatarInventory> NeighborInventory(std::int16_t neighborId);
    InventoryMap NeighborInventories;
    Base::Dictionary<std::uint32_t, std::shared_ptr<std::vector<std::int16_t>>> SharedTypeAttributes;
    std::shared_ptr<std::vector<std::int16_t>> GetOrCreateTypeAttributes(std::uint32_t guid, int minimumLength = 8);

private:
    static std::uint32_t ObjectGuid(XObject* item);
    static std::uint32_t TypeAttributesGuid(XObject* item);

public:
    std::shared_ptr<const Formats::LotObjects> SavedLotObjects;
    std::string NewCharacterName;
    ByShort<SavedObjectClass> SavedObjectClasses;
    int SavedObjectManagerVersion = 0;

    struct WrittenObjectManagerState {
        std::shared_ptr<Formats::IffFile> Lot;
        std::vector<std::int16_t> Written;
    };
    struct WrittenLotObjects {
        std::shared_ptr<Formats::IffFile> Lot;
        int Objects = 0;
    };
    WrittenObjectManagerState WriteSavedObjectManagerStateTo(const Formats::IffFile& lot);
    WrittenLotObjects WriteSavedLotObjectsTo(const Formats::IffFile& lot);
    std::optional<Base::Bytes> WriteSavedSimulationStateChunk();
    std::shared_ptr<Formats::IffFile> WriteSavedSimulationStateTo(const Formats::IffFile& lot);
    Base::Bytes WriteSavedTypeAttributesChunk(int version = 0x49, bool coded = true, bool swap = false);
    std::shared_ptr<Formats::IffFile> WriteSavedTypeAttributesTo(const Formats::IffFile& file, int version = 0x49);
    Base::Bytes WriteSavedNeighborhoodDataChunk(int version = 0x49, bool swap = false);
    std::uint32_t NextRandom();

private:
    std::shared_ptr<std::vector<XObject*>> objectTableEntries_ = std::make_shared<std::vector<XObject*>>();
    Base::HashSet<std::int16_t> activeAssociatedPlacementCallbacks_;
    int actionQueueSequence_ = 0;

public:
    void RestoreActionSequence(int sequence);

private:
    static const std::vector<std::uint8_t> PersonRecordFieldsVersion10;
    static const std::array<int, 2> FanRainwearPersonRecordFields;

public:
    std::shared_ptr<SimulationNoticeListener> NoticeListeners;
    void AddNoticeListener(const std::shared_ptr<SimulationNoticeListener>& listener);
    bool DispatchNotice(int message, int value);
    SimulationClock Clock;

private:
    std::optional<SimulationDate> explicitCurrentDate_;
    bool currentDateUsesGlobals_ = false;

public:
    std::optional<SimulationDate> CurrentDate() const;
    void SetCurrentDate(std::optional<SimulationDate> value);
    void UseSimulationGlobalsForCurrentDate() { currentDateUsesGlobals_ = true; }
    SimulationClockManager ClockManager;
    OffLotTransitManager OffLotTransit;
    int TreeStepLimit() const;
    // Ordered item IDs from MagicMasterSpells.iff STR# 15 (excluding reserved first entry).
    std::vector<std::int16_t> MagicMasterSpellItemIds;
    std::shared_ptr<const Simulation::PersonMotiveDecayTuning> PersonMotiveDecayTuning;
    std::vector<ActionQueueRemovalNotice> ActionQueueRemovalNotices;
    std::vector<Simulation::QueuedInteractionStartTrace> QueuedInteractionStartTrace;
    bool ActionStringDisplayActive = false;
    InteractionMenuContext* InteractionMenu = nullptr;
    bool ImmediateInteractionRunning = false;
    std::shared_ptr<ActionQueueSlot> ActiveImmediateAction;
    XPerson* ActiveImmediatePerson = nullptr;
    bool EvaluatingInteractionTest = false;
    bool ActionStringRecordWriteEnabled = true;
    ByShort<XObject*> Objects;
    Base::Dictionary<std::uint16_t, PersonRoomMotiveEntry> PersonRoomMotiveEntries;
    using RoomMaps = Base::Dictionary<int, std::shared_ptr<World::RoomMap>>;
    RoomMaps LotRoomMaps;
    int MaxIndexedLevel = 2;
    std::shared_ptr<World::LotTiles> LotTileFlags;
    std::shared_ptr<World::LotTerrain> LotTerrain;
    std::shared_ptr<World::LotFoundation> LotFoundation;
    Base::Dictionary<int, Base::Bytes> BuildModeType6PlacementGrids;
    Base::Dictionary<int, Base::Bytes> PlacementEligibilityGrids;
    Base::Dictionary<int, Base::Bytes> LotRoomLightMaps;
    std::shared_ptr<World::RoomLightCoordinateGrid> RoomLightCandidates;  // never null; set by the constructor
    bool FindLocationWaterOverride = false;
    bool MoveObjects() const { return FindLocationWaterOverride; }
    void SetMoveObjects(bool value) { FindLocationWaterOverride = value; }
    bool RoomManagerRecordsLoaded = false;
    float OutsidePersonRoomMotiveValue = 0;
    float RoomLightRadiusScalar = 0.0f;  // RoomLightCoordinateGrid.SimsExecutableInitialLightingScalar
    float RoomDaylightScalar = 1.0f;     // RoomRuntimeScalarDefaults.SimsExecutableInitialDaylightScalar
    float RoomDaylightAtCurrentClockPhase() const;
    std::uint32_t RoomManagerRefreshFlags = 0;

private:
    Base::HashSet<int> portalWallRefreshRequestedLevels_;
    Base::HashSet<int> portalGeometryRefreshRequestedLevels_;

public:
    const Base::HashSet<int>& PortalWallRefreshRequestedChannels() const { return portalWallRefreshRequestedLevels_; }
    const Base::HashSet<int>& PortalGeometryRefreshRequestedChannels() const {
        return portalGeometryRefreshRequestedLevels_;
    }
    std::vector<int> ConsumePortalWallRefreshRequests();
    std::vector<int> ConsumePortalGeometryRefreshRequests();
    std::vector<std::function<void(PortalWallRefreshCoordinate)>> PortalWallRefreshRequested;  // event

private:
    void MarkPortalGeometryRefreshRequested(int height);
    void MarkPortalWallRefreshRequested(int height, int tileX, int tileY);
    static PortalWallRefreshCoordinate MapPortalWallRefreshCoordinate(int tileX, int tileY, int height);

public:
    void LoadRoomMaps(const RoomMaps& roomMaps);
    void ReloadRoomMaps(const RoomMaps& roomMaps) { LoadRoomMaps(roomMaps); }

private:
    void ReconcileObjectRoomsAfterMapLoad();

public:
    bool HasRoomRecord(std::int16_t roomId);
    bool RoomIsOutside(std::int16_t roomId);
    RoomRefreshResult RefreshRoomRecord(std::uint16_t roomId);
    int RefreshDirtyRoomRecords(int roomGroup = 0);
    static float DisplayedRoomLight(const PersonRoomMotiveEntry& room);

private:
    static bool IsInsideLotForRoomLightCallback(XObject* item);
    void WriteRoomLightMap(const World::RoomMap& roomMap, std::uint16_t roomId, float light);

public:
    void SetObjectPosition(XObject* item, ObjectPosition position);

private:
    void SetObjectPosition(XObject* item, ObjectPosition position, std::set<XObject*>& visited);

public:
    ByShort<TablePointer> CodeOwnerScopes;
    ByShort<std::uint32_t> CodeOwnerTypeGuids;
    ByShort<std::shared_ptr<TreeStack>> SavedExecutionStacks;
    Simulation::InteractionLifecycle InteractionLifecycle;
    std::vector<FoundActionPushFailure> FoundActionPushFailures;
    std::vector<ObjectCreationDiagnostic> ObjectCreationTrace;
    std::vector<ObjectRemovalDiagnostic> ObjectRemovalTrace;
    std::vector<XObject*> WalkOrder;
    int SetToNextWalkHint = 0;
    Base::Dictionary<int, std::shared_ptr<const RouteExecutor::RouteWallRects>> RouteWallRectCache;
    std::vector<XObject*> InteractionLookupOrder;
    bool InteractionRefreshManagerEnabled = true;
    int InteractionRefreshTypeKey = 0;
    XObject* ActiveInteractionRefreshTarget = nullptr;
    bool InteractionContextsInvalidated = false;
    std::vector<XObject*> InteractionRefreshPendingObjects;
    std::vector<XObject*> InteractionRefreshDeferredObjects;
    int LotTransformParameter = 0;
    LotCoordinateBounds LotBounds = LotGeometry::TransformLotBounds(64, 0);
    void SetLotOrientation(int orientation);
    ByShort<std::shared_ptr<NeighborState>> Neighbors;
    std::shared_ptr<const Formats::Neighbors> SavedNeighbors;
    bool NeighborRosterComplete = true;
    int CompleteNeighborSlotPrefix = 0;
    bool RelationshipModuleDirtyFlag12 = false;
    bool PersistentPersonDataDirty = false;
    void SetPersistentNeighborPersonData(NeighborState& neighbor, PersonData field, std::int16_t value);
    std::int16_t InitializeRelationshipZodiac(
        NeighborState& neighbor, bool hasName,
        const std::function<std::int16_t(const std::vector<std::int16_t>&)>& compute);
    Base::HashSet<std::int16_t> DirtyRelationshipFamilies;
    Base::HashSet<std::int16_t> DirtyRelationshipNeighbors;
    Base::HashSet<RelationshipPairKey, SimulationKeyHash> DirtyRelationshipPairs;
    Base::HashSet<std::int16_t> DirtyPersistentPersonNeighborIds;
    const Base::HashSet<std::int16_t>& RemovedNeighbors() const { return removedNeighbors_; }
    const ByShort<std::uint32_t>& RemovedNeighborGuids() const { return removedNeighborGuids_; }
    std::function<bool(XPerson*)> TryInterceptConnectedVisitorRemoval;
    std::function<void(std::int16_t)> NotifyRemovedNeighborCleared;
    void ClearRemovedNeighbor(std::int16_t neighborId);
    void ClearAllRemovedNeighbors();

private:
    bool IsRemovedNeighborEntry(std::int16_t neighborId, std::uint32_t guid);

public:
    void MarkRelationshipsChanged(NeighborState& source, NeighborState& target);
    std::shared_ptr<Formats::IffFile> WriteSavedNeighborRelationshipsTo(const Formats::IffFile& neighborhood);

private:
    Base::HashSet<std::int16_t> removedNeighbors_;
    ByShort<std::uint32_t> removedNeighborGuids_;

public:
    static bool IsCharacter(const NeighborState& neighbor);
    std::vector<std::int16_t> DeleteUnhousedCharacters(const std::function<bool(int)>& isFamilyMember);
    bool DeleteCharacter(const std::shared_ptr<NeighborState>& neighbor,
                         const std::function<bool(int)>& isFamilyMember);
    std::vector<std::shared_ptr<NeighborState>> NeighborWalkOrder;
    std::shared_ptr<NeighborState> NeighborManagerEntry(std::int16_t oneBasedIndex);
    std::optional<std::int16_t> WaitInstructionOpcode(XObject* stackObject);
    void ClearWaitCounter(XObject* stackObject);
    std::function<XObject*(int)> ObjectFactory;
    std::function<std::optional<std::vector<XObject*>>(int)> ObjectGroupFactory;
    std::function<XObject*(int)> PlacementPreviewFactory;
    std::function<XObject*(int)> BuildCursorFactory;
    std::function<std::optional<std::vector<XObject*>>(int)> PlacementPreviewGroupFactory;
    void RemoveCreatedObjectGroup(XObject* item);
    std::int16_t NextObjectId();
    bool TileHasObject(int tileX, int tileY, int level, std::optional<int> guidKey);
    std::int16_t RoomAtTile(int tileX, int tileY, int level);
    bool TryGetRoomAtTile(int tileX, int tileY, int level, std::int16_t& room);
    bool TileHasRoomDividingDiagonal(int tileX, int tileY, int level);
    bool TileHasDiagonalWall(int tileX, int tileY, int level);
    bool CanPlaceCreatedObject(XObject* created, ObjectPosition at, XObject* relativeTo = nullptr,
                               TreeStack* checkStack = nullptr);
};

}  // namespace SimsEngine::Simulation
