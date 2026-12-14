#pragma once

#include "SimsEngine/Simulation/FanSeasons.hpp"

namespace SimsEngine::Simulation {

struct FanSeasonsCalendar {
    FanSeason Season{};
    int DayInSeason = 0;
    int SeasonLength = 0;
    bool Forced = false;
    bool Controller = false;
    bool SeasonsOff = false;
    bool HolidaysOff = false;
    bool HolidayForced = false;
    int DaysToHoliday = 0;
    bool NextHolidayForced = false;
    int DaysToHalloween = 0;
    int DaysToWinterLights = 0;
    FanSeason NextSeason{};
    int DaysToNextSeason = 0;

    std::string Describe() const;
    static FanSeasonsCalendar Read(SimulationWorld& world, const FanSeasonsOptions& options);
    friend bool operator==(const FanSeasonsCalendar&, const FanSeasonsCalendar&) = default;

private:
    static constexpr int RotationBase = 4096;
    static constexpr int Week = 7;
    static bool IsWeekend(int day, int length);
    static bool IsHoliday(int day, int length, int forceDay, int forceSpan);
    static int RotationSlot(int rotation, int index);
    static int RotationKind(int forced);
    static int SeasonOf(int day, int length, int forced);
    static bool IsHalloween(int day, int length, int forced, int halloweenDay);
};

}  // namespace SimsEngine::Simulation
