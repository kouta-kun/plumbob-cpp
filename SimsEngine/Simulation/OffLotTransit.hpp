#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"

namespace SimsEngine::Simulation {

class OffLotTransitManager {
public:
    static constexpr std::int16_t SyntheticIdBase = 30000;

private:
    static constexpr std::int16_t SyntheticIdSpan = 2400;

public:
    struct VehiclePartSnapshot {
        std::uint32_t Guid = 0;
        float RelTileX = 0;
        float RelTileY = 0;
        std::int16_t Direction = 0;
        std::int16_t Graphic = 0;
        std::vector<std::int16_t> DynamicSpriteFlags;
    };

    struct MemberOffset {
        float Dx = 0;
        float Dy = 0;
    };

    struct ApproachingVehicle {
        std::int16_t LeadId = 0;
        int Level = 0;
        float Fx = 0;
        float Fy = 0;
        float MinRearProj = 0;
        float MaxFwdProj = 0;
        Base::HashSet<std::int16_t> MemberIds;
        Base::Dictionary<std::int16_t, MemberOffset> MemberOffsets;
        Base::HashSet<std::int16_t> HeldPassengerIds;
        float TargetLeadX = 0;
        float TargetLeadY = 0;
        float PrevLeadX = 0;
        float PrevLeadY = 0;
        float CurrentLeadX = 0;
        float CurrentLeadY = 0;
        bool WarmupTickPending = false;
        bool BrakingStop = false;
        Base::Vector2 InterpolatedLead(float subTickAlpha) const;
    };

    struct DepartingVehicle {
        std::int16_t SyntheticObjectId = 0;
        int Level = 0;
        float Fx = 0;
        float Fy = 0;
        float MinRearProj = 0;
        std::vector<VehiclePartSnapshot> Parts;
        float PrevLeadX = 0;
        float PrevLeadY = 0;
        float CurrentLeadX = 0;
        float CurrentLeadY = 0;
        Base::Vector2 InterpolatedLead(float subTickAlpha) const;
    };

    struct ApproachingPerson {
        std::int16_t PersonId = 0;
        float InwardX = 0;
        float InwardY = 0;
        float RootDirection = 0;
        float TilesPerTick = 0;
        float TargetTileX = 0;
        float TargetTileY = 0;
        std::int16_t SavedDirection = 0;
        std::optional<float> SavedRootDirection;
        int SavedControlState = 0;
        std::shared_ptr<AvatarAnimationPlayback> SavedPlayback;
        float PrevTileX = 0;
        float PrevTileY = 0;
        float CurrentTileX = 0;
        float CurrentTileY = 0;
        Base::Vector2 InterpolatedTile(float subTickAlpha) const;
    };

    struct DepartingPerson {
        int TransitId = 0;
        std::int16_t SyntheticObjectId = 0;
        XPerson* Person = nullptr;
        int Level = 0;
        float OutwardX = 0;
        float OutwardY = 0;
        float RootDirection = 0;
        float TilesPerTick = 0;
        float PrevTileX = 0;
        float PrevTileY = 0;
        float CurrentTileX = 0;
        float CurrentTileY = 0;
        Base::Vector2 InterpolatedTile(float subTickAlpha) const;
    };

private:
    struct LiveVehicleState {
        std::int16_t LeadId = 0;
        int Level = 0;
        std::int16_t Direction = 0;
        float LeadTileX = 0;
        float LeadTileY = 0;
        float MinRearProj = 0;
        std::vector<VehiclePartSnapshot> Parts;
    };
    struct LiveBorderPersonState {
        XPerson* Person = nullptr;
        int Level = 0;
        float TileX = 0;
        float TileY = 0;
    };
    struct TilePosition {
        int TileX = 0;
        int TileY = 0;
    };
    struct Forward {
        float Fx = 0;
        float Fy = 0;
    };
    struct Inward {
        float InX = 0;
        float InY = 0;
        std::int16_t InDir = 0;
    };

    bool baselineCaptured_ = false;
    int nextTransitSeq_ = 0;
    Base::HashSet<std::int16_t> seenVehicleLeads_;
    Base::HashSet<std::int16_t> seenVisiblePeople_;
    Base::HashSet<std::int16_t> baselinePeople_;
    Base::HashSet<std::int16_t> prevVisiblePeople_;
    Base::Dictionary<std::int16_t, std::shared_ptr<ApproachingVehicle>> approachingVehicles_;
    Base::Dictionary<std::int16_t, std::int16_t> approachingVehicleByMember_;
    Base::HashSet<std::int16_t> heldPassengers_;
    std::vector<std::shared_ptr<DepartingVehicle>> departingVehicles_;
    Base::Dictionary<std::int16_t, LiveVehicleState> liveVehicles_;
    Base::Dictionary<std::int16_t, std::shared_ptr<ApproachingPerson>> approachingPeople_;
    std::vector<std::shared_ptr<DepartingPerson>> departingPeople_;
    Base::Dictionary<std::int16_t, LiveBorderPersonState> liveBorderPeople_;

public:
    std::vector<std::shared_ptr<ApproachingVehicle>> ApproachingVehicles() const;
    const std::vector<std::shared_ptr<DepartingVehicle>>& DepartingVehicles() const { return departingVehicles_; }
    std::vector<std::shared_ptr<ApproachingPerson>> ApproachingPeople() const;
    const std::vector<std::shared_ptr<DepartingPerson>>& DepartingPeople() const { return departingPeople_; }
    bool HasActiveVehicleTransit() const;
    bool HasActivePersonTransit() const { return approachingPeople_.Count() > 0 || !departingPeople_.empty(); }

private:
    std::int16_t NextSyntheticObjectId();

public:
    void CaptureBaseline(SimulationWorld& world);
    void EnsureBaseline(SimulationWorld& world);
    bool ShouldHoldObjectTick(XObject* item) const;
    bool IsHiddenVehiclePassenger(std::int16_t personId) const { return heldPassengers_.Contains(personId); }
    bool IsApproachingVehicleMember(std::int16_t objectId) const {
        return approachingVehicleByMember_.ContainsKey(objectId);
    }
    bool TryGetApproachingPersonVisual(std::int16_t personId, float subTickAlpha, Base::Vector2& tilePos,
                                       float& rootDirection) const;
    bool IsEntityOutsideLotBounds(SimulationWorld& world, std::int16_t objectId) const;
    static bool IsCarGlobalsLead(SimulationWorld& world, XObject* item);

private:
    static bool IsVisibleOnLot(XObject* item);
    static Forward ForwardVector(std::int16_t direction);
    static std::vector<TilePosition> CollectBorderPedestrianPortals(SimulationWorld& world, int lotDim);
    static bool HasCarPortal(SimulationWorld& world);

public:
    void StepAfterTick(SimulationWorld& world);

private:
    void ReleaseApproachingVehicle(std::int16_t leadId, ApproachingVehicle& appVeh);
    static float ConfigureWalkLoop(SimulationWorld& world, XPerson* person, bool preserveFrame);
    static float EntryBorderDistance(float tx, float ty, float fx, float fy, int lotDim);
    static float ExitBorderDistance(float tx, float ty, float fx, float fy, int lotDim);
    static bool IsNearAnyPortal(int tx, int ty, const std::vector<TilePosition>& portals, int maxChebyshev);
    static bool IsNearAnyVehicle(float tx, float ty, const std::vector<LiveVehicleState>& vehicles);
    static Inward InwardBorderDirection(int tx, int ty, int lotDim);
};

}  // namespace SimsEngine::Simulation
