#pragma once

// plumbob-upstream/native/SimsPluginApi/PluginApi.cs. The contract between the engine and a plugin pack.
//
// Records become structs, interfaces become abstract classes. A C# default interface member becomes a
// virtual with the same default. `IReadOnlyList<T>` is `std::vector<T>` and `T?` is `std::optional<T>`.
// Loading code plugins is not supported yet: see docs/PLUGINS.md.
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "Base/Collections.hpp"
#include "Base/Exceptions.hpp"
#include "Base/Numerics.hpp"

namespace SimsNative::Plugins {

struct PluginApi {
    static constexpr int Version = 6;
    static inline const std::vector<int> SupportedVersions = {1, 2, 3, 4, 5, 6};
};

struct PluginSim {
    std::int16_t ObjectId = 0;
    std::int16_t NeighborId = 0;
    std::string Name;
    bool Child = false;
    std::optional<std::string> Animation;
    bool WearingOutdoorSuit = false;
};

struct PluginGroundPoint {
    int TileX = 0;
    int TileY = 0;
    int Level = 0;
    bool BareTerrain = false;
    bool Outside = false;
    bool Sheltered = false;
};

struct PluginObject {
    std::int16_t ObjectId = 0;
    std::uint32_t Guid = 0;
    std::string Name;
    int X = 0;
    int Y = 0;
    int Level = 0;
    std::int16_t LeadObjectId = 0;
    bool Outside = false;
    bool Sheltered = false;
    std::int16_t RoomId = -5;
    std::int16_t UseCount = 0;
    std::int16_t DirtyLevel = 0;
    std::int16_t RepairState = 0;
    std::int16_t Category = 0;
    int Price = 0;
    int FunctionFlags = 0;
    int FunctionSubsort = 0;
    int RoomSort = 0;
    int SkillFlags = 0;
    std::int16_t RatingHunger = 0;
    std::int16_t RatingComfort = 0;
    std::int16_t RatingHygiene = 0;
    std::int16_t RatingBladder = 0;
    std::int16_t RatingEnergy = 0;
    std::int16_t RatingFun = 0;
    std::int16_t RatingRoom = 0;
    std::int16_t PrepValue = 0;
    std::int16_t CookValue = 0;
    std::int16_t SurfaceValue = 0;
    std::int16_t DisposeValue = 0;
    std::int16_t WashDishValue = 0;
    std::int16_t EatingSurfaceValue = 0;
    std::int16_t ServingSurfaceValue = 0;
    std::int16_t GardeningValue = 0;
    std::int16_t WashHandsValue = 0;
    std::int16_t PrimaryAttribute = 0;
    int AttributeCount = 0;
    bool IsPerson = false;
};

struct PluginInteraction {
    int Id = 0;
    std::string Name;
    std::int16_t Param0 = 0;
    bool Global = false;
    std::optional<std::string> EnglishName;
    int AutonomyThreshold = 0;
    bool AutoFirst = false;
    bool Joinable = false;
    std::vector<float> MotiveDeltas;
};

struct PluginPairedSocialRole {
    std::int16_t SimId = 0;
    std::int16_t PartnerId = 0;
    std::string Role;
    PluginInteraction Interaction;
};

enum class PluginPairedSocialActionState { Queued, Running, Finished, Cancelled, ParticipantMissing };

// Response recorded by the recipient's interaction-result chooser for the partner role.
enum class PluginSocialResponse { NotRequested, Awaiting, Accepted, Rejected, TimedOut };

struct PluginPairedSocialActionStatus {
    std::int64_t Id = 0;
    PluginPairedSocialActionState State{};
    std::int16_t FirstSimId = 0;
    std::string FirstRole;
    PluginPairedSocialActionState FirstState{};
    std::int16_t SecondSimId = 0;
    std::string SecondRole;
    PluginPairedSocialActionState SecondState{};
    PluginSocialResponse Response{};
};

struct PluginMenuEntry {
    std::string Id;
    std::string Name;
};

struct PluginAutonomyChoice {
    std::int16_t SimId = 0;
    bool Household = false;
    std::int16_t ObjectId = 0;
    std::uint32_t ObjectGuid = 0;
    int InteractionId = 0;
    std::string Interaction;
    bool Global = false;
};

struct PluginExternalSeasons {
    int Season = 0;
    int Weather = 0;
    float Intensity = 0;
    float SnowCover = 0;
    float LeafCover = 0;
    bool FollowsSeasons = false;
};

struct PluginExternalCalendar {
    int Season = 0;
    int DayInSeason = 0;
    int SeasonLength = 0;
    bool Forced = false;
    bool Controller = false;
    bool SeasonsOff = false;
    bool HolidaysOff = false;
    bool HolidayForced = false;
    int DaysToHoliday = 0;
    bool NextHolidayForced = false;
    int DaysToHalloween = 0;
    int DaysToWinterLights = 0;
    int NextSeason = 0;
    int DaysToNextSeason = 0;
};

struct PluginActor {
    int Id = 0;
    float X = 0;
    float Y = 0;
    int Level = 0;
    bool Pet = false;
    bool Child = false;
    bool Swimming = false;
    bool Outside = false;
    bool Sheltered = false;
    bool WearingOutdoorSuit = false;
};

struct PluginImage {
    int Width = 0;
    int Height = 0;
    std::vector<std::uint8_t> Rgba;
};

struct PluginCatalogObject {
    std::uint32_t Guid = 0;
    std::string Name;
    std::string SourcePath;
    int Price = 0;
    int CategoryMask = 0;
    int RoomMask = 0;
    bool IsCustomContent = false;
};

struct PluginBuyCollection {
    std::string Id;
    std::string Label;
    std::optional<std::string> Tooltip;
    std::vector<std::uint32_t> Guids;
};

struct PluginBuyCatalogView {
    std::string TabId;
    std::string TabLabel;
    std::optional<std::string> Hotkey;
    bool HideMatchedFromStandardCatalog = false;
    std::vector<PluginBuyCollection> Collections;
};

class IPluginBuyCatalogProvider {
public:
    virtual ~IPluginBuyCatalogProvider() = default;
    virtual std::optional<PluginBuyCatalogView> GetBuyCatalogView(const std::vector<PluginCatalogObject>& objects) = 0;
};

struct PluginObjectSpriteMember {
    std::int16_t ObjectId = 0;
    std::int16_t LeadObjectId = 0;
    std::uint32_t Guid = 0;
    std::string Name;
    bool IsBuildFoliage = false;
    bool Outside = false;
    bool Sheltered = false;
    Base::Vector3 Origin;
    int Direction = 0;
    std::int16_t Graphic = 0;
};

struct PluginObjectSpritePart {
    int MemberIndex = 0;
    int SpriteIndex = 0;
    int NearX = 0;
    int NearY = 0;
    int NearW = 0;
    int NearH = 0;
    bool Flip = false;
    float DepthNear = 0;
    float DepthFar = 0;
    std::vector<std::uint8_t> NearRgba;
    std::optional<std::vector<std::uint8_t>> NearDepth;
    int MedW = 0;
    int MedH = 0;
    int FarW = 0;
    int FarH = 0;
    bool HasNear = false;
    bool HasFar = false;
};

struct PluginObjectSpriteOverride {
    std::vector<std::uint8_t> MediumRgba;
    std::optional<std::vector<std::uint8_t>> MediumDepth;
    std::optional<std::vector<std::uint8_t>> NearRgba;
    std::optional<std::vector<std::uint8_t>> NearDepth;
    std::optional<std::vector<std::uint8_t>> FarRgba;
    std::optional<std::vector<std::uint8_t>> FarDepth;
};

class IPluginObjectSpriteModifier {
public:
    virtual ~IPluginObjectSpriteModifier() = default;
    virtual int SpriteVariant() = 0;
    virtual bool SelectsObject(const PluginObjectSpriteMember& candidate) = 0;
    // A null result leaves the group alone; a null entry leaves that part alone.
    virtual std::optional<std::vector<std::optional<PluginObjectSpriteOverride>>> TransformObjectGroup(
        int cameraOrientation, const std::vector<PluginObjectSpriteMember>& members,
        const std::vector<PluginObjectSpritePart>& parts) = 0;
};

// API version 6: active or queued interaction record on a Sim.
struct PluginQueuedAction {
    int Sequence = 0;
    std::int16_t TargetObjectId = 0;
    std::uint32_t TargetGuid = 0;
    int InteractionId = 0;
    std::int16_t Param0 = 0;
    std::string Name;
    std::optional<std::string> EnglishName;
    std::int16_t Priority = 0;
    bool Autonomous = false;
};

struct PluginSimCareer {
    std::int16_t JobType = 0;
    std::int16_t JobLevel = 0;
    std::int16_t JobPerformance = 0;
    bool IsSchool = false;
    std::optional<int> StartHour;
    std::optional<int> EndHour;
    std::optional<int> Salary;
    int FriendsRequired = 0;
    int FamilyFriends = 0;
    std::vector<std::int16_t> SkillRequirements;
};

enum class PluginBalloonStyle { None = 0, Thought = 1, Scream = 2, Speech = 3 };

struct PluginSimProfile {
    std::int16_t ObjectId = 0;
    std::int16_t NeighborId = 0;
    std::uint32_t Guid = 0;
    std::string Name;
    bool Household = false;
    bool Visitor = false;
    bool Npc = false;
    bool Child = false;
    bool Dog = false;
    bool Cat = false;
    bool Greeted = false;
    int X = 0;
    int Y = 0;
    int Level = 0;
    std::int16_t RoomId = 0;
    bool Outside = false;
    bool Sheltered = false;
    bool Sitting = false;
    bool Asleep = false;
    bool AtWorkOrSchool = false;
    std::int16_t Priority = 0;
    bool NonInterruptible = false;
    std::int16_t RouteResult = 0;
    std::int16_t Neat = 0;
    std::int16_t Outgoing = 0;
    std::int16_t Active = 0;
    std::int16_t Playful = 0;
    std::int16_t Nice = 0;
    std::int16_t Cooking = 0;
    std::int16_t Mechanical = 0;
    std::int16_t Charisma = 0;
    std::int16_t Body = 0;
    std::int16_t Logic = 0;
    std::int16_t Creativity = 0;
    std::int16_t Cleaning = 0;
    std::vector<std::int16_t> Motives;
    std::optional<PluginSimCareer> Career;
    std::optional<PluginQueuedAction> CurrentAction;
    std::vector<PluginQueuedAction> ActionQueue;
    std::int16_t Gender = 0;
    std::int16_t FemalePreference = 0;
    std::int16_t MalePreference = 0;
    std::int16_t RomanceInterest = 0;
    std::int16_t PartyInterest = 0;
    std::int16_t MusicInterest = 0;
    std::int16_t TechInterest = 0;
};

// API version 6: pairwise relationship record from one Sim toward another Sim.
struct PluginSimRelationship {
    std::int16_t TargetNeighborId = 0;
    std::optional<std::int16_t> TargetObjectId;
    std::string TargetName;
    bool Household = false;
    int Daily = 0;
    int ReverseDaily = 0;
    int Lifetime = 0;
    bool MutualFriend = false;
    bool Crush = false;
    bool Love = false;
};

struct PluginAutonomyContext {
    std::int16_t SimId = 0;
    bool Household = false;
    std::int16_t House = 0;
    bool AwayLot = false;
    int Hours = 0;
    int Minutes = 0;
    float BaselineScore = 0;
    float VanillaThreshold = 0;
    std::uint32_t RandomSeed = 0;
};

struct PluginAutonomyCandidate {
    std::int16_t ObjectId = 0;
    std::uint32_t ObjectGuid = 0;
    std::string ObjectName;
    int ActionId = 0;
    std::string InteractionName;
    std::optional<std::string> EnglishName;
    float Distance = 0;
    float VanillaScore = 0;
    float AdjustedScore = 0;
    bool AutoFirst = false;
    bool JoinInteraction = false;
    bool BlockedByPlugin = false;
    std::vector<float> MotiveDeltas;
};

class IPluginAutonomyDirector {
public:
    virtual ~IPluginAutonomyDirector() = default;
    virtual bool DirectsAutonomy(std::int16_t /*simId*/, bool /*household*/) { return false; }
    virtual std::optional<int> SelectAutonomyCandidate(const PluginAutonomyContext& /*context*/,
                                                       const std::vector<PluginAutonomyCandidate>& /*candidates*/) {
        return std::nullopt;
    }
    virtual void OnPlayerCancelledAction(std::int16_t /*simId*/, std::int16_t /*targetObjectId*/,
                                         int /*interactionId*/) {}
};

class IPluginSimulation {
public:
    virtual ~IPluginSimulation() = default;
    virtual std::optional<PluginExternalSeasons> ExternalSeasons() { return std::nullopt; }
    virtual std::optional<PluginExternalCalendar> ExternalCalendar() { return std::nullopt; }
    virtual std::int16_t House() = 0;
    virtual int Hours() = 0;
    virtual int Minutes() = 0;
    virtual int Month() { return 0; }
    virtual int DayOfMonth() { return 0; }
    virtual std::vector<PluginActor> Actors() { return {}; }
    virtual bool Paused() = 0;
    virtual int HouseholdFunds() = 0;
    virtual std::vector<PluginSim> HouseholdSims() = 0;
    virtual std::int16_t GetMotive(std::int16_t objectId, int motive) = 0;
    virtual bool TryCharge(int amount) = 0;
    virtual bool TryPay(int amount) = 0;
    virtual std::vector<PluginObject> Objects() {
        throw Base::NotSupportedException("Lot objects need plugin API version 2");
    }
    virtual std::vector<PluginInteraction> GetInteractions(std::int16_t /*simId*/, std::int16_t /*objectId*/) {
        throw Base::NotSupportedException("Pie menus need plugin API version 2");
    }
    virtual std::vector<std::string> GetDefinedInteractions(std::int16_t /*objectId*/) { return {}; }
    virtual bool TryQueueInteraction(std::int16_t /*simId*/, std::int16_t /*objectId*/, int /*interactionId*/,
                                     std::int16_t /*param0*/ = 0, bool /*global*/ = false) {
        throw Base::NotSupportedException("Queuing interactions needs plugin API version 2");
    }
    virtual std::vector<std::string> GetQueuedActions(std::int16_t /*simId*/) {
        throw Base::NotSupportedException("Action queues need plugin API version 2");
    }
    virtual bool TryQueuePairedSocialAction(const PluginPairedSocialRole& /*first*/,
                                            const PluginPairedSocialRole& /*second*/, std::int64_t& actionId) {
        actionId = 0;
        throw Base::NotSupportedException("Paired social actions need plugin API version 4");
    }
    virtual std::optional<PluginPairedSocialActionStatus> GetPairedSocialActionStatus(std::int64_t /*actionId*/) {
        throw Base::NotSupportedException("Paired social actions need plugin API version 4");
    }
    virtual std::int16_t ChangeMotive(std::int16_t /*simId*/, int /*motive*/, int /*delta*/) {
        throw Base::NotSupportedException("Motive changes need plugin API version 2");
    }
    virtual bool FreeWill() { throw Base::NotSupportedException("FreeWill state needs plugin API version 6"); }
    virtual bool AwayLot() { throw Base::NotSupportedException("AwayLot state needs plugin API version 6"); }
    virtual bool SimlessBuildMode() { return false; }
    virtual std::vector<PluginSimProfile> AllSims() {
        throw Base::NotSupportedException("Sim profiles need plugin API version 6");
    }
    virtual std::vector<PluginSimRelationship> GetRelationships(std::int16_t /*simId*/) {
        throw Base::NotSupportedException("Relationships need plugin API version 6");
    }
    virtual bool TryQueueAutonomousInteraction(std::int16_t /*simId*/, std::int16_t /*objectId*/,
                                               int /*interactionId*/, std::int16_t /*param0*/ = 0) {
        throw Base::NotSupportedException("Autonomous queuing needs plugin API version 6");
    }
    virtual bool TryCancelAutonomousAction(std::int16_t /*simId*/) {
        throw Base::NotSupportedException("Autonomous cancellation needs plugin API version 6");
    }
    virtual bool TryShowSimBalloon(std::int16_t /*simId*/, PluginBalloonStyle /*style*/,
                                   std::optional<std::int16_t> /*targetObjectId*/ = std::nullopt,
                                   std::optional<int> /*spriteId*/ = std::nullopt, bool /*crossedOut*/ = false,
                                   int /*durationTicks*/ = 90) {
        throw Base::NotSupportedException("Sim balloons need plugin API version 6");
    }
};

class IPluginContext {
public:
    virtual ~IPluginContext() = default;
    virtual std::int16_t GetObjectAttribute(std::int16_t /*objectId*/, int /*index*/) {
        throw Base::NotSupportedException("Object attributes need API3");
    }
    virtual void SetObjectAttribute(std::int16_t /*objectId*/, int /*index*/, std::int16_t /*value*/) {
        throw Base::NotSupportedException("Object attributes need API3");
    }
    virtual void SetObjectGraphic(std::int16_t /*objectId*/, std::int16_t /*graphic*/) {
        throw Base::NotSupportedException("Object graphics need API3");
    }
    virtual int ApiVersion() = 0;
    virtual std::string PackId() = 0;
    virtual std::string PackVersion() = 0;
    virtual int StateVersion() = 0;
    virtual IPluginSimulation& Simulation() = 0;
    virtual Base::Dictionary<std::string, std::string>& Values() = 0;
    virtual void SetPanelValue(const std::string& panelId, const std::string& binding, const std::string& value) = 0;
    virtual void ShowPanel(const std::string& /*panelId*/) {
        throw Base::NotSupportedException("ShowPanel needs plugin API version 2");
    }
    virtual void ShowPanel(const std::string& /*panelId*/, std::int16_t /*anchorObjectId*/) {
        throw Base::NotSupportedException("ShowPanel needs plugin API version 2");
    }
    virtual Base::Dictionary<std::string, std::string>& NeighborhoodValues() {
        throw Base::NotSupportedException("Neighborhood state needs API 3");
    }
    virtual int NeighborhoodStateVersion() { throw Base::NotSupportedException("Neighborhood state needs API 3"); }
    virtual std::optional<std::vector<std::uint8_t>> ReadLegacyNeighborhoodData(const std::string& /*filename*/) {
        throw Base::NotSupportedException("Legacy import needs API 3");
    }
    virtual std::vector<std::uint8_t> ReadPluginData(const std::string& /*filename*/) {
        throw Base::NotSupportedException("Plugin data needs API 3");
    }
    virtual PluginImage ReadImageResource(const std::string& /*resource*/) {
        throw Base::NotSupportedException("Image resources need API 3");
    }
    virtual void PlaySoundResource(const std::string& /*resource*/, std::int16_t /*ownerObjectId*/,
                                   const std::string& /*cue*/, bool /*loop*/ = false) {
        throw Base::NotSupportedException("Pack sound resources need API 3");
    }
    virtual void StopSoundResource(std::int16_t /*ownerObjectId*/, const std::string& /*cue*/) {
        throw Base::NotSupportedException("Pack sound resources need API 3");
    }
    virtual std::optional<std::int16_t> TryPlaceOwnedObject(std::uint32_t /*guid*/, int /*tileX*/, int /*tileY*/,
                                                            int /*level*/ = 1, std::int16_t /*direction*/ = 0,
                                                            std::optional<std::int16_t> /*clearForSimId*/ = std::nullopt) {
        throw Base::NotSupportedException("Pack object placement needs API 4");
    }
    virtual bool TryRemoveOwnedObject(std::int16_t /*objectId*/) {
        throw Base::NotSupportedException("Pack object removal needs API 4");
    }
    virtual std::optional<std::string> ResolveSimSuit(std::int16_t /*simId*/, char /*categoryPrefix*/,
                                                      int /*bodyStringIndex*/) {
        throw Base::NotSupportedException("Sim suit resolution needs API 4");
    }
    virtual void SetSimAppearanceOverride(std::int16_t /*simId*/, const std::optional<std::string>& /*bodySuitSpec*/,
                                          bool /*animateSpin*/ = true) {
        throw Base::NotSupportedException("Sim appearance overrides need API 4");
    }
    virtual void PublishClientState(const std::vector<std::uint8_t>& /*data*/) {}
    // The C# default returns a fresh dictionary on every call; this one is shared and starts empty.
    virtual Base::Dictionary<std::string, float>& SharedBlackboard() { return defaultBlackboard_; }
    virtual void Log(const std::string& message) = 0;

private:
    Base::Dictionary<std::string, float> defaultBlackboard_;
};

class ISimsPlugin {
public:
    virtual ~ISimsPlugin() = default;
    virtual void Initialize(IPluginContext& context) = 0;
    virtual void OnWorldLoaded() {}
    virtual bool PresentsExternalSeasons() { return false; }
    virtual void OnTick(std::int64_t /*update*/) {}
    virtual void OnPanelAction(const std::string& /*panelId*/, const std::string& /*action*/) {}
    virtual std::optional<std::string> OnCheat(const std::string& /*command*/,
                                               const std::vector<std::string>& /*args*/) {
        return std::nullopt;
    }
    virtual std::vector<std::string> CheatCommands() { return {}; }
    virtual float ScoreAutonomy(const PluginAutonomyChoice& /*choice*/, float score) { return score; }
    virtual std::vector<PluginMenuEntry> GetMenuEntries(std::int16_t /*simId*/, const PluginObject& /*target*/) {
        return {};
    }
    virtual void OnMenuEntry(std::int16_t /*simId*/, const PluginObject& /*target*/, const std::string& /*entryId*/) {}
    virtual bool AllowInteraction(std::int16_t /*simId*/, const PluginObject& /*target*/,
                                  const PluginInteraction& /*interaction*/) {
        return true;
    }
    virtual std::vector<PluginMenuEntry> GetGroundMenuEntries(std::int16_t /*simId*/,
                                                              const PluginGroundPoint& /*point*/) {
        return {};
    }
    virtual void OnGroundMenuEntry(std::int16_t /*simId*/, const PluginGroundPoint& /*point*/,
                                   const std::string& /*entryId*/) {}
    virtual std::optional<bool> OnSimAnticsGlobalCall(std::uint16_t /*subroutineId*/, const PluginObject& /*caller*/,
                                                      std::int16_t /*stackObjectId*/) {
        return std::nullopt;
    }
    virtual std::optional<std::vector<std::uint16_t>> InterceptedGlobalCalls() { return std::nullopt; }
    virtual void OnClientCommand(const std::string& /*command*/, const std::optional<std::string>& /*payload*/) {}
    virtual std::optional<std::vector<std::uint8_t>> SaveState() { return std::nullopt; }
    virtual void LoadState(int /*savedStateVersion*/, const std::vector<std::uint8_t>& /*data*/) {}
};

enum class PluginHudAnchor { ControlPanel = 0, ScreenTopLeft = 1, ScreenTopRight = 2, ScreenTopCenter = 3 };

struct PluginUiRect {
    double X = 0;
    double Y = 0;
    double Width = 0;
    double Height = 0;
    friend bool operator==(const PluginUiRect&, const PluginUiRect&) = default;
};

struct PluginNeighborhoodTexture {
    std::string Role;
    std::string Resource;
    int Width = 0;
    int Height = 0;
    int MapMode = 0;
    float X = 0.0f;
    float Y = 0.0f;
    float Scale = 1.0f;
};

class IPluginUiContext {
public:
    virtual ~IPluginUiContext() = default;
    virtual bool InLiveMode() = 0;
    virtual bool ControlPanelMinimized() = 0;
    virtual void RegisterImage(const std::string& imageKey, int pixelWidth, int pixelHeight,
                               std::span<const std::uint8_t> rgba, double logicalWidth = 0,
                               double logicalHeight = 0) = 0;
    virtual void DrawWidget(const std::string& widgetId, const std::string& imageKey, PluginHudAnchor anchor,
                            PluginUiRect rect, const std::optional<std::string>& tooltip = std::nullopt,
                            float opacity = 1.0f) = 0;
    virtual void ShowToastBanner(const std::string& text, double durationSeconds = 4.5) = 0;
};

class IClientPluginContext {
public:
    virtual ~IClientPluginContext() = default;
    virtual std::string PackId() = 0;
    virtual std::string PackVersion() = 0;
    virtual std::vector<std::uint8_t> ReadPluginData(const std::string& filename) = 0;
    virtual std::vector<std::uint8_t> ReadResourceBytes(const std::string& resource) = 0;
    virtual const Base::Dictionary<std::string, float>& Blackboard() = 0;
    virtual void SetBlackboardValue(const std::string& key, float value) = 0;
    virtual void SendServerCommand(const std::string& command, const std::optional<std::string>& payload = std::nullopt) = 0;
    virtual void Log(const std::string& message) = 0;
};

enum class PluginRenderStage { PreLighting = 0, Lighting = 1, Atmosphere = 2, PostProcess = 3 };

enum class PluginTextureFormat { ColorSrgb8 = 0, Float16Rgba = 1, MaskR8 = 2, Depth32Float = 3 };

enum class PluginBlendMode { Opaque = 0, AlphaPremultiplied = 1, DoubleModulate = 2 };

enum class SceneBufferKind {
    SceneColor = 0,
    SceneDepth = 1,
    GroundDepth = 2,
    LotHeightMap = 3,
    LotFootHeightMap = 4,
    WorldShadowDepth = 5,
    WorldShadowBackDepth = 6,
    IndoorArchitectureMask = 7,
    OverheadMap = 8,
    VoxelMap = 9,
    AvatarMask = 10,
    DepthSpriteColor = 11,
    EmptyTransparent = 12,
    EmptyFloat16 = 13,
    EmptyIndoorMask = 14,
    WorldSceneryShadowDepth = 15,
    SurroundingsSurfaceMask = 16,
    BuiltSurface = 17,
};

struct PluginTextureHandle {
    int Id = 0;
    int Width = 0;
    int Height = 0;
    friend bool operator==(const PluginTextureHandle&, const PluginTextureHandle&) = default;
};

struct PluginPixelRect {
    int X = 0;
    int Y = 0;
    int Width = 0;
    int Height = 0;
    friend bool operator==(const PluginPixelRect&, const PluginPixelRect&) = default;
};

struct PluginPointLight {
    float X = 0;
    float Y = 0;
    float Toward = 0;
    float SignedIntensity = 0;
    friend bool operator==(const PluginPointLight&, const PluginPointLight&) = default;
};

struct PluginSceneryInstance {
    std::uint32_t Guid = 0;
    std::string Name;
    float X = 0;
    float Y = 0;
};

struct PluginLotRenderState {
    int House = 0;
    std::int64_t SceneRevision = 0;
    int CameraOrientation = 0;
    int ViewLevel = 0;
    bool RoofsVisible = false;
    int LotWidth = 0;
    int LotHeight = 0;
    Base::Vector2 ViewportOrigin;
    float ViewportScale = 0;
    Base::Vector2 CanvasSize;
    std::optional<Base::Vector4> LotHeightFrame;
    float IndoorBaseAltitude = 0;
    std::optional<Base::Vector4> WorldShadowViewport;
    int Speed = 0;
    double DeltaSeconds = 0;
    int DebugViewMode = 0;
    bool ShadowsEnabled = false;
    std::optional<Base::Vector3> SunDirectionOverride;
    std::optional<float> TimeOverrideSeconds;
    std::vector<PluginPointLight> Lights;
    int SurroundingsMargin = 0;
    std::vector<PluginSceneryInstance> Scenery;
    std::optional<Base::Vector4> WorldSceneryShadowViewport;
    std::optional<Base::Vector4> WorldDynamicShadowBounds;
    std::optional<Base::Vector4> WorldVoxelShadowBounds;
    std::optional<Base::Vector4> WorldRoofShadowBounds;
    std::optional<Base::Vector4> WorldCasterZBounds;
    std::int64_t AnimationSequence = 0;
    std::int64_t DynamicSpriteSequence = 0;
    std::int64_t PreviousAnimationSequence = 0;
    std::int64_t PreviousDynamicSpriteSequence = 0;
    std::optional<std::vector<Base::Vector4>> AnimationDirtySceneBoxes;
    std::uint64_t HostRenderSignature = 0;
    bool HasBuildOverlay = false;
    bool VanillaLightingSuppressed = false;
    Base::Vector3 OutdoorLightTint{1.0f, 1.0f, 1.0f};
};

class IPluginRenderContext {
public:
    virtual ~IPluginRenderContext() = default;
    virtual PluginRenderStage Stage() = 0;
    virtual const PluginLotRenderState& Scene() = 0;
    virtual PluginTextureHandle AcquireSceneBuffer(SceneBufferKind kind) = 0;
    virtual PluginTextureHandle AcquireDepthSpriteColor(std::span<const PluginPixelRect> scissors = {}) = 0;
    virtual PluginTextureHandle GetOrCreateTarget(const std::string& key, int width, int height,
                                                  PluginTextureFormat format, bool& wasCreated) = 0;
    virtual PluginTextureHandle UploadTexture(const std::string& key, int width, int height,
                                              std::span<const std::uint8_t> rgba) = 0;
    virtual void ShareTexture(const std::string& globalKey, PluginTextureHandle texture) = 0;
    virtual bool TryGetSharedTexture(const std::string& globalKey, PluginTextureHandle& texture) = 0;
    virtual void CopyTexture(PluginTextureHandle source, PluginTextureHandle destination,
                             std::span<const PluginPixelRect> regions = {}) = 0;
    virtual void CopyTextureShifted(PluginTextureHandle source, PluginTextureHandle destination, int deltaX,
                                    int deltaY) = 0;
    virtual void StampDepthSprites(PluginTextureHandle depthTarget, float alphaCutoff,
                                   std::span<const PluginPixelRect> scissors = {}) = 0;
    virtual void DrawFullscreenPass(const std::string& fragmentShaderResource, PluginTextureHandle target,
                                    PluginBlendMode blendMode, bool loadTarget,
                                    std::span<const PluginTextureHandle> sampledTextures,
                                    std::span<const std::uint8_t> uniformBytes,
                                    std::optional<PluginTextureHandle> secondaryTarget = std::nullopt,
                                    std::uint32_t linearSamplerMask = 0,
                                    std::span<const PluginPixelRect> scissors = {}) = 0;
};

class IPluginAudioContext {
public:
    virtual ~IPluginAudioContext() = default;
    virtual bool Paused() = 0;
    virtual void SetEnvironmentMuffle(float gain, float cutoffHz) = 0;
    virtual void SetAmbientLoop(const std::string& cue, const std::string& packResource, float gain) = 0;
    virtual void PlayEvent(const std::string& /*name*/) {}
};

class ISimsClientPlugin {
public:
    virtual ~ISimsClientPlugin() = default;
    virtual void Initialize(IClientPluginContext& context) = 0;
    virtual void OnServerState(std::span<const std::uint8_t> /*data*/) {}
    virtual void BuildHud(IPluginUiContext& /*ui*/) {}
    virtual bool OnHudClick(const std::string& /*widgetId*/) { return false; }
    virtual void TransformNeighborhoodTexture(const PluginNeighborhoodTexture& /*texture*/,
                                              std::span<std::uint8_t> /*rgba*/) {}
    virtual bool SuppressVanillaRoomLighting() { return false; }
    virtual std::optional<std::string> TerrainFragmentShader() { return std::nullopt; }
    virtual std::vector<PluginRenderStage> RenderStages() { return {}; }
    virtual void Render(IPluginRenderContext& /*render*/) {}
    virtual void UpdateAudio(IPluginAudioContext& /*audio*/) {}
};

}  // namespace SimsNative::Plugins
