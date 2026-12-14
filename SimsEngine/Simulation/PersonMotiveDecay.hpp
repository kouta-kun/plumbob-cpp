#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"

namespace SimsEngine::Simulation {

struct PersonMotiveDecayProfile {
    float EnergySpan = 0;
    float WakeHours = 0;
    float WakeHour = 0;
    float EnergyDrift = 0;
    float HungerToBladderMultiplier = 0;
    float ComfortDecrementActive = 0;
    float ComfortDecrementLazy = 0;
    float HungerDecrementRatio = 0;
    float SocialDecrementBase = 0;
    float SocialDecrementMultiplier = 0;
    float FunDecrementAwake = 0;
    float FunMultiplierAsleep = 0;
    float HygieneDecrementAwake = 0;
    float HygieneDecrementAsleep = 0;
    float BladderDecrementAwake = 0;
    float BladderDecrementAsleep = 0;
    bool IsPet = false;
    static PersonMotiveDecayProfile Read(const Formats::IffFile& global, std::uint16_t id, bool isPet);
    friend bool operator==(const PersonMotiveDecayProfile&, const PersonMotiveDecayProfile&) = default;
};

struct PersonMoodWeightCurve {
    struct Point {
        float Motive = 0;
        float Weight = 0;
    };
    std::vector<Point> Points;
    float Evaluate(float motive) const;
    static PersonMoodWeightCurve Parse(const std::string& source, const std::string& value);
};

struct PersonMotiveDecayTuning {
    PersonMotiveDecayProfile Adult;
    PersonMotiveDecayProfile Dog;
    PersonMotiveDecayProfile Cat;
    std::vector<PersonMoodWeightCurve> AdultMoodCurves;
    std::vector<PersonMoodWeightCurve> ChildMoodCurves;
    std::vector<PersonMoodWeightCurve> AdultScoreCurves;
    std::vector<PersonMoodWeightCurve> ChildScoreCurves;

    const PersonMoodWeightCurve* ScoreCurve(XPerson* person, int row) const;
    static PersonMotiveDecayTuning Read(const Formats::IffFile& global);

private:
    static std::vector<PersonMoodWeightCurve> ReadScoreCurves(const Formats::IffFile& global, std::uint16_t id);
    static std::vector<PersonMoodWeightCurve> ReadMoodCurves(const Formats::IffFile& global, std::uint16_t id);

public:
    void Apply(XPerson* person, int gameHour) const;
    void Apply(std::vector<float>& motives, std::vector<float>& savedValues7CC, std::vector<std::int16_t>& personData,
               int gameHour) const;

private:
    static const std::array<int, 7> MoodMotiveIndices;
    void ApplyMood(std::vector<float>& motives, std::vector<std::int16_t>& personData) const;
};

}  // namespace SimsEngine::Simulation
