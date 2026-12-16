#pragma once

// SimOutfits.cs: the choices and previews of the wardrobe and pet-choice dialogs.
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "Base/Json.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsSimulation/AvatarSceneGeometry.hpp"

namespace SimsSimulation {

class SimOutfits {
public:
    struct Choice {
        std::string Appearance;
        std::string BodyTexture;
        std::string HandTexture;
        int Value = -1;
    };
    struct Context {
        SimsEngine::Simulation::XPerson* Subject = nullptr;
        bool Pet = false;
        std::int16_t OutfitType = 0;
        std::string SimType;
        std::string Skin;
    };

    SimOutfits(const std::string& game, std::shared_ptr<SimsEngine::Content::ObjectRegistry> registry, std::uint8_t language);

    Context Find(SimsEngine::Simulation::SimulationWorld& world,
                 const SimsEngine::Simulation::SimulationDialogRecord* dialog = nullptr) const;
    std::vector<Choice> Choices(const Context& context) const;
    int StartIndex(const Context& context, const std::vector<Choice>& choices) const;
    // Returns what HouseholdAppearancePreview::Write returns.
    Base::Json Preview(const std::string& session, const Context& context, int index);

private:
    static bool IsFanType(const Context& context);
    std::vector<Choice> FanChoices(const Context& context) const;
    Base::Json FanPreview(const std::string& session, const Context& context, const Choice& choice);
    std::vector<std::string> BodyStrings(SimsEngine::Simulation::XPerson* person) const;

    std::string game_;
    std::shared_ptr<SimsEngine::Content::ObjectRegistry> registry_;
    std::uint8_t language_;
    std::shared_ptr<AvatarSceneGeometry> geometry_;
};

}  // namespace SimsSimulation
