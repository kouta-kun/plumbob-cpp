#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class MakeNewCharacterPrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static constexpr int PetBreedDialogIndex = 0x100;
    static std::int16_t CreateNeighborFromTemplate(const TreeContext& context, SimulationWorld& world,
                                                   const std::shared_ptr<Content::ObjectRegistry>& registry,
                                                   XObject* me, StackFrame& frame, int mode, std::int16_t colorLocal,
                                                   std::int16_t age, std::int16_t gender);
    static XObject* CreateFromTemplate(SimulationWorld& world, int mode);
    static void CheckLocal(StackFrame& frame, std::uint8_t index);
};

}  // namespace SimsEngine::Simulation
