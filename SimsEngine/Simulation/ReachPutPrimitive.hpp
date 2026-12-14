#pragma once

#include "SimsEngine/Simulation/ReachOps.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class ReachPutPrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static constexpr std::int16_t ModeGrab = 0;
    static constexpr std::int16_t ModePut = 1;
    static constexpr std::int16_t ModeNeither = 2;
    static constexpr int PhaseStart = 0;
    static constexpr int PhaseReaching = 1;
    static constexpr int PhaseActed = 2;
    static constexpr int PhaseRefused = 3;
    static constexpr float NeitherScale = -1.0f;
    static constexpr float PositionScale = 3.0f;
    struct ReachTarget {
        XObject* Target = nullptr;
        XObject* Held = nullptr;
        int Value = 0;
        float Scale = 0;
    };
    static PrimitiveResult Start(const TreeContext& context, XPerson* me, IReachOps& host, Base::ByteSpan operand);
    static PrimitiveResult Reaching(const TreeContext& context, XPerson* me, IReachOps& host, Base::ByteSpan operand);
    static PrimitiveResult Finish(XPerson* me, IReachOps& host, bool answer);
    static std::optional<ReachTarget> Resolve(const TreeContext& context, Base::ByteSpan operand);
    static void RunNamedTree(const TreeContext& context, XObject* target, const std::string& name);
    static std::unique_ptr<IReachOps> Surface(const TreeContext& context);
    static std::int16_t Mode(Base::ByteSpan operand);
    static std::int16_t Flag(Base::ByteSpan operand);
    static XPerson* Person(const TreeContext& context);
};

}  // namespace SimsEngine::Simulation
