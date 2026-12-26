#pragma once

#include <mutex>
#include <span>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Formats/ObjectState.hpp"
#include "SimsEngine/Formats/PersonState.hpp"
#include "SimsEngine/Formats/SlotTable.hpp"
#include "SimsEngine/Simulation/FindBestInteractionPrimitive.hpp"
#include "SimsEngine/Simulation/FindLocationParams.hpp"
#include "SimsEngine/Simulation/GenericSimsCallRequestQueue.hpp"
#include "SimsEngine/Simulation/Labels.hpp"
#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/Simulation/Names.hpp"
#include "SimsEngine/Simulation/ObjectPosition.hpp"
#include "SimsEngine/Simulation/RelationshipTable.hpp"
#include "SimsEngine/Simulation/RouteExecutor.hpp"
#include "SimsEngine/Simulation/SetMotiveChangePrimitive.hpp"
#include "SimsEngine/Simulation/SimulationCareerHost.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

struct EditorPlacementTile {
    int X = 0;
    int Y = 0;
    int Level = 0;
    friend bool operator==(const EditorPlacementTile&, const EditorPlacementTile&) = default;
};

struct EditorPlacementResult {
    bool Valid = false;
    std::string Status;
    std::vector<EditorPlacementTile> Tiles;
    XObject* ReferenceObject = nullptr;
    int ReferenceSlot = -1;
};

class MultiTilePlacementCursorGroup {
public:
    struct CursorMember {
        XObject* Source = nullptr;
        std::int16_t MasterId = 0;
        XObject* AssociatedObject = nullptr;
        bool Error15Gate = false;
    };

    std::int16_t LeadSourceId = 0;
    bool HasError15Gate(XObject* member) const;
    XObject* AssociatedObjectFor(XObject* member) const;
    static std::shared_ptr<MultiTilePlacementCursorGroup> Create(XObject* requested,
                                                                 const std::vector<XObject*>& sourceMembers);

private:
    MultiTilePlacementCursorGroup(std::int16_t leadSourceId, const std::vector<CursorMember>& members);

    Base::Dictionary<std::int16_t, CursorMember> members_;
};

struct PortalWallRefreshCoordinate {
    std::uint8_t First = 0;
    std::uint8_t Second = 0;
    std::uint8_t Level = 0;
    friend bool operator==(const PortalWallRefreshCoordinate&, const PortalWallRefreshCoordinate&) = default;
};

struct DeferredDialogSoundCue {
    std::string Name;
    std::int16_t OwnerId = 0;
    bool Pan = false;
    bool Zoom = false;
};

struct SimulationBookAvailability {
    std::int16_t ContextItemId = 0;
    std::int16_t ItemId = 0;
    bool Made = false;
};

// Dialog primitive state: 0 = waiting, 2..4 = completion response, 5 = dismissal.
class SimulationDialogRecord {
public:
    SimulationDialogRecord(std::string token, XObject* owner, XObject* icon, std::uint8_t kind, std::string title,
                           std::string message, std::optional<std::string> yes, std::optional<std::string> no,
                           std::optional<std::string> cancel, bool blocking = true, bool awaitsResponse = true);

    std::string Token;
    XObject* Owner = nullptr;
    XObject* Icon = nullptr;
    std::uint8_t Kind = 0;
    std::string Title;
    std::string Message;
    std::optional<std::string> Yes;
    std::optional<std::string> No;
    std::optional<std::string> Cancel;
    std::optional<std::string> ResponseText;
    bool Blocking = true;
    bool AwaitsResponse = true;
    int State = 0;
    bool Visible = true;
    std::optional<std::vector<SimulationBookAvailability>> BookAvailability;
    std::optional<std::uint8_t> BookMode;  // 0 = child spellbook, 1 = adult spellbook, 2 = cookbook
    std::optional<bool> HideBookItem9;
    std::optional<bool> HideBookItem4;
    std::shared_ptr<const Formats::IffFile> ImageFile;
    std::uint16_t ImageBitmapId = 0;
    std::optional<std::vector<DeferredDialogSoundCue>> DeferredSounds;
};

class AssociatedPlacementHelper {
public:
    XObject* Owner = nullptr;
    float Value80 = 0;
    float Value84 = 0;
    float Value88 = 0;
    bool FlagD9 = false;
    void Initialize(XObject* owner) { Owner = owner; }
    void RefreshAfterMove();
};

class GenericSimsCallRecordTarget {
public:
    std::vector<int> FameStarThresholds;
    // Ordered by skill: cooking, mechanical, charisma, body, logic, creativity.
    std::vector<std::vector<int>> FameSkillThresholds;
    std::vector<int> FameFriendThresholds;
    static GenericSimsCallRecordTarget FromFameTuning(const Formats::FameTuning& tuning);
};

struct FamePromotionCandidate {
    std::vector<std::int16_t>* PersonData = nullptr;  // the record's own array
    std::int16_t CurrentStarPower = 0;
    int FriendPowerThreshold = 0;
};

struct ObjectCreationDiagnostic {
    std::int16_t SourceObjectId = 0;
    std::int16_t CreatedObjectId = 0;
    int GuidKey = 0;
    std::uint8_t Mode = 0;
    std::uint8_t Flags = 0;
    std::optional<std::string> Location;
    std::optional<ObjectPosition> RequestedPosition;
    std::int16_t RelativeObjectId = 0;
    std::optional<bool> PlacementAccepted;
};

struct ObjectRemovalDiagnostic {
    std::int16_t SourceObjectId = 0;
    std::int16_t SelectedObjectId = 0;
    std::int16_t EffectiveTargetId = 0;
    std::optional<std::string> Location;
};

struct FootprintBounds {
    int MaxX = 0;
    int MaxY = 0;
    int MinX = 0;
    int MinY = 0;
    friend bool operator==(const FootprintBounds&, const FootprintBounds&) = default;
};

class ObjectFootprintSlot {
public:
    float X = 0;
    float Y = 0;
    float Height = 0;
    std::int16_t OccupantObjectId = 0;
    int HeightCode = 0;
    int Standing = 0;
    int Sitting = 0;
    static std::shared_ptr<ObjectFootprintSlot> FromDefinition(const Formats::Slot& slot);
};

class XObject {
public:
    static constexpr int DataCount = 0x48;
    static constexpr int DefinitionCount = 0x6c;
    static constexpr float UnallocatedPortalRouteCost = 0.0f;
    static constexpr float UninitializedPortalRouteCost = 10001.0f;

    XObject(std::int16_t id, std::vector<std::int16_t> definition, int attributes = 0);
    virtual ~XObject() = default;
    XObject(const XObject&) = delete;
    XObject& operator=(const XObject&) = delete;

