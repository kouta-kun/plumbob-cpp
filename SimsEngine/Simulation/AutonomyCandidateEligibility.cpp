#include "SimsEngine/Simulation/AutonomyCandidateEligibility.hpp"

#include <algorithm>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Formats/InteractionTable.hpp"

namespace SimsEngine::Simulation {

bool AutonomyCandidateEligibility::IsEligible(XObject* item, XObject* root,
                                              const Formats::InteractionTable* interactions) {
    if (!item) throw Base::ArgumentNullException("item");
    if (!root) throw Base::ArgumentNullException("root");
    if (item != root || !interactions) return false;

    return std::ranges::any_of(interactions->Interactions(), [](const auto& interaction) {
        return interaction.AutonomyThreshold < 100 && (interaction.Flags & 0x80) == 0;
    });
}

}  // namespace SimsEngine::Simulation
