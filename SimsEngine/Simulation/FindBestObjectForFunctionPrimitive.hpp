#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class FindBestObjectForFunctionPrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static constexpr int FlagOutside = 1;
    static constexpr int FlagOutsideSkip = 2;
    static constexpr int FlagSameRoom = 4;
    static constexpr int FlagOwner = 8;
    static constexpr int SitSelector = 8;
    static constexpr int ClassSelector = 15;
    static constexpr int OutsideSelector = 11;
    static constexpr int SitFunction = 0x1a;
    static constexpr int ClassSearchValue = 4;
    static constexpr int ClassScore = 50;
    static constexpr int NoRoom = -5;
    static constexpr int PersonFieldAt60E = 65;
    static constexpr std::int16_t NoData = -1;
    static constexpr double ScoreFactor = 3.0;
    static constexpr double MinimumScore = 1.0;
    struct FieldFunction {
        std::int16_t Field = 0;
        std::int16_t Function = 0;
    };
    static std::optional<FieldFunction> Criterion(XObject* me, std::int16_t selector);
    static bool PassesRooms(SimulationWorld& world, XObject* candidate, std::uint8_t flags, std::int16_t matchRoom);
    static bool RoomExists(SimulationWorld& world, std::int16_t room);
    static bool RunCheck(const TreeContext& context, XObject* candidate, std::int16_t check);
    static double Score(XObject* me, XObject* candidate, std::int16_t points, std::int16_t selector);
};

}  // namespace SimsEngine::Simulation