    std::int16_t Id = 0;
    std::optional<Formats::ObjectClass> RuntimeClass;
    std::int16_t ClockManagerIndex = 0;
    std::vector<std::int16_t> Definition;
    std::vector<std::int16_t> Attributes;
    std::vector<std::int16_t> Temporaries = std::vector<std::int16_t>(8);
    std::vector<std::int16_t> Data = CreateData();
    std::optional<std::string> Name;
    std::vector<std::int16_t> MyList;
    bool PositionRefreshPending = false;
    Base::Dictionary<std::int16_t, float> PortalRouteCosts;
    float PortalRouteCostAt(std::int16_t routeId) const;
    void SetPortalRouteCost(std::int16_t routeId, float cost);
    void ResetAllocatedPortalRouteCosts();

private:
    static std::vector<std::int16_t> CreateData();

public:
    std::int16_t SleepGateWord7C() const { return Data[static_cast<int>(ObjectData::LockoutCount)]; }
    void SetSleepGateWord7C(std::int16_t value) { Data[static_cast<int>(ObjectData::LockoutCount)] = value; }
    std::int16_t StateValue = 0;
    virtual std::int16_t SelectionWord5CC() const { return selectionWord5CC_; }
    virtual void SetSelectionWord5CC(std::int16_t value) { selectionWord5CC_ = value; }
    virtual std::int16_t SelectionWord606() const { return selectionWord606_; }
    virtual void SetSelectionWord606(std::int16_t value) { selectionWord606_ = value; }
    int TableWord10C = 0;
    bool LotUpkeepGateByte14C = false;
    bool LotUpkeepPointer128Present = false;
    std::vector<std::int16_t> LotUpkeepMinimumResources = std::vector<std::int16_t>(6);
    int GenericSimsCall1BRawWord13C = 0;
    XPerson* StoredPersonPointer10C = nullptr;
    std::int16_t RoomWord84() const { return Data[static_cast<int>(ObjectData::Room)]; }
    void SetRoomWord84(std::int16_t value) { Data[static_cast<int>(ObjectData::Room)] = value; }
    std::int16_t RoomChangeNoticeGateWord58 = 0;
    std::int16_t RemovalCallbackWord14 = 0;
    int ObjectValueWord118 = 0;
    int ObjectValueWord11C = 0;
    int NeighborTableWord08 = 0;
    std::int16_t NeighborInteractionTargetWordEE = 0;
    std::int16_t NeighborInteractionWordF6 = 0;
    int NeighborInteractionCountWord120 = 0;
    std::int16_t NeighborInteractionWordFA = 0;
    std::int16_t NeighborInteractionWord612 = 0;
    std::uint32_t NeighborInteractionFlagsWord138 = 0;
    std::uint8_t NeighborInteractionStateByte124 = 0;

private:
    std::vector<XObject*> neighborSubobjectReferences_;

public:
    const std::vector<XObject*>& NeighborSubobjectReferences() const { return neighborSubobjectReferences_; }
    bool HasNeighborSubobjectReference(const XObject* neighbor) const;
    bool AddNeighborSubobjectReference(XObject* neighbor);
    bool RemoveNeighborSubobjectReference(XObject* neighbor);

private:
    std::shared_ptr<std::vector<XObject*>> objectTableEntries_ = std::make_shared<std::vector<XObject*>>();

public:
    std::vector<XObject*>& ObjectTableEntries() const { return *objectTableEntries_; }
    Base::Dictionary<std::int16_t, std::int16_t> ObjectTableEffectWords;
    Simulation::FootprintBounds FootprintBounds;
    std::optional<std::int16_t> FootprintBoundsDirection;
    std::vector<XObject*> LotListEntries;
    std::uint32_t Flags = 0;
    bool PrepareClockSpecialUpdate();
    std::vector<Formats::ObjectStackFrame> SavedStack;
    int SavedStackSize = 0;
    std::optional<Formats::MultiTileState> SavedMultiTileState;
    std::optional<ObjectPosition> MultiTileMovePositionState;
    std::int16_t MultiTileMoveFlag1B0 = 0;
    std::int16_t MultiTileMoveValue1C4 = 0;
    std::int16_t MultiTileMoveValue1C6 = 0;
    std::shared_ptr<Simulation::AssociatedPlacementHelper> AssociatedPlacementHelper;
    bool AssociatedPlacementExtensionFlag180 = false;
    XObject* MultiTileMoveAssociatedObject = nullptr;
    float MultiTileMoveValue1C0 = 0;
    std::int16_t MultiTileMasterId = 0;
    std::int16_t InteractionScopeKey5CA = 0;
    std::int16_t MultiTileNextId = 0;

private:
    std::int16_t requestKey_ = 0;

public:
    std::int16_t RequestKey() const { return requestKey_; }
    void SetRequestKey(std::int16_t value) {
        requestKey_ = value;
        HasRequestKey = true;
    }
    bool HasRequestKey = false;
    std::int16_t StackObjectKey() const { return HasRequestKey ? requestKey_ : Id; }
    XObject* ObjectTableEntry(std::int16_t index) const;
    void SetObjectTableEntry(std::int16_t index, XObject* item);
    void AttachObjectTable(std::shared_ptr<std::vector<XObject*>> table) { objectTableEntries_ = std::move(table); }
    void SetObjectTableEffectWord(std::int16_t index, std::int16_t value) { ObjectTableEffectWords.Set(index, value); }
    void SetInteractionExecutorFloat(int selector, float value);
    void SetInteractionExecutorWord(int offset, std::int16_t value);
    // Entry 0 is the tile-overlap chain; container attachment slots start at index 1.
    std::vector<std::int16_t> Slots;
    std::vector<Formats::Slot> DefinitionSlots;
    std::vector<std::shared_ptr<ObjectFootprintSlot>> FootprintSlots;
    std::vector<std::shared_ptr<RoutingSlotRequest>> RoutingSlots;
    std::vector<std::shared_ptr<ObjectRuntimeSlot>> RuntimeSlots;
    std::vector<std::int16_t> DynamicSpriteFlags;
    // Shared between the objects of one type (SimulationWorld::SharedTypeAttributes). Never null.
    std::shared_ptr<std::vector<std::int16_t>> TypeAttributes = std::make_shared<std::vector<std::int16_t>>();
    std::int16_t InteractionBehaviorSavedWord = 0;
    Base::Dictionary<int, float> InteractionExecutorFloats;
    Base::Dictionary<int, std::int16_t> InteractionExecutorWords;
    std::shared_ptr<Simulation::TypeRecord> TypeRecord;
    ObjectPosition Position{};
    RelationshipTable Relationships;

    std::int16_t& operator[](ObjectData field) { return Data.at(static_cast<std::size_t>(field)); }
    std::int16_t operator[](ObjectData field) const { return Data.at(static_cast<std::size_t>(field)); }

private:
    std::int16_t selectionWord5CC_ = 0;
    std::int16_t selectionWord606_ = 0;
};

class TypeRecord {
public:
    explicit TypeRecord(int key) : Key(key) {}

    int Key = 0;
    std::uint8_t ExtensionFlagsCC = 0;
    std::optional<std::int16_t> AlternativeObjectPrice;
    bool RuntimeExtension88Initialized = false;
    std::int16_t ObjectType = -1;
    std::int16_t SubIndex = 0;
    std::int16_t ObjectVersion = 0;
    std::optional<std::int16_t> AnimatorBodyStringMode;
    std::optional<std::vector<std::uint16_t>> FunctionTable;
    std::optional<std::vector<std::uint16_t>> FunctionCheckTable;
    std::optional<int> AlternativeTypeKey;
    std::uint16_t FootprintMask = 0;
    int AnimationKey = 0;
    std::optional<std::string> Name;
    std::optional<std::string> CatalogName;
    std::optional<std::string> CatalogDescription;
    std::shared_ptr<const ITreeTable> BehaviorScope;
    std::shared_ptr<const Formats::InteractionTable> Interactions;
    std::int16_t AutonomyAlternativeTypeFlag = 0;
};

struct GatedObjectCallbackRequest {
    int First = 0;
    int Second = 0;
    int Third = 0;
    int Fourth = 0;
};

struct AvatarAnimationEvent {
    int TimeMilliseconds = 0;
    std::int16_t Value = 0;
    static int MotionFrameToMilliseconds(int frame, int motionFrameCount, float durationMilliseconds);
    static AvatarAnimationEvent FromMotionFrame(int frame, std::int16_t value, int motionFrameCount,
                                                float durationMilliseconds);
    friend bool operator==(const AvatarAnimationEvent&, const AvatarAnimationEvent&) = default;
};

