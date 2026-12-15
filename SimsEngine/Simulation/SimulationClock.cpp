#include "SimsEngine/Simulation/SimulationClock.hpp"

#include <algorithm>

namespace SimsEngine::Simulation {

int SimulationClock::TimeOfDay() const { return Hour < 6 ? 2 : Hour == 6 ? 3 : Hour < 18 ? 0 : Hour == 18 ? 1 : 2; }

void SimulationClock::Restore(int hour, int minute, int second) {
    Hour = std::clamp(hour, 0, 23);
    Minute = std::clamp(minute, 0, 59);
    Second = std::clamp(second, 0, 59);
}

void SimulationClock::RestoreProgress(int ticks, int day) {
    Ticks = std::max(0, ticks);
    Day = std::max(0, day);
}

ClockTickResult SimulationClock::Tick(bool advanceGameTime) { return Tick(advanceGameTime, advanceGameTime); }

ClockTickResult SimulationClock::Tick(bool advanceGameTime, bool simulationTickCompleted) {
    if (simulationTickCompleted) Ticks++;
    if (!advanceGameTime) return {};
    Second += 2;
    if (Second <= 59) return {};

    Minute++;
    Second -= 60;
    if (Minute <= 59) return {true, false, false};

    Hour++;
    Minute -= 60;
    if (Hour <= 23) return {true, true, false};

    Day++;
    Hour -= 24;
    return {true, true, true};
}

}  // namespace SimsEngine::Simulation
