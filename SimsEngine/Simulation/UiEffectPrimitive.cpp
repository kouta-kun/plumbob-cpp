#include "SimsEngine/Simulation/UiEffectPrimitive.hpp"

#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult UiEffectPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    ISimulationHost* host = context.World->Host;
    const auto flash = host == nullptr ? context.World->TutorialFlash : nullptr;
    const bool flag = (operand[4] & 1) != 0;
    switch (operand[0]) {
        case 0: {
            std::int16_t id = Id(context, operand);
            if (host != nullptr) host->SetObjectUiEffect(id, flag);
            if (flash) flash(TutorialFlashKind::ImageButton, id, flag);
            id = Id(context, operand);
            if (host != nullptr) host->ShowObjectUiEffect(id, flag);
            if (flash) flash(TutorialFlashKind::PersonButton, id, flag);
            break;
        }
        case 1: {
            const std::int16_t id = Id(context, operand);
            if (host != nullptr) host->ShowObjectUiEffect(id, flag);
            if (flash) flash(TutorialFlashKind::PersonButton, id, flag);
            break;
        }
        case 2: {
            const std::int16_t id = Id(context, operand);
            if (host != nullptr) host->ShowEntryUiEffect(id, flag);
            if (flash) flash(TutorialFlashKind::RelationshipButton, id, flag);
            break;
        }
    }
    return PrimitiveResult::True;
}

std::int16_t UiEffectPrimitive::Id(const TreeContext& context, Base::ByteSpan operand) {
    return Variables::Get(context, static_cast<DataOwner>(operand[1]),
                          static_cast<std::int16_t>(operand[2] | operand[3] << 8));
}

}  // namespace SimsEngine::Simulation