struct AvatarAnimationSoundEvent {
    int TimeMilliseconds = 0;
    std::string PackId;
    std::string Resource;
    std::string Cue;
    bool Loop = false;
    bool Stop = false;
    std::string BoneName;
    friend bool operator==(const AvatarAnimationSoundEvent&, const AvatarAnimationSoundEvent&) = default;
};

struct AvatarAnimationMarker {
    float NormalizedTime = 0;
    std::string Bone;
    friend bool operator==(const AvatarAnimationMarker&, const AvatarAnimationMarker&) = default;
};

struct HeadSeekGeometry {
    Base::Vector2 Actor;
    Base::Vector2 HeadFake;
    Base::Vector2 Target;
};

using RootMotionSamples = std::shared_ptr<const std::vector<Base::Vector3>>;

struct RootMotion {
    Base::Vector3 Offset;
    RootMotionSamples Samples;
};

// Lazy<(Vector3 Offset, IReadOnlyList<Vector3>? Samples)>
class LazyRootMotion {
public:
    explicit LazyRootMotion(std::function<RootMotion()> build) : build_(std::move(build)) {}
    const RootMotion& Value() {
        std::call_once(once_, [this] { value_ = build_(); });
        return value_;
    }

private:
    std::function<RootMotion()> build_;
    std::once_flag once_;
    RootMotion value_;
};

struct AvatarAnimationClip {
    std::string Name;
    int FrameCount = 0;
    std::vector<AvatarAnimationEvent> Events;
    std::optional<std::vector<AvatarAnimationSoundEvent>> SoundEvents;
    float StandardDistance = 0;
    Base::Vector3 StandardOffset() const { return lazyRootMotion_ ? lazyRootMotion_->Value().Offset : standardOffset_; }
    void SetStandardOffset(Base::Vector3 value) { standardOffset_ = value; }
    RootMotionSamples StandardRootMotionSamples() const {
        return lazyRootMotion_ ? lazyRootMotion_->Value().Samples : standardRootMotionSamples_;
    }
    void SetStandardRootMotionSamples(RootMotionSamples value) { standardRootMotionSamples_ = std::move(value); }
    float DurationMilliseconds = 0;
    std::optional<AvatarAnimationMarker> LocomotionMarkerOne;
    std::optional<AvatarAnimationMarker> LocomotionMarkerTwo;

    AvatarAnimationClip(std::string name, int frameCount, std::vector<AvatarAnimationEvent> events,
                        std::optional<std::vector<AvatarAnimationSoundEvent>> soundEvents = std::nullopt,
                        float standardDistance = 0.0f, Base::Vector3 standardOffset = {},
                        RootMotionSamples standardRootMotionSamples = nullptr, float durationMilliseconds = 0.0f,
                        std::optional<AvatarAnimationMarker> locomotionMarkerOne = std::nullopt,
                        std::optional<AvatarAnimationMarker> locomotionMarkerTwo = std::nullopt,
                        std::shared_ptr<LazyRootMotion> lazyRootMotion = nullptr);

private:
    std::shared_ptr<LazyRootMotion> lazyRootMotion_;
    Base::Vector3 standardOffset_;
    RootMotionSamples standardRootMotionSamples_;
};

// Stores vector components as primitive arrays for save compatibility.
struct AvatarAnimationPlaybackState {
    std::string Name;
    int FrameCount = 0;
    std::vector<AvatarAnimationEvent> Events;
    std::optional<std::vector<AvatarAnimationSoundEvent>> SoundEvents;
    float StandardDistance = 0;
    std::vector<float> StandardOffset;
    std::optional<std::vector<std::vector<float>>> StandardRootMotionSamples;
    float DurationMilliseconds = 0;
    bool Backwards = false;
    bool Loop = false;
    float Frame = 0;
    bool EndReached = false;
    bool RouteDriven = false;
    std::uint8_t EventsRun = 0;
    int NextEventIndex = 0;
    int NextSoundEventIndex = 0;
    std::vector<std::int16_t> EventQueue;
    std::vector<AvatarAnimationSoundEvent> SoundEventQueue;
    bool InterpolatePose = true;
    bool Interruptible = false;
    bool PoolSwimExit = false;
    std::int64_t PracticeStartOrder = 0;
    float PracticeWeight = 1.0f;
    bool PracticeWeightFadeActive = false;
    std::optional<int> PracticeWeightFadeStartMils;
    std::optional<int> PracticeWeightFadeEndMils;
    std::optional<float> PracticeWeightFadeStart;
    std::optional<float> PracticeWeightFadeTarget;
    std::optional<AvatarAnimationMarker> LocomotionMarkerOne;
    std::optional<AvatarAnimationMarker> LocomotionMarkerTwo;
    std::optional<int> LastPracticeApplyMils;
    std::optional<float> PracticeScale;
    int PracticePriority = 0;
    bool AllowUnblendedOverride = true;
    std::optional<std::string> AnchorBone;
};

class AvatarAnimationPlayback {
public:
    AvatarAnimationPlayback(std::shared_ptr<const AvatarAnimationClip> clip, bool backwards, bool loop,
                            std::optional<int> startedAtMils = std::nullopt);

    std::int64_t PracticeStartOrder = 0;  // the constructor takes the next number
    std::shared_ptr<const AvatarAnimationClip> Clip;
    bool Backwards = false;
    bool Loop = false;
    std::optional<int> LastPracticeApplyMils;
    float PracticeScale = 1.0f;
    float Frame = 0;
    bool EndReached = false;
    bool InterpolatePose = true;
    bool RouteDriven = false;
    bool Interruptible = false;
    bool PoolSwimExit = false;
    float PracticeWeight = 1.0f;
    int PracticePriority = 0;
    bool AllowUnblendedOverride = true;
    std::optional<std::string> AnchorBone;

    bool IsPracticeWeightFadeActive() const { return practiceWeightFadeActive_; }
    void FadePracticeWeight(int startMils, int endMils, float startWeight, float targetWeight);
    float EvaluatePracticeWeight(int animatorMils, float subTickAlpha = 0.0f) const;

private:
    void ApplyPracticeWeightFade(int animatorMils);

public:
    void SetFrame(float frame) { Frame = frame; }
    void AdvanceRouteFrame(float targetFrame, bool queueSoundEvents);
    void SetPracticeScale(float scale) { PracticeScale = scale; }
    std::uint8_t EventsRun = 0;
    std::vector<std::int16_t> EventQueue;
    std::vector<AvatarAnimationSoundEvent> SoundEventQueue;
    AvatarAnimationPlaybackState SaveState() const;
    static std::shared_ptr<AvatarAnimationPlayback> RestoreState(const AvatarAnimationPlaybackState& state);

private:
    static void AdvancePracticeOrder(std::int64_t value);

public:
    void Tick(bool deliverAnimationEvents = true, std::optional<int> animatorMils = std::nullopt);
    std::optional<std::int16_t> TakeMissingExpectedEvent(std::int8_t expectedCount,
                                                         std::optional<bool> backwardsOverride = std::nullopt);
    bool TryConsumeExpectedEvent(std::int16_t value, std::int8_t expectedCount, std::int16_t& expectedValue,
                                 std::optional<bool> backwardsOverride = std::nullopt);

private:
    static std::int64_t nextPracticeStartOrder_;  // use std::atomic_ref
    int nextEventIndex_ = 0;
    int nextSoundEventIndex_ = 0;
    bool practiceWeightFadeActive_ = false;
    int practiceWeightFadeStartMils_ = 0;
    int practiceWeightFadeEndMils_ = 0;
    float practiceWeightFadeStart_ = 0;
    float practiceWeightFadeTarget_ = 0;
};

struct GenericSimsCallRequestResult {
    std::int16_t Temporary0 = 0;
    std::int16_t Temporary1 = 0;
    int Status = 0;
};

