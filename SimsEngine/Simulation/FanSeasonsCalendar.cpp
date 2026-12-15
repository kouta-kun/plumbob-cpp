#include "SimsEngine/Simulation/FanSeasonsCalendar.hpp"

#include <algorithm>

#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"

namespace SimsEngine::Simulation {

namespace {

std::string Name(FanSeason season) {
    switch (season) {
        case FanSeason::Summer: return "Summer";
        case FanSeason::Autumn: return "Autumn";
        case FanSeason::Winter: return "Winter";
        case FanSeason::Spring: return "Spring";
    }
    return std::to_string(static_cast<int>(season));
}

std::string In(int days) {
    return days == 0 ? "today" : days == 1 ? "tomorrow" : "in " + std::to_string(days) + " days";
}

}  // namespace

std::string FanSeasonsCalendar::Describe() const {
    std::string text = SeasonsOff ? std::string("It is always summer here.")
                                  : Name(Season) + ", day " + std::to_string(DayInSeason) + " of " +
                                        std::to_string(SeasonLength);
    const auto line = [&text](const std::string& next) { text += "\n" + next; };
    if (!SeasonsOff && DaysToHalloween >= 0)
        line("Halloween " + In(DaysToHalloween));
    else if (!SeasonsOff && DaysToWinterLights >= 0)
        line("Winter Lights " + In(DaysToWinterLights));
    if (HolidaysOff) {
        line("No weekend holidays.");
    } else if (Controller) {
        line(DaysToHoliday < 0 ? std::string("No more days off this season.")
                               : ((DaysToHoliday == 0 ? HolidayForced : NextHolidayForced) ? "Holiday " : "Weekend ") +
                                     In(DaysToHoliday));
    }
    if (!SeasonsOff && !Forced) line(Name(NextSeason) + " begins " + In(DaysToNextSeason));
    return text;
}

FanSeasonsCalendar FanSeasonsCalendar::Read(SimulationWorld& world, const FanSeasonsOptions& options) {
    XObject* controller = nullptr;
    for (auto* item : world.WalkOrder) {
        if (!item->TypeRecord || item->TypeRecord->Key != static_cast<int>(FanSeasons::ControllerGuid) ||
            item->Attributes.size() < 44)
            continue;
        if (!controller || item->Id < controller->Id) controller = item;
    }
    const int daysRunning = world[SimulationGlobal::DaysRunning];
    int day = daysRunning, length = options.SeasonLength, forced = -1, forceDay = 0, forceSpan = 1, halloweenDay = 0;
    if (controller) {
        const auto& a = controller->Attributes;
        day += a[41];
        length = a[3];
        forceDay = a[43];
        if (a.size() > 49) forceSpan = a[49];
        if (a.size() > 54) halloweenDay = a[54];
        if ((a[0] >= 0 && a[0] < 4) || a[0] >= RotationBase) {
            forced = a[0];
        } else if (a[31] >= 0) {
            if (a[8] > 0) {
                day = a[6] + std::max(0, daysRunning - a[7]);
                length = a[8];
                forced = a[9];
            } else {
                forced = a[31];
            }
        }
    }
    if (!options.Seasons) forced = static_cast<int>(FanSeason::Summer);
    if (!options.Holidays) forceDay = 0;
    length = std::max(1, length);
    day = std::max(1, day);
    const int dayInSeason = (day - 1) % length + 1;
    const int season = SeasonOf(day, length, forced);
    const bool hasController = controller != nullptr;
    const bool holiday = hasController && options.Holidays && IsHoliday(day, length, forceDay, forceSpan);
    int toHoliday = -1;
    if (hasController && options.Holidays)
        for (int i = 0; dayInSeason + i <= length; i++)
            if (IsHoliday(day + i, length, forceDay, forceSpan)) {
                toHoliday = i;
                break;
            }
    int toHalloween = -1, toWinterLights = -1;
    if (hasController && options.Seasons) {
        for (int i = 0; i <= length - dayInSeason; i++)
            if (IsHalloween(day + i, length, forced, halloweenDay)) {
                toHalloween = i;
                break;
            }
        if (season == static_cast<int>(FanSeason::Winter) && options.Holidays) {
            toWinterLights = toHoliday;
        } else if (season == static_cast<int>(FanSeason::Winter)) {
            for (int i = 0; dayInSeason + i <= length; i++)
                if (IsWeekend(day + i, length)) {
                    toWinterLights = i;
                    break;
                }
        }
    }
    int toNext = length - dayInSeason + 1;
    int next = (season + 1) % 4;
    if (forced >= RotationBase)
        for (int j = 0; j < 6; j++) {
            const int candidate = SeasonOf(day + toNext + j * length, length, forced);
            if (candidate == season) continue;
            next = candidate;
            toNext += j * length;
            break;
        }
    FanSeasonsCalendar calendar;
    calendar.Season = static_cast<FanSeason>(season);
    calendar.DayInSeason = dayInSeason;
    calendar.SeasonLength = length;
    calendar.Forced = RotationKind(forced) == 1;
    calendar.Controller = hasController;
    calendar.SeasonsOff = !options.Seasons;
    calendar.HolidaysOff = !options.Holidays;
    calendar.HolidayForced = holiday && !IsWeekend(day, length);
    calendar.DaysToHoliday = toHoliday;
    calendar.NextHolidayForced = toHoliday > 0 && !IsWeekend(day + toHoliday, length);
    calendar.DaysToHalloween = toHalloween;
    calendar.DaysToWinterLights = toWinterLights;
    calendar.NextSeason = static_cast<FanSeason>(next);
    calendar.DaysToNextSeason = toNext;
    return calendar;
}

bool FanSeasonsCalendar::IsWeekend(int day, int length) {
    const int weekday = (day - 1) % length % Week + 1;
    return weekday == 6 || weekday == 7;
}

bool FanSeasonsCalendar::IsHoliday(int day, int length, int forceDay, int forceSpan) {
    return IsWeekend(day, length) || (forceDay > 0 && day >= forceDay && day < forceDay + std::max(1, forceSpan));
}

int FanSeasonsCalendar::RotationSlot(int rotation, int index) {
    int slots = rotation % RotationBase;
    while (index-- > 0) slots /= 4;
    return slots % 4;
}

int FanSeasonsCalendar::RotationKind(int forced) {
    if (forced >= 0 && forced < 4) return 1;
    if (forced < RotationBase) return 0;
    for (int i = 1; i < forced / RotationBase; i++)
        if (RotationSlot(forced, i) != RotationSlot(forced, 0)) return 2;
    return 1;
}

int FanSeasonsCalendar::SeasonOf(int day, int length, int forced) {
    if (forced >= 0 && forced < 4) return forced;
    const int block = std::max(0, day - 1) / length;
    return forced >= RotationBase ? RotationSlot(forced, block % std::max(1, forced / RotationBase)) : block % 4;
}

bool FanSeasonsCalendar::IsHalloween(int day, int length, int forced, int halloweenDay) {
    bool lastAutumnDay = SeasonOf(day, length, forced) == static_cast<int>(FanSeason::Autumn) &&
                         (day - 1) % length == length - 1;
    if (lastAutumnDay) {
        const int kind = RotationKind(forced);
        if (kind == 1)
            lastAutumnDay = (day - 1) / length % 4 == 1;
        else if (kind == 2)
            lastAutumnDay = SeasonOf(day + 1, length, forced) != static_cast<int>(FanSeason::Autumn);
    }
    return lastAutumnDay || (halloweenDay > 0 && day == halloweenDay);
}

}  // namespace SimsEngine::Simulation
