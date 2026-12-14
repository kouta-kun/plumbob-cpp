#pragma once

#include <cstdint>

namespace SimsEngine::Simulation {

struct SimulationDate {
    std::int16_t Year = 0;
    std::int16_t Month = 0;
    std::int16_t Day = 0;
    static SimulationDate Initial() { return {1997, 6, 15}; }
    friend bool operator==(const SimulationDate&, const SimulationDate&) = default;
};

struct ClockTickResult {
    bool MinuteChanged = false;
    bool HourChanged = false;
    bool DayChanged = false;
    friend bool operator==(const ClockTickResult&, const ClockTickResult&) = default;
};

class SimulationClock {
public:
    int Ticks = 0;
    int Day = 0;
    int Hour = 0;
    int Minute = 0;
    int Second = 0;
    int TimeOfDay() const;
    void Restore(int hour, int minute, int second);
    void RestoreProgress(int ticks, int day);
    ClockTickResult Tick(bool advanceGameTime);
    ClockTickResult Tick(bool advanceGameTime, bool simulationTickCompleted);
};

}  // namespace SimsEngine::Simulation