struct GenericSimsCallRequestCompletion {
    std::int16_t Temporary0 = 0;
    std::int16_t Temporary1 = 0;
    bool Succeeded = false;
    std::optional<int> TargetTypeRecordKey;
};

struct PersonActionRequest {
    XObject* Target = nullptr;
    int Priority = 0;
    bool Flag = false;
};

struct FoundActionPushFailure {
    std::int16_t PersonId = 0;
    std::int16_t TargetId = 0;
    std::int16_t Key = 0;
    std::int16_t ActionTree = 0;
    std::string Reason;
};

class PersonRuntimeObjectReference {
public:
    explicit PersonRuntimeObjectReference(XObject* target, std::uint8_t state84 = 0, int rawWord90 = 0,
                                          int rawWord28 = 0)
        : Target(target), State84(state84), RawWord90(rawWord90), RawWord28(rawWord28) {}
    XObject* Target = nullptr;
    std::uint8_t State84 = 0;
    int RawWord90 = 0;
    int RawWord28 = 0;
};

class PersonRuntimeStateRecord {
public:
    explicit PersonRuntimeStateRecord(XObject* target = nullptr, int rawWord28 = 0)
        : Target(target), RawWord28(rawWord28) {}
    XObject* Target = nullptr;
    int RawWord28 = 0;
};

struct PersonObjectReference {
    std::int16_t SavedObjectKey = 0;
    XObject* Target = nullptr;
    int Value = 0;
    bool Flag = false;
};

class ActionQueueSlot {
public:
    int RawDword10 = 0;
    int Threshold = 0;
    int Flags = 0;
    XPerson* Person = nullptr;
    XObject* Owner = nullptr;
    XObject* Secondary = nullptr;
    int RecordKind = 0;
    std::vector<std::int16_t> Parameters = std::vector<std::int16_t>(4);
    std::uint8_t InteractionId() const { return static_cast<std::uint8_t>(RawDword10); }
    void SetInteractionId(std::uint8_t value) { RawDword10 = value; }
    std::uint16_t ActionTree = 0;
    float Attenuation = 0;
    int Sequence = 0;
    std::optional<std::string> ActionText;
    std::optional<std::vector<MotiveAdvertisement>> EvaluatedAdvertisements;

    static std::shared_ptr<ActionQueueSlot> FromSaved(const Formats::PersonAction& action, SimulationWorld& world);
    Formats::PersonAction ToSaved() const;
    static std::shared_ptr<ActionQueueSlot> EmptyRecord();
    std::shared_ptr<ActionQueueSlot> Copy() const;
};

struct ActionQueueRemovalNotice {
    std::int16_t PersonKey = 0;
    int QueuePosition = 0;
};

struct QueuedInteractionStartTrace {
    std::int16_t PersonId = 0;
    std::optional<std::int16_t> TargetId;
    std::int16_t ActionTree = 0;
    bool TargetScopeFound = false;
    bool InteractionPassed = false;
    bool ActionTreePushed = false;
    std::uint16_t GuardTree = 0;
    std::int16_t PersonSelectionWord = 0;
    std::int16_t PersonAge = 0;
    std::int16_t PersonGender = 0;
    int StateClass = 0;
    std::int16_t TargetFlags = 0;
};

class GenericSimsCallPersonTypeRecord {
public:
    GenericSimsCallPersonTypeRecord(int registryIndex, std::int16_t index, int typeRecordKey, std::int16_t objectType,
                                    std::optional<std::string> catalogName, std::string typeName)
        : RegistryIndex(registryIndex), Index(index), TypeRecordKey(typeRecordKey), ObjectType(objectType),
          CatalogName(std::move(catalogName)), TypeName(std::move(typeName)) {}

    int RegistryIndex = 0;
    std::int16_t Index = 0;
    int TypeRecordKey = 0;
    std::int16_t ObjectType = 0;
    std::optional<std::string> CatalogName;
    std::string TypeName;
    // The C# also has `short[] Payload = new short[256]`, which nothing reads or writes.
};

struct GenericSimsCallChooserCandidate {
    int RegistryIndex = 0;
    std::int16_t PersonTypeRecordIndex = 0;
    int TypeRecordKey = 0;
    int PersonRecordIndex = 0;
    std::optional<std::int16_t> LivePersonId;
    std::optional<std::string> NeighborName;
    std::optional<std::vector<std::int16_t>> PersonData;  // a copy of the record
    std::optional<std::string> CatalogName;
    std::string TypeName;
};

class NeighborState {
public:
    NeighborState(std::int16_t id, std::vector<std::int16_t> definition) : Id(id), Definition(std::move(definition)) {}

    std::int16_t Id = 0;
    std::optional<std::string> Name;
    int TypeRecordKey = 0;
    std::optional<std::uint32_t> FriendEligibilityObjectFlagsB4;
    int PersonRecordVersion = 0;
    std::vector<std::int16_t> PersonData = std::vector<std::int16_t>(256);
    std::vector<std::int16_t> Definition;
    RelationshipTable Relationships;
    bool RelationshipsChangedFlag24 = false;
    int FriendCountWord20 = 0;
};

class XPerson : public XObject {
public:
    static constexpr std::int16_t PersonType = 2;
    static constexpr std::uint8_t IdleForInputFlag = 0x40;

    XPerson(std::int16_t id, std::vector<std::int16_t> definition, int attributes = 0);

