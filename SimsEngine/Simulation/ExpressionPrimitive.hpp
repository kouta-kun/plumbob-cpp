#pragma once

#include "SimsEngine/Simulation/Names.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

class ExpressionPrimitive {
public:
    static bool Execute(const TreeContext& context, Base::ByteSpan operand);
    static bool Execute(const TreeContext& context, DataOwner lhsOwner, std::int16_t lhsData, ExpressionOperator op, DataOwner rhsOwner,
                        std::int16_t rhsData);

private:
    static const std::array<bool, 21> Writes;
    static constexpr float MotiveMinimum = -100.0f;
    static constexpr float MotiveMaximum = 100.0f;
    static Variable ShortOnly(Variable variable);
    static void Arithmetic(Variable lhs, std::int16_t rhs, const std::function<int(int, int)>& onShort,
                           const std::function<float(float, float)>& onFloat);
    static int Flag(std::int16_t rhs);
    static std::int16_t Step(Variable lhs, int by);
    static bool TryResolveBasementStairSide(const TreeContext& context, bool& onUpperLevel);
    static bool TryResolveStairUpperRoomThreshold(const TreeContext& context, std::int16_t& threshold);
};

}  // namespace SimsEngine::Simulation
