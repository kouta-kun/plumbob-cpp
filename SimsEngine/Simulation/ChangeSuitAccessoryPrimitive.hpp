#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class ChangeSuitAccessoryPrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static constexpr std::uint8_t RandomVariantMode = 1;
    static constexpr std::uint32_t VariantCount = 10;
    static constexpr int MaximumChildAge = 0x11;
    static std::string NormalizeAppearance(const std::string& name);
    static PrimitiveResult ChooseVariant(const TreeContext& context, std::uint8_t index, std::uint8_t flags);
    static std::int16_t DrawDifferentVariant(SimulationWorld& world, std::int16_t previous);
    static XPerson* Person(const TreeContext& context);
};

}  // namespace SimsEngine::Simulation
