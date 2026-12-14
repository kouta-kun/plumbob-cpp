#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class ChangeActionStringPrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static std::string ExpandActionText(const std::string& text, const TreeContext& context);
    static std::string ExpandPrintfSpecifiers(const std::string& formatted, const TreeContext& context);
};

}  // namespace SimsEngine::Simulation
