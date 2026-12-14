#pragma once

#include "SimsEngine/Simulation/Labels.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

struct PersonMotiveDecayTuning;

struct MotiveAdvertisement {
    std::int16_t Kind = 0;
    std::int16_t Base = 0;
    std::int16_t Scale = 0;
    friend bool operator==(const MotiveAdvertisement&, const MotiveAdvertisement&) = default;
};

class AutonomyMotiveCatalog {
public:
    static const std::vector<std::int16_t>& All() { return MotiveIds; }
    static float EvaluateCurve(std::int16_t motiveId, float value) {
        return EvaluateCurve(nullptr, nullptr, motiveId, value);
    }
    static float EvaluateCurve(const PersonMotiveDecayTuning* tuning, XPerson* person, std::int16_t motiveId,
                               float value);

private:
    static const std::vector<std::int16_t> MotiveIds;
};

struct InteractionRecord {
    bool AutoFirst = false;
    bool Passed = false;
    std::int16_t AttenuationCode = 0;
    float CustomAttenuation = 0;
    std::vector<MotiveAdvertisement> Advertisement;
    std::int16_t Action = 0;
    static InteractionRecord FromTtab(const Formats::Interaction& interaction, bool passed,
                                      std::vector<MotiveAdvertisement> advertisement);
    static InteractionRecord FromTtab(const Formats::Interaction& interaction, bool passed);
};

struct AutonomyLot {
    bool Forced = false;
    bool Paused = false;
    bool FlagB = false;
    int LotKey = 0;
    std::int16_t LotId = 0;
    int Rotation = 0;
    XObject* ActivePerson = nullptr;
};

struct FindBestInteractionTuning {
    float FamilyMinimum = 0.2f;
    float VisitorMinimum = 0.05f;
    float SittingMinimum = 0.2f;
    int RandomSelectionCount = 10;
    int FriendshipThreshold = 25;
    float FamilyLowAttenuation = 0.002f;
    float FamilyModerateAttenuation = 0.02f;
    float FamilyHighAttenuation = 0.1f;
    float VisitorLowAttenuation = 0.002f;
    float VisitorModerateAttenuation = 0.02f;
    float VisitorHighAttenuation = 0.1f;
    float FallbackAttenuation = 0.02f;
    float FacingDistanceLimit = 7.0f;
    static FindBestInteractionTuning FromSimulatorConstants(const Formats::SimulatorConstants& constants);
};

class FindBestInteractionPrimitive {
private:
    static constexpr float AdvertisementScale = 0.001f;
    static constexpr float PersonalityScale = 0.001f;
    static constexpr float One = 1.0f;
    static constexpr int InvertedPersonality = 1000;
    static constexpr int InteractionsField = 7;
    static constexpr int EligibleBit = 19;
    static constexpr std::int16_t ClassWithUsesRoom = 0x2e;
    static constexpr ObjectData RoomKeyField = ObjectData::Room;

public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);
    static XObject* ResolveInteractionLead(SimulationWorld& world, XObject* candidate);

private:
    struct PersonalityUse {
        int Field = 0;
        bool Invert = false;
    };
    struct ScoredInteraction {
        std::int16_t Candidate = 0;
        std::int16_t Action = 0;
        float Score = 0;
        bool AutoFirst = false;
        int Order = 0;
    };

    static bool PassesGate(XPerson* person, const AutonomyLot& lot);
    static bool ConsideredForScore(SimulationWorld& world, XObject* candidate, bool classFlag);
    static bool HasClassWithUses(XPerson* person, int count);
    static bool FacingAllows(int facing, XObject* candidate, float distance, const FindBestInteractionTuning& tuning);
    static float Attenuation(const InteractionRecord& record, const FindBestInteractionTuning& tuning, bool visitor);
    static float Baseline(SimulationWorld& world, XPerson* person, const std::vector<std::int16_t>& motives);

public:
    static float EvaluateMotiveDelta(XPerson* person, const MotiveAdvertisement& entry);
    static std::vector<float> EvaluateMotiveDeltas(XPerson* person,
                                                   const std::vector<MotiveAdvertisement>& advertisement);

private:
    static bool HasAnyAdvertisement(const std::vector<MotiveAdvertisement>& advertisement);
    static float AdvertisementMean(SimulationWorld& world, XPerson* person, const std::vector<std::int16_t>& motives,
                                   const std::vector<MotiveAdvertisement>& advertisement);
    static PersonalityUse Personality(std::int16_t kind);
    static bool InTransitRange(std::int16_t state) { return state > 0x27 && state < 0x32; }
    static XPerson* Person(const TreeContext& context);
};

}  // namespace SimsEngine::Simulation
