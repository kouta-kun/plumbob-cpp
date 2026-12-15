#include "SimsEngine/Simulation/InteractionTestEvaluator.hpp"

#include <algorithm>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/InteractionTable.hpp"
#include "SimsEngine/Simulation/FindBestInteractionPrimitive.hpp"
#include "SimsEngine/Simulation/InteractionMenus.hpp"
#include "SimsEngine/Simulation/Names.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/TreeRunner.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"

namespace SimsEngine::Simulation {

namespace {

std::string Name(TreeRunError error) {
    switch (error) {
        case TreeRunError::TreeNotEntered: return "TreeNotEntered";
        case TreeRunError::ReturnFromLastFrame: return "ReturnFromLastFrame";
        case TreeRunError::BadTarget: return "BadTarget";
        case TreeRunError::StepLimit: return "StepLimit";
        case TreeRunError::TreeOrInstructionMissing: return "TreeOrInstructionMissing";
        case TreeRunError::NestedRunSuspended: return "NestedRunSuspended";
    }
    return std::to_string(static_cast<int>(error));
}

}  // namespace

void InteractionTestEvaluator::Evaluate(SimulationWorld& world, XPerson* person,
                                        const std::vector<std::shared_ptr<ActionQueueSlot>>& actions, bool autonomy) {
    struct Restore {
        XPerson* Person;
        std::vector<std::int16_t> Temporaries;
        ~Restore() { std::ranges::copy(Temporaries, Person->Temporaries.begin()); }
    } restore{person, person->Temporaries};

    for (const auto& action : actions) {
        auto* menu = world.InteractionMenu;
        const auto previousCount = menu ? menu->Choices.size() : std::size_t{0};
        if (menu) menu->Current = action;
        EvaluateOne(world, person, *action, autonomy);
        if (menu && menu->Choices.size() == previousCount && (action->Flags & (Passed | Hidden)) == Passed)
            menu->AddBase(action);
    }
}

void InteractionTestEvaluator::EvaluateOne(SimulationWorld& world, XPerson* person, ActionQueueSlot& action,
                                           bool autonomy) {
    action.Flags = (action.Flags & ~Passed) | Evaluated;
    auto* target = action.Owner;
    const auto table = world.EffectiveInteractions(target);
    const Formats::Interaction* interaction = nullptr;
    if (table) {
        for (const auto& entry : table->Interactions()) {
            if (entry.TtaIndex != action.RawDword10) continue;
            interaction = &entry;
            break;
        }
    }
    if (!target || !interaction) return;
    (*person)[ObjectData::HideInteraction] = 0;
    bool eligible = ((*target)[ObjectData::Flags] & 0x200) == 0 &&
                    (!autonomy || (*target)[ObjectData::LockoutCount] < 1);
    const int personStateClass = world.StateClass(world.EffectiveStateValue(person));
    if (eligible && (interaction->Flags & 1) == 0 && person->SelectionWord5CC() != 0 &&
        (personStateClass == 1 || (interaction->Flags & 0x20) == 0)) {
        eligible = false;
        const auto category = (*target)[ObjectData::Category];
        if (category == 4 || category == 7) eligible = world.HasVisitorInventoryEntry(person);
    }
    const auto age = (*person)[PersonData::PersonAge];
    const auto gender = (*person)[PersonData::Gender];
    if (age != 0 && age < 18)
        eligible = eligible && (interaction->Flags & 0x10) == 0;
    else if ((gender & 2) != 0)
        eligible = eligible && (interaction->Flags & 0x400) != 0;
    else if ((gender & 4) != 0)
        eligible = eligible && (interaction->Flags & 0x200) != 0;
    else
        eligible = eligible && (interaction->Flags & 0x40) == 0;
    if (autonomy && personStateClass == 1 && person->SelectionWord5CC() != 0 && (gender & 6) != 0 &&
        (*person)[PersonData::GreetStatus] == 0 && (*target)[ObjectData::Room] != 0)
        eligible = false;

    bool passed = false;
    if (eligible) {
        auto checkTreeAds = std::make_shared<std::vector<std::int16_t>>(48);
        auto& ads = *checkTreeAds;
        for (std::size_t index = 0; index < std::min<std::size_t>(interaction->Motives.size(), 16); index++) {
            const auto& motive = interaction->Motives[index];
            ads[index * 3] = motive.Personality;
            ads[index * 3 + 1] = motive.Minimum;
            ads[index * 3 + 2] = motive.Delta;
        }
        if (interaction->GuardTree == 0) {
            passed = true;
        } else {
            const std::int16_t parameters[4] = {
                static_cast<std::int16_t>(autonomy ? 1 : 0),
                static_cast<std::int16_t>(action.RecordKind == 1 ? 1 : 0),
                action.RecordKind == 1 && action.Parameters.size() > 2 ? action.Parameters[2] : std::int16_t{0},
                0,
            };
            const auto scope = target->TypeRecord ? target->TypeRecord->BehaviorScope : nullptr;
            if (!scope)
                throw Base::InvalidOperationException("Object " + std::to_string(target->Id) +
                                                      ": native interaction check has no behavior scope.");
            const auto where = [&] {
                const auto* behaviorScope = dynamic_cast<const Content::BehaviorScope*>(scope.get());
                const std::string source =
                    behaviorScope ? behaviorScope->Private->Source() : std::string("ITreeTable");
                return "interaction guard BHAV " + std::to_string(interaction->GuardTree) + " for object " +
                       std::to_string(target->Id) + ", type " + std::to_string(target->TypeRecord->Key) +
                       ", scope " + source;
            };
            const auto record = [&](SimulationError error, const std::string& detail) {
                world.InteractionGuardErrors.push_back(
                    {person->Id, target->Id, interaction->TtaIndex, interaction->GuardTree, error, detail});
            };
            struct Restore {
                SimulationWorld& World;
                bool CheckState;
                std::shared_ptr<std::vector<std::int16_t>> CheckTreeAds;
                ~Restore() {
                    World.EvaluatingInteractionTest = CheckState;
                    World.CheckTreeAds = CheckTreeAds;
                }
            } restore{world, world.EvaluatingInteractionTest, world.CheckTreeAds};
            world.EvaluatingInteractionTest = true;
            world.CheckTreeAds = checkTreeAds;
            const std::string entry = ", TTAB entry " + std::to_string(interaction->TtaIndex);
            try {
                passed = TreeRunner::RunWithParameters(world, person, scope,
                                                       static_cast<std::int16_t>(interaction->GuardTree),
                                                       target->StackObjectKey(), parameters);
            } catch (const SimulationException& error) {
                record(error.Error(), where() + entry + "; " +
                                          world.CurrentExecutionLocation().value_or("no current instruction") + ": " +
                                          error.what());
                passed = false;
            } catch (const TreeRunException& error) {
                if (error.Error() == TreeRunError::NestedRunSuspended)
                    throw TreeRunException(error.Error(), where() + entry + ": " + error.what());
                record(static_cast<SimulationError>(static_cast<std::int16_t>(error.Error())),
                       where() + entry + "; " +
                           world.CurrentExecutionLocation().value_or("no current instruction") +
                           ": InteractionGuardError:" + Name(error.Error()) + ":" + error.what());
                passed = false;
            }
        }

        // When target and actor are in different rooms, sets motive 13 (Room) delta to negative minimum
        // so the score evaluates to zero.
        if ((*target)[ObjectData::Room] != (*person)[ObjectData::Room])
            ads[13 * 3 + 2] = static_cast<std::int16_t>(-ads[13 * 3 + 1]);

        std::vector<MotiveAdvertisement> evaluatedAds;
        evaluatedAds.reserve(16);
        for (std::size_t index = 0; index < 16; index++)
            evaluatedAds.push_back({ads[index * 3], ads[index * 3 + 1], ads[index * 3 + 2]});
        action.EvaluatedAdvertisements = std::move(evaluatedAds);
    }
    action.Flags = (action.Flags & ~(Passed | Hidden)) | (passed ? Passed : 0) |
                   ((*person)[ObjectData::HideInteraction] != 0 ? Hidden : 0);
}

}  // namespace SimsEngine::Simulation