    // Read only, and the same for every person loaded from one registry: shared. Null when there are none.
    std::shared_ptr<const std::vector<GenericSimsCallPersonTypeRecord>> GenericSimsCallPersonTypeRecords;
    std::int16_t GenericSimsCallPersonTypeRecordIndex = 0;
    std::int16_t SelectionWord5CC() const override;
    void SetSelectionWord5CC(std::int16_t value) override;
    std::int16_t SelectionWord606() const override;
    void SetSelectionWord606(std::int16_t value) override;
    bool TryBeginObjectReferenceNotification();
    void EndObjectReferenceNotification() { Flags &= ~0x00000800u; }
    void ClearPreviousActionRecord() { PreviousActionRecord = ActionQueueSlot::EmptyRecord(); }
    void InvalidateRuntimeObjectReferences(XObject* subject);
    std::int16_t InteractionActionWord72() const { return XObject::operator[](ObjectData::TreeTableEntry); }
    void SetInteractionActionWord72(std::int16_t value) { XObject::operator[](ObjectData::TreeTableEntry) = value; }
    std::optional<ObjectPosition> LastLookTowardsPoint;
    std::int16_t FootprintFlags614() const { return (*this)[Simulation::PersonData::IsGhost]; }
    void SetFootprintFlags614(std::int16_t value) { (*this)[Simulation::PersonData::IsGhost] = value; }
    std::int16_t FootprintFlags634() const { return (*this)[Simulation::PersonData::IsLivingGhost]; }
    void SetFootprintFlags634(std::int16_t value) { (*this)[Simulation::PersonData::IsLivingGhost] = value; }
    std::vector<std::int16_t> PersonData = std::vector<std::int16_t>(256);
    std::vector<float> Motives = std::vector<float>(16);
    std::shared_ptr<AvatarAnimationPlayback> AnimationPlayback;
    std::vector<std::int16_t> PendingAnimationEvents;
    float AnimatorWalkingScale = 1.0f;
    std::optional<bool> AnimatorHeadSeekRegistrationsAvailable;
    float AnimatorHeadAdjustment = 0;
    float AnimatorHeadBaselineDirection = 0;
    float AnimatorHeadTargetDirection = 0;
    Base::Vector2 AnimatorHeadTargetPoint;
    float AnimatorBodyScale = 1.0f;
    bool AnimatorScaleUpdateSuppressed = false;
    std::optional<float> AnimatorRootX;
    std::optional<float> AnimatorRootY;
    std::optional<float> AnimatorRootDirection;
    float AnimatorDisplacementX = 0;
    float AnimatorDisplacementY = 0;
    float AnimatorDisplacementDirection = 0;
    float AnimatorProjectedRootStepX = 0;
    float AnimatorProjectedRootStepY = 0;
    void SetAnimatorDisplacements(float x, float y, float direction);
    int AnimatorControlState = 3;
    bool AnimatorPracticeScaleEnabled = false;
    int AnimatorCurrentSkill = -1;
    int AnimatorMilliseconds = 0;
    int AnimatorLocomotionFadeGate = 0;
    int AnimatorPoolTransitionState = 0;
    int AnimatorRouteTransitionState = 0;
    int AnimatorStateTailField198 = 0;
    bool AnimatorPoolTile = false;
    int AnimatorGaitEntryState = 0;
    std::int16_t AnimatorBodyStringMode = 0;
    std::shared_ptr<AvatarAnimationPlayback> BackgroundAnimationPlayback;
    std::int16_t BackgroundPracticePersonState = -1;
    bool BackgroundPracticePoolTile = false;
    std::shared_ptr<AvatarAnimationPlayback> LastAnimationPlayback;
    bool AnimatorDiscontinuityPending = false;
    std::optional<std::string> AnimatorAnchorBone;
    bool AnimatorAnchorInitialized = false;
    Base::Vector3 AnimatorAnchorWorldPosition;
    bool PrimaryAnimationWaiting = false;
    std::uint8_t PrimaryAnimationEventsRun = 0;
    bool PrimaryAnimationBackwards = false;
    std::shared_ptr<AvatarAnimationPlayback> CarryAnimationPlayback;
    int CarryPracticeMode = 0;
    std::vector<std::shared_ptr<AvatarAnimationPlayback>> GetAnimationPracticeApplicationOrder() const;
    bool TryDequeueAnimationEvent(std::int16_t& value);
    int CarryPracticeCachedState = -1;
    bool ReachAnimationActive = false;
    std::optional<RouteState> NativeRoute;
    std::vector<RouteState> NativeRouteParents;
    void ApplyMotiveChanges();
    std::vector<float> SavedPersonValues7CC = std::vector<float>(16);
    int MotiveDecayLastTickCounter = 0;
    std::int16_t PersonTickGateWord8E = 0;
    std::uint16_t LastObservedRoomIdAFC = 0;
    std::optional<Formats::PersonCharacter> SavedCharacter;
    std::optional<Formats::PersonCharacter> PresentationCharacter;
    std::vector<std::pair<std::string, std::string>> TransientExtraParts;  // (Appearance, Texture)
    void DressAccessory(const std::string& appearance, const std::string& texture = "");
    void UndressAccessory(const std::string& appearance);
    void ClearExtraParts();

private:
    static std::string NormalizeAccessorySuitName(const std::string& name);

public:
    bool NativeOutfitTransitionActive = false;
    int SavedPersonActionStorageCount = 0;
    std::vector<std::shared_ptr<PersonRuntimeObjectReference>> RuntimeObjectReferences;
    std::vector<std::shared_ptr<PersonRuntimeStateRecord>> RuntimeStateRecords;
    std::vector<PersonActionRequest> PendingActionRequests;
    std::optional<Formats::PersonAction> SavedCurrentAction;
    std::optional<Formats::PersonAction> SavedQueuedAction;
    std::vector<Formats::PersonAction> SavedActions;
    std::vector<PersonObjectReference> SavedPersonObjectReferences;
    std::vector<Formats::PersonValueEntry> SavedPersonValues() const { return WriteMotiveChanges(); }
    void RestoreMotiveChanges(const std::vector<Formats::PersonValueEntry>& entries);
    std::vector<Formats::PersonValueEntry> WriteMotiveChanges() const;
    std::int16_t ActivePriority() const { return PersonData[static_cast<int>(Simulation::PersonData::Priority)]; }
    void SetActivePriority(std::int16_t value) {
        PersonData[static_cast<int>(Simulation::PersonData::Priority)] = value;
    }
    int GenericSimsCall02GateWordA84() const;
    void SetGenericSimsCall02GateWordA84(int value);
    bool ActiveActionCancelRequested = false;
    Base::HashSet<std::string> InteractionAttachments;
    XObject* GenericSimsCall02ObjectA54 = nullptr;
    std::shared_ptr<ActionQueueSlot> CurrentActionRecord;
    std::shared_ptr<ActionQueueSlot> PreviousActionRecord;
    void RestoreActionState(const Formats::PersonState& state, SimulationWorld& world);
    std::vector<Formats::PersonAction> WriteActionQueue() const;
    std::uint8_t ActionFlagByte20 = 0;
    std::int16_t CurrentActionWord5D8() const {
        return PersonData[static_cast<int>(Simulation::PersonData::MultipleRoutes)];
    }
    void SetCurrentActionWord5D8(std::int16_t value) {
        PersonData[static_cast<int>(Simulation::PersonData::MultipleRoutes)] = value;
    }
    std::int16_t CurrentActionWord5DA() const {
        return PersonData[static_cast<int>(Simulation::PersonData::RoutingComplete)];
    }
    void SetCurrentActionWord5DA(std::int16_t value) {
        PersonData[static_cast<int>(Simulation::PersonData::RoutingComplete)] = value;
    }

    using XObject::operator[];
    std::int16_t& operator[](Simulation::PersonData field) { return PersonData.at(static_cast<std::size_t>(field)); }
    std::int16_t operator[](Simulation::PersonData field) const {
        return PersonData.at(static_cast<std::size_t>(field));
    }
    float& operator[](Motive motive) { return Motives.at(static_cast<std::size_t>(motive)); }
    float operator[](Motive motive) const { return Motives.at(static_cast<std::size_t>(motive)); }

    void RefreshFootprintBounds();
    Simulation::FootprintBounds FootprintBoundsAt(ObjectPosition position) const;
    void ApplyStartedActionState(const ActionQueueSlot& action, std::optional<int> replacementSequence = std::nullopt);
    void SetCurrentActionSecondaryReference(XObject* value);
    std::vector<MotiveChange> MotiveChanges;
    std::vector<XObject*> InteractingObjects;
    std::uint8_t InputFlags() const { return static_cast<std::uint8_t>(Data[static_cast<int>(ObjectData::Flags)]); }
    void SetInputFlags(std::uint8_t value) {
        auto& flags = Data[static_cast<int>(ObjectData::Flags)];
        flags = static_cast<std::int16_t>((static_cast<std::uint16_t>(flags) & 0xff00) | value);
    }
    int ActionQueueCurrent = 0;
    int ActionQueueEnd = 0;
    std::array<std::shared_ptr<ActionQueueSlot>, 8> ActionQueue;  // the constructor fills every entry
    float IdleFloat7A0() const { return Motives[5]; }
    void SetIdleFloat7A0(float value) { Motives[5] = value; }
    float IdleFloat7A8() const { return Motives[7]; }
    void SetIdleFloat7A8(float value) { Motives[7] = value; }
    float IdleFloat7B0() const { return Motives[9]; }
    void SetIdleFloat7B0(float value) { Motives[9] = value; }
};

class StackFrame : public std::enable_shared_from_this<StackFrame> {
public:
    StackFrame(std::int16_t stackObject, std::vector<std::int16_t> parameters, std::vector<std::int16_t> locals)
        : StackObject(stackObject), Parameters(std::move(parameters)), Locals(std::move(locals)) {}

