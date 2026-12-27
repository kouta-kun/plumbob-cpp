#include "Base/FloatClass.hpp"
#include "SimsEngine/Simulation/PersonMotiveDecay.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <regex>

#include "Base/Exceptions.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/SimulatorConstants.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"

namespace SimsEngine::Simulation {

namespace {

const std::regex& PointPattern() {
    static const std::regex pattern(R"(\(\s*(-?[0-9]+(?:\.[0-9]+)?)\s*;\s*(-?[0-9]+(?:\.[0-9]+)?)\s*\))");
    return pattern;
}

float ParseFloat(const std::string& text) {
    float value = 0;
    std::from_chars(text.data(), text.data() + text.size(), value);
    return value;
}

PersonMoodWeightCurve::Point ToPoint(const std::smatch& match) {
    return {ParseFloat(match[1].str()), ParseFloat(match[2].str())};
}

bool IsBlank(const std::string& text, std::size_t from, std::size_t to) {
    for (auto at = from; at < to; at++)
        if (std::string_view(" \t\r\n\f\v").find(text[at]) == std::string_view::npos) return false;
    return true;
}

}  // namespace

PersonMotiveDecayProfile PersonMotiveDecayProfile::Read(const Formats::IffFile& global, std::uint16_t id, bool isPet) {
    const auto* chunk = global.Find(Formats::ResourceType::Fcns, id);
    if (!chunk)
        throw Base::InvalidDataException(global.Source() + ": missing FCNS " + std::to_string(id) +
                                         " person motive tuning.");
    const auto constants = Formats::SimulatorConstants::Read(global, *chunk);
    const auto required = [&](const char* name) {
        for (const auto& entry : constants.Entries())
            if (Base::EqualsOrdinalIgnoreCase(entry.Name, name)) return entry.Value;
        throw Base::InvalidDataException(global.Source() + ": FCNS " + std::to_string(id) + " is missing '" + name +
                                         "'.");
    };

    PersonMotiveDecayProfile profile;
    profile.EnergySpan = required("energy span");
    profile.WakeHours = required("wake hours");
    profile.WakeHour = required("wake hour");
    profile.EnergyDrift = required("energy drift");
    profile.HungerToBladderMultiplier = required("hunger to bladder multiplier");
    profile.ComfortDecrementActive = required("comfort decrement active");
    profile.ComfortDecrementLazy = required("comfort decrement lazy");
    profile.HungerDecrementRatio = required("hunger decrement ratio");
    profile.SocialDecrementBase = required("social decrement base");
    profile.SocialDecrementMultiplier = required("social decrement multiplier");
    profile.FunDecrementAwake = required("ent decrement, awake");
    profile.FunMultiplierAsleep = required("ent multiplier, asleep");
    profile.HygieneDecrementAwake = required("hyg decrement, awake");
    profile.HygieneDecrementAsleep = required("hyg decrement, asleep");
    profile.BladderDecrementAwake = required("bladder decrement, awake");
    profile.BladderDecrementAsleep = required("bladder decrement, asleep");
    profile.IsPet = isPet;
    return profile;
}

float PersonMoodWeightCurve::Evaluate(float motive) const {
    if (Points.empty()) return 0.0f;
    if (Points.size() == 1 || motive >= Points.back().Motive) return Points.back().Weight;
    if (motive <= Points.front().Motive) return Points.front().Weight;

    for (int index = static_cast<int>(Points.size()) - 2; index >= 0; index--) {
        const auto& left = Points[index];
        const auto& right = Points[index + 1];
        if (motive - right.Motive > 0.0f) return right.Weight;
        if (motive > left.Motive)
            return left.Weight +
                   (right.Weight - left.Weight) * ((motive - left.Motive) / (right.Motive - left.Motive));
    }
    return Points.front().Weight;
}

PersonMoodWeightCurve PersonMoodWeightCurve::Parse(const std::string& source, const std::string& value) {
    PersonMoodWeightCurve curve;
    auto& points = curve.Points;
    std::size_t consumed = 0;
    const auto malformed = [&] {
        return Base::InvalidDataException(source + ": malformed mood curve '" + value + "'.");
    };
    for (std::sregex_iterator match(value.begin(), value.end(), PointPattern()), end; match != end; ++match) {
        const auto index = static_cast<std::size_t>(match->position());
        if (!IsBlank(value, consumed, index)) throw malformed();
        points.push_back(ToPoint(*match));
        consumed = index + static_cast<std::size_t>(match->length());
    }
    if (points.empty() && IsBlank(value, 0, value.size())) return curve;
    if (points.empty() || !IsBlank(value, consumed, value.size())) throw malformed();
    for (std::size_t i = 1; i < points.size(); i++)
        if (points[i - 1].Motive >= points[i].Motive)
            throw Base::InvalidDataException(source + ": mood-curve motive breakpoints must be strictly increasing.");
    return curve;
}

const std::array<int, 7> PersonMotiveDecayTuning::MoodMotiveIndices = {7, 6, 8, 9, 15, 13, 14};

const PersonMoodWeightCurve* PersonMotiveDecayTuning::ScoreCurve(XPerson* person, int row) const {
    const auto age = (*person)[PersonData::PersonAge];
    const auto& curves = age > 0 && age <= 17 ? ChildScoreCurves : AdultScoreCurves;
    return row < static_cast<int>(curves.size()) ? &curves.at(row) : nullptr;
}

PersonMotiveDecayTuning PersonMotiveDecayTuning::Read(const Formats::IffFile& global) {
    PersonMotiveDecayTuning tuning;
    tuning.Adult = PersonMotiveDecayProfile::Read(global, 1, false);
    tuning.Dog = PersonMotiveDecayProfile::Read(global, 5, true);
    tuning.Cat = PersonMotiveDecayProfile::Read(global, 6, true);
    tuning.AdultMoodCurves = ReadMoodCurves(global, 0x1f6);
    tuning.ChildMoodCurves = ReadMoodCurves(global, 0x1f8);
    tuning.AdultScoreCurves = ReadScoreCurves(global, 0x1f5);
    tuning.ChildScoreCurves = ReadScoreCurves(global, 0x1f7);
    return tuning;
}

std::vector<PersonMoodWeightCurve> PersonMotiveDecayTuning::ReadScoreCurves(const Formats::IffFile& global,
                                                                            std::uint16_t id) {
    const auto* chunk = global.Find(Formats::ResourceType::Str, id);
    if (!chunk)
        throw Base::InvalidDataException(global.Source() + ": missing STR# " + std::to_string(id) +
                                         " motive score curves.");
    std::vector<PersonMoodWeightCurve> curves;
    const auto table = Formats::StringTable::Read(global, *chunk);
    for (const auto& entry : table.Entries()) {
        PersonMoodWeightCurve curve;
        for (std::sregex_iterator match(entry.Value.begin(), entry.Value.end(), PointPattern()), end; match != end;
             ++match)
            curve.Points.push_back(ToPoint(*match));
        std::ranges::stable_sort(curve.Points, {}, &PersonMoodWeightCurve::Point::Motive);
        curves.push_back(std::move(curve));
    }
    return curves;
}

std::vector<PersonMoodWeightCurve> PersonMotiveDecayTuning::ReadMoodCurves(const Formats::IffFile& global,
                                                                           std::uint16_t id) {
    const auto* chunk = global.Find(Formats::ResourceType::Str, id);
    if (!chunk)
        throw Base::InvalidDataException(global.Source() + ": missing STR# " + std::to_string(id) + " mood curves.");
    const auto table = Formats::StringTable::Read(global, *chunk);
    if (table.Truncated() || table.Entries().size() != MoodMotiveIndices.size())
        throw Base::InvalidDataException(global.Source() + ": STR# " + std::to_string(id) +
                                         " must contain seven complete mood curves.");
    std::vector<PersonMoodWeightCurve> curves;
    for (std::size_t index = 0; index < table.Entries().size(); index++)
        curves.push_back(PersonMoodWeightCurve::Parse(
            global.Source() + ": STR# " + std::to_string(id) + " mood curve " + std::to_string(index) + " (motive " +
                std::to_string(MoodMotiveIndices[index]) + ")",
            table.Entries()[index].Value));
    return curves;
}

void PersonMotiveDecayTuning::Apply(XPerson* person, int gameHour) const {
    if (!person) throw Base::ArgumentNullException("person");
    Apply(person->Motives, person->SavedPersonValues7CC, person->PersonData, gameHour);
}

void PersonMotiveDecayTuning::Apply(std::vector<float>& motives, std::vector<float>& savedValues7CC,
                                    std::vector<std::int16_t>& personData, int gameHour) const {
    const auto motive = [&motives](Motive which) -> float& { return motives.at(static_cast<std::size_t>(which)); };
    const auto data = [&personData](PersonData which) { return personData.at(static_cast<std::size_t>(which)); };

    const auto gender = data(PersonData::Gender);
    const auto& tuning = (gender & 2) != 0 ? Dog : (gender & 4) != 0 ? Cat : Adult;
    const bool asleep = motive(Motive::SleepState) < 0;
    float energy = motive(Motive::Energy);

    if (asleep) {
        const float gain = tuning.IsPet ? tuning.WakeHours / 30.0f
                                        : tuning.EnergySpan / (24.0f - tuning.WakeHours) / 30.0f;
        energy += gain;
        if (static_cast<float>(gameHour) > tuning.WakeHour &&
            static_cast<float>(gameHour) < tuning.WakeHour + tuning.WakeHours)
            energy -= tuning.EnergyDrift;
    } else {
        const float loss = tuning.IsPet ? tuning.EnergySpan / 30.0f : tuning.EnergySpan / tuning.WakeHours / 30.0f;
        energy -= loss;
    }
    motive(Motive::Energy) = energy;

    const float hunger = motive(Motive::Hunger);
    const float priorHunger = savedValues7CC.at(static_cast<std::size_t>(Motive::Hunger));
    const float hungerGain = hunger - priorHunger;
    if (hungerGain > 0) motive(Motive::Bladder) -= hungerGain * tuning.HungerToBladderMultiplier;

    const auto active = data(PersonData::ActivePlayfulPersonality);
    motive(Motive::Comfort) -=
        active * (tuning.ComfortDecrementActive - tuning.ComfortDecrementLazy) * 0.001f + tuning.ComfortDecrementLazy;
    motive(Motive::Hunger) -= (100.0f + hunger) * tuning.HungerDecrementRatio;

    if (!asleep)
        motive(Motive::Social) -= data(PersonData::OutgoingFriendlyPersonality) * tuning.SocialDecrementMultiplier +
                                  tuning.SocialDecrementBase;

    if (asleep)
        motive(Motive::Fun) *= tuning.FunMultiplierAsleep;
    else
        motive(Motive::Fun) -= tuning.FunDecrementAwake;

    motive(Motive::Hygiene) -= asleep ? tuning.HygieneDecrementAsleep : tuning.HygieneDecrementAwake;
    motive(Motive::Bladder) -= asleep ? tuning.BladderDecrementAsleep : tuning.BladderDecrementAwake;

    const auto clampLen = std::min(motives.size(), savedValues7CC.size());
    for (std::size_t index = 0; index < motives.size(); index++) {
        const float value = Base::IsFinite(motives[index]) ? motives[index] : 0.0f;
        motives[index] = std::clamp(value, -100.0f, 100.0f);
        if (index < clampLen) savedValues7CC[index] = motives[index];
    }

    ApplyMood(motives, personData);
}

void PersonMotiveDecayTuning::ApplyMood(std::vector<float>& motives, std::vector<std::int16_t>& personData) const {
    const auto age = personData.at(static_cast<std::size_t>(PersonData::PersonAge));
    const auto& curves = age > 0 && age <= 17 ? ChildMoodCurves : AdultMoodCurves;
    if (curves.size() != MoodMotiveIndices.size()) return;

    const auto gender = personData.at(static_cast<std::size_t>(PersonData::Gender));
    float numerator = 0.0f;
    float denominator = 0.0f;
    for (std::size_t curveIndex = 0; curveIndex < MoodMotiveIndices.size(); curveIndex++) {
        const float value = motives.at(MoodMotiveIndices[curveIndex]);
        // Sims.exe (FUN_0045d2d1) compares the motive value against 13f rather than the Room motive ID.
        if (gender >= 2 && value == 13.0f) continue;
        const float weight = curves[curveIndex].Evaluate(value);
        numerator += weight * value;
        denominator += weight;
    }
    if (denominator > 0.0f && Base::IsFinite(numerator / denominator))
        motives.at(static_cast<std::size_t>(Motive::Mood)) = std::clamp(numerator / denominator, -100.0f, 100.0f);
}

}  // namespace SimsEngine::Simulation
