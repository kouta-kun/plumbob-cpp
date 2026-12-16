#pragma once

// SimAppearanceTransitionService.cs: overrides a Sim's body suit, spinning through the change animation.
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>

#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsSimulation/AvatarSceneGeometry.hpp"

namespace SimsSimulation {

class SimAppearanceTransitionService {
public:
    SimAppearanceTransitionService(const std::string& gameRoot, const SimsEngine::Content::ObjectRegistry* registry)
        : geometry_(AvatarSceneGeometry::For(gameRoot, registry)) {}

    bool HasOverride(const SimsEngine::Simulation::XPerson& person) const { return person.PresentationCharacter.has_value(); }
    std::optional<std::string> ResolveCategorySuit(SimsEngine::Simulation::XPerson* person, char categoryPrefix, int bodyStringIndex) {
        return geometry_->ResolveSimCategorySuit(person, categoryPrefix, bodyStringIndex);
    }
    void SetAppearanceOverride(std::int16_t simId, const std::optional<std::string>& bodySuitSpec, bool animateSpin = true);
    void Tick(SimsEngine::Simulation::SimulationWorld& world);
    void Reset(SimsEngine::Simulation::SimulationWorld* world);

private:
    using Character = SimsEngine::Formats::PersonCharacter;
    using Playback = std::shared_ptr<SimsEngine::Simulation::AvatarAnimationPlayback>;
    struct Transition {
        std::optional<std::string> TargetSuitSpec;
        std::optional<Character> PreviousPresentation;
        std::optional<Character> TargetPresentation;
        Playback PreviousPlayback;
        Playback ChangePlayback;
        bool OutfitApplied = false;
    };
    struct Desired {
        std::optional<std::string> SuitSpec;
        bool Animate = true;
    };

    static std::optional<Character> BuildPresentation(const Character& baseline, const std::optional<std::string>& suitSpec);
    void Start(SimsEngine::Simulation::XPerson& person, const std::optional<std::string>& targetSuitSpec);
    void ApplyPresentation(SimsEngine::Simulation::XPerson& person, std::optional<Character> presentation,
                           const std::optional<std::string>& suitSpec);
    static void RestorePreviousPlayback(SimsEngine::Simulation::XPerson& person, const Transition& transition);
    void Cancel(SimsEngine::Simulation::XPerson& person, const Transition& transition);

    std::map<std::int16_t, Desired> desiredSuits_;
    std::map<std::int16_t, std::string> appliedSuits_;
    std::map<std::int16_t, Transition> transitions_;
    std::shared_ptr<AvatarSceneGeometry> geometry_;
    SimsEngine::Simulation::SimulationWorld* worldForTick_ = nullptr;
};

}  // namespace SimsSimulation