    std::int16_t StackObject = 0;
    std::vector<std::int16_t> Parameters;
    std::vector<std::int16_t> Locals;
    std::shared_ptr<const Formats::Bhav> Tree;  // `object?` in the C#
    std::int16_t TreeId = -1;
    bool TreeBreakpoint = false;
    int Instruction = 0;
    int WaitState = 0;
    bool Waiting() const { return WaitState != 0; }
    void SetWaiting(bool value) { WaitState = value ? 1 : 0; }
    std::int16_t CodeOwner = 0;
    std::shared_ptr<const ITreeTable> Table;
};

class RoutingSlotRequest {
public:
    float X = 0;
    float Y = 0;
    float Z = 0;
    int Standing = 0;
    int Sitting = 0;
    int Ground = 0;
    std::uint32_t Flags = 0;
    bool CheckCandidateFootprintAgainstWall = false;
    int SnapTargetSlot = -1;
    int MinProximity = 16;
    int MaxProximity = 16;
    int OptimalProximity = 16;
    float Gradient = 0.1875f;
    // SLOT facing: -1 opposite anchor, -2 toward anchor, -3 keep current, 0..7 relative to anchor.
    int Facing = -2;
    int Resolution = 16;
    static std::shared_ptr<RoutingSlotRequest> FromDefinition(const Formats::Slot& slot);
};

class ObjectRuntimeSlot {
public:
    std::optional<int> SelectorTypeKey;
    int ReadWord(int byteOffset) const { return words_[WordIndex(byteOffset)]; }
    void WriteWord(int byteOffset, int value) { words_[WordIndex(byteOffset)] = value; }
    void SetRendererSprite(std::int16_t spriteId, int frameCount, bool backwards, std::int16_t balloonSpriteId,
                           std::int16_t labelSpriteId, bool flag);
    void SetSelectorSprite(int typeKey);
    void ActivateForTicks(int ticks);
    void ActivateForLoops(int loops);
    static std::shared_ptr<ObjectRuntimeSlot> FromObjectSlot(const Formats::Slot& slot, int slotTableIndex);
    bool Tick();

private:
    static int WordIndex(int byteOffset);
    std::array<int, 15> words_{};
};

struct SpecialEffectRequest {
    int DurationMs = 0;
    std::uint8_t Byte2 = 0;
    std::uint8_t Byte3 = 0;
    std::uint8_t Byte4 = 0;
    std::uint8_t Byte5 = 0;
};

struct AutonomySelectionContext {
    XPerson* Person = nullptr;
    float BaselineScore = 0;
    float VanillaThreshold = 0;
    std::uint32_t RandomSeed = 0;
};

struct AutonomyCandidateSnapshot {
    XObject* Target = nullptr;
    std::int16_t ActionIndex = 0;
    std::string InteractionName;
    float Distance = 0;
    float VanillaScore = 0;
    float AdjustedScore = 0;
    bool AutoFirst = false;
    bool JoinInteraction = false;
    bool BlockedByHost = false;
    std::vector<float> MotiveDeltas;
};

class ISimulationAutonomyHost {
public:
    virtual ~ISimulationAutonomyHost() = default;
    virtual AutonomyLot AutonomyLotState() = 0;
    virtual float ScoreAutonomy(XPerson* person, XObject* target, std::int16_t actionIndex,
                                const std::string& actionName, float score);
    virtual bool DirectsAutonomy(XPerson* person);
    virtual std::optional<int> SelectAutonomyCandidate(const AutonomySelectionContext& context,
                                                       const std::vector<AutonomyCandidateSnapshot>& candidates);
};

struct HolderValue {
    XObject* Holder = nullptr;
    int Value = 0;
};

// (int Dy, int Dx, int Ddir)
struct SnapshotOffset {
    int Dy = 0;
    int Dx = 0;
    int Ddir = 0;
};

