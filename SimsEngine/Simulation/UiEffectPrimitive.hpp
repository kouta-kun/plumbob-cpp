#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

enum class TutorialFlashKind {
    ImageButton,
    PersonButton,
    RelationshipButton,
};

class UiEffectPrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static std::int16_t Id(const TreeContext& context, Base::ByteSpan operand);
};

}  // namespace SimsEngine::Simulation
