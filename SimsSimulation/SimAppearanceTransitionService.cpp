#include "SimsSimulation/SimAppearanceTransitionService.hpp"

#include <algorithm>
#include <set>
#include <vector>

#include "Base/Number.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Simulation/PersonAgeCategory.hpp"

using namespace SimsEngine::Simulation;

namespace SimsSimulation {

namespace {

std::vector<XPerson*> People(SimulationWorld& world) {
    std::vector<XPerson*> people;
    for (auto* item : world.WalkOrder)
        if (auto* person = dynamic_cast<XPerson*>(item)) people.push_back(person);
    return people;
}

bool Contains(const std::vector<std::int16_t>& values, std::int16_t value) {
    return std::find(values.begin(), values.end(), value) != values.end();
}

}  // namespace

void SimAppearanceTransitionService::SetAppearanceOverride(std::int16_t simId, const std::optional<std::string>& bodySuitSpec,
                                                           bool animateSpin) {
    std::optional<std::string> normalized;
    if (bodySuitSpec && !Base::Trim(*bodySuitSpec).empty()) normalized = std::string(Base::Trim(*bodySuitSpec));
    if (!normalized) {
        if (appliedSuits_.contains(simId)) desiredSuits_[simId] = {std::nullopt, animateSpin};
        else desiredSuits_.erase(simId);
    } else {
        desiredSuits_[simId] = {std::move(normalized), animateSpin};
    }
}

void SimAppearanceTransitionService::Tick(SimulationWorld& world) {
    worldForTick_ = &world;
    const auto people = People(world);
    std::set<std::int16_t> present;
    for (const auto* person : people) present.insert(person->Id);
    std::set<std::int16_t> gone;
    for (const auto& [id, spec] : appliedSuits_)
        if (!present.contains(id)) gone.insert(id);
    for (const auto& [id, desired] : desiredSuits_)
        if (!present.contains(id)) gone.insert(id);
    for (const auto id : gone) {
        if (const auto removed = transitions_.find(id); removed != transitions_.end()) {
            removed->second.ChangePlayback->EventQueue.clear();
            transitions_.erase(removed);
        }
        appliedSuits_.erase(id);
        desiredSuits_.erase(id);
    }

    for (XPerson* found : people) {
        XPerson& person = *found;
        const bool eligible = person[PersonData::PersonType] < 2 && person[PersonData::IsGhost] == 0 &&
                              person[PersonData::CurrentOutfit] == 0 && person.SavedCharacter && person.SavedCharacter->Parts.size() == 5;

        const auto request = desiredSuits_.find(person.Id);
        const std::optional<std::string> targetSpec =
            eligible && request != desiredSuits_.end() ? request->second.SuitSpec : std::nullopt;
        const bool animate = request == desiredSuits_.end() || request->second.Animate;

        if (const auto active = transitions_.find(person.Id); active != transitions_.end()) {
            Transition& transition = active->second;
            if (!eligible || targetSpec != transition.TargetSuitSpec) {
                Cancel(person, transition);
                transitions_.erase(active);
            } else {
                bool change = false;
                if (!transition.OutfitApplied) {
                    change = Contains(transition.ChangePlayback->EventQueue, 101);
                    if (!change) {
                        const auto pending = std::find(person.PendingAnimationEvents.begin(), person.PendingAnimationEvents.end(), 101);
                        if (pending != person.PendingAnimationEvents.end()) {
                            person.PendingAnimationEvents.erase(pending);
                            change = true;
                        }
                    }
                }
                if (change) {
                    ApplyPresentation(person, transition.TargetPresentation, transition.TargetSuitSpec);
                    transition.OutfitApplied = true;
                }
                if (transition.ChangePlayback->EndReached) {
                    if (!transition.OutfitApplied) ApplyPresentation(person, transition.TargetPresentation, transition.TargetSuitSpec);
                    RestorePreviousPlayback(person, transition);
                    person.NativeOutfitTransitionActive = false;
                    transitions_.erase(active);
                }
                continue;
            }
        }

        if (!eligible) {
            person.PresentationCharacter.reset();
            appliedSuits_.erase(person.Id);
            continue;
        }

        std::optional<std::string> currentSpec;
        if (person.PresentationCharacter) {
            if (const auto applied = appliedSuits_.find(person.Id); applied != appliedSuits_.end()) currentSpec = applied->second;
        }
        if (targetSpec == currentSpec) {
            if (!targetSpec) desiredSuits_.erase(person.Id);
            continue;
        }

        if (!animate) {
            ApplyPresentation(person, BuildPresentation(*person.SavedCharacter, targetSpec), targetSpec);
            if (!targetSpec) desiredSuits_.erase(person.Id);
            continue;
        }

        if (!person.NativeRouteParents.empty() ||
            (person.NativeRoute && (person.NativeRoute->PendingPortalId != 0 || person.NativeRoute->AnimatorFollowState == -1)))
            continue;

        Start(person, targetSpec);
    }
}

std::optional<SimAppearanceTransitionService::Character> SimAppearanceTransitionService::BuildPresentation(
    const Character& baseline, const std::optional<std::string>& suitSpec) {
    if (!suitSpec || suitSpec->empty()) return std::nullopt;
    Character presentation = baseline;
    const auto comma = suitSpec->find(',');
    presentation.Parts.at(0) = comma != std::string::npos
                                   ? Character::Pair{suitSpec->substr(0, comma), suitSpec->substr(comma + 1)}
                                   : Character::Pair{*suitSpec, ""};
    return presentation;
}

void SimAppearanceTransitionService::Start(XPerson& person, const std::optional<std::string>& targetSuitSpec) {
    auto target = BuildPresentation(*person.SavedCharacter, targetSuitSpec);
    const std::string animationName = PersonAgeCategory::IsChild(&person) ? "c2o-clotheschange" : "a2o-clotheschange";
    std::shared_ptr<const AvatarAnimationClip> clip;
    if (worldForTick_ != nullptr) {
        for (const auto& [key, item] : worldForTick_->AvatarAnimationTable) {
            if (!Base::EqualsOrdinalIgnoreCase(item->Name, animationName)) continue;
            clip = item;
            break;
        }
    }
    if (!clip || std::none_of(clip->Events.begin(), clip->Events.end(), [](const auto& item) { return item.Value == 101; })) {
        ApplyPresentation(person, std::move(target), targetSuitSpec);
        if (!targetSuitSpec) desiredSuits_.erase(person.Id);
        return;
    }

    auto playback = std::make_shared<AvatarAnimationPlayback>(clip, /*backwards=*/false, /*loop=*/false, person.AnimatorMilliseconds);
    playback->Interruptible = false;
    transitions_[person.Id] = {targetSuitSpec, person.PresentationCharacter, std::move(target), person.AnimationPlayback, playback};
    person.AnimationPlayback = playback;
    person.NativeOutfitTransitionActive = true;
}

void SimAppearanceTransitionService::Reset(SimulationWorld* world) {
    if (world != nullptr) {
        for (XPerson* person : People(*world)) {
            if (const auto active = transitions_.find(person->Id); active != transitions_.end()) {
                Cancel(*person, active->second);
                transitions_.erase(active);
            }
        }
    }
    desiredSuits_.clear();
    appliedSuits_.clear();
    transitions_.clear();
    worldForTick_ = nullptr;
}

void SimAppearanceTransitionService::ApplyPresentation(XPerson& person, std::optional<Character> presentation,
                                                       const std::optional<std::string>& suitSpec) {
    person.PresentationCharacter = std::move(presentation);
    if (!suitSpec) appliedSuits_.erase(person.Id);
    else appliedSuits_[person.Id] = *suitSpec;
}

void SimAppearanceTransitionService::RestorePreviousPlayback(XPerson& person, const Transition& transition) {
    if (transition.PreviousPlayback) transition.PreviousPlayback->Tick(/*deliverAnimationEvents=*/false, person.AnimatorMilliseconds);
    person.AnimationPlayback = transition.PreviousPlayback;
}

void SimAppearanceTransitionService::Cancel(XPerson& person, const Transition& transition) {
    person.PresentationCharacter = transition.PreviousPresentation;
    if (!transition.PreviousPresentation) appliedSuits_.erase(person.Id);
    if (person.AnimationPlayback == transition.ChangePlayback) RestorePreviousPlayback(person, transition);
    person.NativeOutfitTransitionActive = false;
    transition.ChangePlayback->EventQueue.clear();
}

}  // namespace SimsSimulation