// Default members have their bodies in WorldEntities.cpp.
class ISimulationHost : public ISimulationAutonomyHost, public ISimulationCareerHost {
public:
    virtual std::shared_ptr<const std::vector<std::int16_t>> Constants(StackFrame& frame, std::uint16_t id) = 0;
    virtual std::shared_ptr<TypeRecord> AlternativeObjectType(const std::shared_ptr<TypeRecord>& entry) = 0;
    virtual std::optional<std::int16_t> Room(std::int16_t room, std::int16_t field) = 0;
    virtual std::optional<std::string> StringTableEntry(std::int16_t table, int index) = 0;
    virtual void BroadcastString(int message, const std::string& text) = 0;
    virtual bool PlaySoundEvent(int bank, std::int16_t eventId) = 0;
    virtual bool PlayPositionalSound(std::int16_t ownerId) = 0;
    virtual void RefreshDisplay() = 0;
    virtual void RefreshRoom(std::uint16_t room) = 0;
    virtual bool BurnEnabled() = 0;
    virtual std::shared_ptr<TypeRecord> FindObjectType(int key) = 0;
    virtual bool BurnFootprintClear(int tileX, int tileY, int height, std::int16_t direction) = 0;
    virtual bool BurnSpread(XObject* me, ObjectPosition position, const std::shared_ptr<TypeRecord>& fire,
                            bool strictFlags) = 0;
    virtual void SetObjectUiEffect(std::int16_t id, bool flag) = 0;
    virtual void ShowObjectUiEffect(std::int16_t id, bool flag) = 0;
    virtual void ShowEntryUiEffect(std::int16_t id, bool flag) = 0;
    virtual bool HasBalloonEntries(XObject* owner) = 0;
    virtual bool ClaimBalloon(XObject* owner, int priority) = 0;
    virtual void SetBalloonState(XObject* owner, int value) = 0;
    virtual void SetBalloonStateTimed(XObject* owner, int count) = 0;
    virtual void NotifyPersonObjectReference(XPerson* recipient, XObject* subject) = 0;
    virtual void ShowBalloonForType(XObject* owner, const std::shared_ptr<TypeRecord>& alternative) = 0;
    virtual int ListEntryValue(std::int16_t index) = 0;
    virtual void ShowBalloonForValue(XObject* owner, int value) = 0;
    virtual bool ShowBalloonText(std::uint8_t table, int textId, int flags) = 0;
    virtual std::int16_t BalloonString(std::uint8_t table, std::int16_t index) = 0;
    virtual int BalloonDuration(std::uint8_t kind) = 0;
    virtual void SetBalloonFields(XObject* owner, int duration, int label, bool flag) = 0;
    virtual void NotifyObjectTable(XObject* owner) = 0;
    virtual bool CanGrab(XObject* item, ObjectPosition at, XObject* who, int flag) = 0;
    virtual void Grab(XObject* item, ObjectPosition at, XObject* who, int flag) = 0;
    virtual bool CanDrop(XObject* item, ObjectPosition at, XObject* who, int flag) = 0;
    virtual void Drop(XObject* item, ObjectPosition at, XObject* who, int flag) = 0;
    virtual bool CanDropOnto(XObject* target, ObjectPosition at, XObject* who, int flag) = 0;
    virtual void DropOnto(XObject* target, ObjectPosition at, XObject* who, int flag) = 0;
    virtual std::optional<int> DialogRecordState(XObject* owner) = 0;
    virtual void DismissDialogRecord(XObject* owner) = 0;
    virtual void DismissDialogRecords(XObject* owner) = 0;
    virtual void ShowDialog(XPerson* owner, std::uint8_t style) = 0;
    virtual std::uint8_t DialogGlobalFlagF8() = 0;
    virtual std::shared_ptr<SimulationDialogRecord> DialogRecordFor(SimulationWorld& world, XObject* owner);
    virtual std::shared_ptr<SimulationDialogRecord> CreateDialogRecord(
        SimulationWorld& world, XObject* owner, XObject* icon, const std::string& title, const std::string& message,
        const std::optional<std::string>& yes, const std::optional<std::string>& no,
        const std::optional<std::string>& cancel, std::uint8_t kind, bool blocking, bool awaitsResponse);
    virtual void CompleteDialogRecord(SimulationWorld& world, const std::shared_ptr<SimulationDialogRecord>& record);
    virtual bool HasVisibleDialog(SimulationWorld& world);
    virtual void SetLookTarget(XObject* me, std::int16_t target) = 0;
    virtual void TurnTowards(XObject* me, std::optional<ObjectPosition> point) = 0;
    virtual int TurnStatus(XObject* me) = 0;
    virtual bool TryStartTurn(XObject* me) = 0;
    virtual bool RoutingEnabled() = 0;
    virtual int RoutingSlotCount(XObject* stackObject) = 0;
    virtual std::shared_ptr<RoutingSlotRequest> RoutingSlotAt(XObject* stackObject, int index) = 0;
    virtual int LotRoutingSlotCount(XObject* me) = 0;
    virtual std::shared_ptr<RoutingSlotRequest> LotRoutingSlotAt(XObject* me, int index) = 0;
    virtual PrimitiveResult Route(XObject* me, StackFrame& frame,
                                  const std::shared_ptr<RoutingSlotRequest>& target) = 0;
    virtual PrimitiveResult AnimateAvatar(XPerson* me, StackFrame& frame, Base::ByteSpan operand) = 0;
    virtual void StopOwnerSounds(std::int16_t ownerId) = 0;
    virtual void ChangeActionString(XObject* me, std::int16_t stackObject, const std::optional<std::string>& text) = 0;
    virtual PrimitiveResult RunSnapshot(XObject* me, XObject* target, ObjectPosition position, int snapTargetSlot,
                                        bool snapTargetFlag, int directionMask, bool slotFlag,
                                        std::optional<SnapshotOffset> relative) = 0;
    virtual void SetEffectWord(std::int16_t index, std::int16_t value) = 0;
    virtual bool PlaySpecialEffect(XObject* me, XObject* stackObject, const SpecialEffectRequest& request) = 0;
    virtual bool PushInteraction(XPerson* person, XObject* owner, std::uint8_t interactionId, int priority,
                                 XObject* secondary, int flags) = 0;
    virtual XObject* CreateCharacter(int mode) = 0;
    virtual int ActivePersonIndex(int position) = 0;
    virtual std::optional<std::int16_t> ActivePersonRecordId(int index) = 0;
    virtual std::optional<std::int16_t> StoredSlotPersonId() = 0;
    virtual InteractionBehaviorRuntimeContext* BeginInteractionBehaviorScope(InteractionBehaviorScope& scope) = 0;
    virtual std::shared_ptr<const InteractionBehaviorActionList> InteractionBehaviorActions(
        InteractionBehaviorScope& scope, int listIndex) = 0;
    virtual void EndInteractionBehaviorScope(InteractionBehaviorScope& scope, bool commit) = 0;
    virtual void FinalizeInteractionBehaviorTypeRecord(const std::shared_ptr<TypeRecord>& typeRecord) = 0;
    virtual void RefreshInteractionBehaviorTypeRecord(const std::shared_ptr<TypeRecord>& typeRecord) = 0;
    virtual void NotifyInteractionBehaviorGlobal(std::uint32_t mask) = 0;
    virtual XPerson* GenericSimsCall20FallbackPerson(int position) = 0;
    virtual void GenericSimsCall20FinalizePerson(XPerson* person) = 0;
    virtual void RunGenericSimsCall01InteractionPhase(XObject* runner, XObject* stackObject, XObject* runnerContainer,
                                                      XObject* stackContainer) = 0;
    virtual void RunGenericSimsCall01RoutePhase(XObject* runner, XObject* stackObject, XObject* runnerContainer,
                                                XObject* stackContainer) = 0;
    virtual void GenericSimsCall22Finalize(XObject* resolved) = 0;
    virtual std::optional<std::int16_t> ScopedNeighborPersonRecordId(int personRecordKey) = 0;
    virtual void PersistNeighborhoodState() = 0;
    virtual XObject* GenericSimsCall11CallbackTarget() = 0;
    virtual bool PassesAutonomyCallbackGate(XObject* target) = 0;
    virtual void InvokeGatedObjectCallback(XObject* target, const GatedObjectCallbackRequest& request) = 0;
    virtual XObject* GenericSimsCall06CallbackTarget() = 0;
    virtual void RunGenericSimsCall11Finalize(XObject* resolved, std::int16_t temporary0, std::int16_t temporary1,
                                              std::int16_t temporary2, std::int16_t temporary3) = 0;
    virtual bool GenericSimsCallRequestManagerAvailable() = 0;
    virtual GenericSimsCallRequestCompletion ProcessGenericSimsCallRequest(const GenericSimsCallPendingRequest& request,
                                                                           XObject* target) = 0;
    virtual void ReleaseGenericSimsCall03PrimaryHandle(int handle) = 0;
    virtual void ReleaseGenericSimsCall03SecondaryHandle(int handle) = 0;
    virtual void RunGenericSimsCallInitialization(int mode) = 0;
    virtual std::optional<Base::Bytes> GenericSimsCall26StringBytes(StackFrame& frame, std::int16_t selector,
                                                                    std::int16_t oneBasedIndex) = 0;
    virtual void SelectedPersonChanged(XObject* person) = 0;
    virtual std::int8_t TileTransformByte(int index) = 0;
    virtual std::vector<int> GlobalIdTable() = 0;
    virtual XObject* CreateObjectInstance(int guidKey) = 0;
    virtual bool TileHasObject(int tileX, int tileY, int level, std::optional<int> guidKey) = 0;
    virtual std::int16_t RoomAtTile(int tileX, int tileY, int level) = 0;
    virtual bool FacingClear(int tileX, int tileY, int level, int facing) = 0;
    virtual bool CanPlaceCreated(XObject* created, ObjectPosition at, XObject* relativeTo, int method) = 0;
    virtual void PlaceCreated(XObject* created, ObjectPosition at, XObject* relativeTo, int method) = 0;
    virtual void DiscardObject(XObject* created) = 0;
    virtual void RotateCreatedObject(XObject* created) = 0;
    virtual void InitCreatedPerson(XPerson* created) = 0;
    virtual void ArriveCreatedPerson(XPerson* created) = 0;
    virtual bool FindLocation(XObject* stackObject, const FindLocationParams& parameters, ObjectPosition& found) = 0;
    virtual bool CanPlaceAt(XObject* stackObject, ObjectPosition at) = 0;
    virtual void PlaceAt(XObject* stackObject, ObjectPosition at) = 0;
    virtual void AlignMultitileParts(XObject* stackObject) = 0;
    virtual void RotateForPlacement(XObject* stackObject, int steps) = 0;
    virtual void FinishLocationSearch(XObject* stackObject) = 0;
    virtual void FinalizePlacement(XObject* stackObject) = 0;
    virtual XObject* StartQueuedAction(XPerson* me, const std::shared_ptr<ActionQueueSlot>& action) = 0;
    virtual HolderValue GrabHolder(XObject* target) = 0;
    virtual float SlotPosition(int slot) = 0;
    virtual bool NextAvatarEvent(XPerson* me, int& code) = 0;
    virtual bool ReachAnimationDone(XPerson* me) = 0;
    virtual void FinishReach(XPerson* me) = 0;
    virtual bool StartReachAnimation(XPerson* me, float position) = 0;
    virtual bool CanPlace(XObject* target, ObjectPosition at, XObject* who, int flag) = 0;
    virtual void Place(XObject* target, ObjectPosition at, XObject* who, int flag) = 0;
};

struct FoundAction {
    int Key = 0;
    std::int16_t Action = 0;
    static FoundAction FromTtab(const Formats::Interaction& interaction);
};

struct StateClassEntry {
    int State = 0;
    int Class = 0;
};

struct PersonRoomMotiveEntry {
    float InteriorValue = 0;
    bool IsOutside = false;
    bool NeedsRefresh = false;
    float LightLevel6c = 0;
    std::uint8_t LightsEnabledFlag73 = 0;
    std::uint8_t LightOverrideFlag75 = 0;
    int LightingObjectCount140 = 0;
    int PersonObjectCount142 = 0;
    int HouseCategory4ObjectCount58 = 0;    // House panel bedroom count input (category 4 objects).
    int HouseCategory5To7ObjectCount5c = 0;  // House panel bathroom count input (category 5..7 objects).
    friend bool operator==(const PersonRoomMotiveEntry&, const PersonRoomMotiveEntry&) = default;
};

enum class RoomRefreshResult {
    ManagerUnavailable,
    RoomNotFound,
    Refreshed,
};

class GlobalPersonState {
public:
    std::uint8_t ByteE0 = 0;
    std::uint8_t ByteE1 = 0;
    std::int16_t LotUpkeepMatchWord22 = 0;
};

class GenericSimsCall03ManagerState {
public:
    int PrimaryHandle = 0;
    int SecondaryHandle = 0;
    std::optional<int> LinkedGlobalWord60;
};

struct PersonRecordSelection {
    XObject* Person = nullptr;
};

class SimulationNoticeListener {
public:
    explicit SimulationNoticeListener(std::function<bool(int, int)> callback);
    std::function<bool(int, int)> Callback;
    std::shared_ptr<SimulationNoticeListener> Next;
};

struct SimulationUiMessage {
    std::int64_t Sequence = 0;
    int Message = 0;
    std::string Text;
};

struct ThreadFrameError {
    std::int16_t Tree = 0;
    int Instruction = 0;
    std::optional<std::uint16_t> Opcode;
    std::int16_t StackObject = 0;
    std::vector<std::int16_t> Parameters;
    std::vector<std::int16_t> Locals;
    std::int16_t CodeOwner = 0;
    std::optional<std::string> TreeLabel;
    std::optional<int> TableObjectKey;
    std::optional<std::string> ResourceScope;
    std::optional<std::uint8_t> TrueTarget;
    std::optional<std::uint8_t> FalseTarget;
    std::optional<std::string> Operand;
    std::optional<std::int16_t> ResolvedStackObjectId;
    std::optional<int> ResolvedStackObjectTypeKey;
    std::optional<bool> ResolvedStackObjectIsPerson;
};

struct AutonomyAttemptDiagnostic {
    std::int16_t PersonId = 0;
    bool Forced = false;
    bool GatePassed = false;
    int CandidatesVisited = 0;
    int InteractionRecords = 0;
    int PassedRecords = 0;
    int ZeroAdvertisementRecords = 0;
    int BelowThresholdRecords = 0;
    int ScoredRecords = 0;
    std::optional<float> MaximumScore;
    std::optional<float> MaximumScoreBaseline;
    std::optional<float> MaximumScoreAdvertisement;
    std::optional<std::int16_t> MaximumScoreObjectId;
    std::optional<std::int16_t> MaximumScoreAction;
    std::optional<std::vector<MotiveAdvertisement>> MaximumScoreMotives;
    std::optional<float> MaximumAbsoluteMotiveDelta;
    std::optional<std::int16_t> MaximumDeltaObjectId;
    std::optional<std::int16_t> MaximumDeltaAction;
    std::optional<std::vector<MotiveAdvertisement>> MaximumDeltaMotives;
    std::optional<int> MaximumRawAdvertisement;
    std::optional<std::int16_t> MaximumRawAdvertisementObjectId;
    std::optional<std::int16_t> MaximumRawAdvertisementAction;
    std::optional<std::int16_t> ChosenObjectId;
    std::optional<std::int16_t> Action;
};

struct SimulationTraceEntry {
    std::int16_t ObjectId = 0;
    std::int16_t Tree = 0;
    int Instruction = 0;
    std::uint16_t Opcode = 0;
    std::string Operand;
    std::int16_t StackObject = 0;
    std::vector<std::int16_t> ActorTemporaries;
    std::vector<std::int16_t> Parameters;
    std::vector<std::int16_t> Locals;
};

struct SimulationPrimitiveResultTrace {
    std::int16_t ObjectId = 0;
    std::int16_t Tree = 0;
    int Instruction = 0;
    std::uint16_t Opcode = 0;
    PrimitiveResult Result{};
    std::vector<std::int16_t> Parameters;
    std::int16_t CodeOwner = 0;
};

struct SimulationRouteCandidateTrace {
    std::int16_t ActorId = 0;
    std::int16_t AnchorId = 0;
    ObjectPosition Position{};
    std::uint16_t Room = 0;
    int Direction = 0;
    bool PlacementAccepted = false;
    int PlacementFailureCode = 0;
    std::int16_t BlockingObjectId = 0;
    bool Selected = false;
    std::string FailureReason;
};

struct SimulationNativeRouteTrace {
    std::int16_t ActorId = 0;
    std::int16_t AnchorId = 0;
    ObjectPosition Destination{};
    std::string Phase;
    std::optional<std::string> Failure;
};

struct SimulationRouteSearchTrace {
    std::int16_t ActorId = 0;
    ObjectPosition Destination{};
    TilePoint StartTile;
    TilePoint EndTile;
    std::uint16_t StartRoom = 0;
    std::uint16_t EndRoom = 0;
    int VisitedTiles = 0;
    int RejectedPlacements = 0;
    int RejectedEdges = 0;
    std::string VisitedRooms;
};

struct SimulationTreeCallTrace {
    std::int16_t ObjectId = 0;
    std::int16_t CallerTree = 0;
    int Instruction = 0;
    std::int16_t CalleeTree = 0;
    std::optional<std::vector<std::int16_t>> Parameters;
};

struct SimulationNamedTreeLookupTrace {
    std::int16_t ObjectId = 0;
    std::int16_t StackObjectId = 0;
    std::int16_t CallerTree = 0;
    int Instruction = 0;
    std::int16_t StringTable = 0;
    std::uint8_t StringNumber = 0;
    std::optional<std::string> Name;
    std::optional<int> ScopeKey;
    std::int16_t ResolvedTree = 0;
};

struct SimulationInteractionTestTrace {
    std::int16_t PersonId = 0;
    std::int16_t Tree = 0;
    int Instruction = 0;
    std::uint8_t Mode = 0;
    std::int16_t StackObjectKey = 0;
    std::vector<std::int16_t> InteractingObjectIds;
    std::vector<std::int16_t> InteractingStackKeys;
    bool Result = false;
};

struct SimulationMissingAnimationTrace {
    std::int16_t PersonId = 0;
    std::int16_t Tree = 0;
    int Instruction = 0;
    std::uint8_t Source = 0;
    std::int16_t AnimationId = 0;
    std::uint8_t Mode = 0;
    std::optional<int> TargetGuid;
    std::optional<std::uint16_t> TableId;
};

struct ThreadError {
    std::int16_t ObjectId = 0;
    std::string Message;
    std::optional<std::vector<std::int16_t>> ActorTemporaries;
    std::optional<std::vector<ThreadFrameError>> Frames;
};

struct InteractionGuardError {
    std::int16_t PersonId = 0;
    std::int16_t ObjectId = 0;
    int InteractionId = 0;
    int GuardTree = 0;
    SimulationError Error{};
    std::string Message;
};

}  // namespace SimsEngine::Simulation
