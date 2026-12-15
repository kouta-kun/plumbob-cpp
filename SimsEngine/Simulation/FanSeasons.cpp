#include "SimsEngine/Simulation/FanSeasons.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "Base/Text.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Simulation/FanRainwear.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"
#include "SimsEngine/World/RoomMap.hpp"

namespace SimsEngine::Simulation {

const FanSeasonsOptions& FanSeasonsOptions::Default() {
    static const FanSeasonsOptions options;
    return options;
}

FanSeasonsOptions& FanSeasonsOptions::Current() {
    static FanSeasonsOptions options = Default();
    return options;
}

int FanSeasonsOptions::SnapSeasonLength(int days) { return std::clamp((days + 3) / 7 * 7, 7, 42); }

FanSeasons::FanSeasons(const FanSeasonsOptions& options, int rainwearArt, bool vacation,
                       std::function<bool(XPerson*)> hasRaincoat)
    : Options(options), rainwearArt_(rainwearArt), vacation_(vacation), hasRaincoat_(std::move(hasRaincoat)) {}

bool FanSeasons::IsInstalled(const Content::ObjectRegistry* registry) {
    return registry && std::ranges::any_of(registry->Entries(), [](const auto& entry) {
        return entry->Guid() == ControllerGuid;
    });
}

Base::Bytes FanSeasons::LevelSnowDrift(Base::ByteSpan depth, Base::ByteSpan alpha, int width, int height, float zoom) {
    constexpr float DepthPerRow = 97.97959f / 32.0f;
    Base::Bytes level(depth.begin(), depth.end());
    if (static_cast<std::int64_t>(depth.size()) != static_cast<std::int64_t>(width) * height ||
        alpha.size() != depth.size())
        return level;
    const float perRow = DepthPerRow / zoom;
    float crest = std::numeric_limits<float>::max();
    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++)
            if (alpha[y * width + x] >= 128) crest = std::min(crest, depth[y * width + x] + y * perRow);
    if (crest == std::numeric_limits<float>::max()) return level;
    for (int y = 0; y < height; y++) {
        const auto row = static_cast<std::uint8_t>(std::clamp(std::nearbyint(crest - y * perRow), 0.0f, 254.0f));
        for (int x = 0; x < width; x++)
            if (alpha[y * width + x] >= 8) level[y * width + x] = row;
    }
    return level;
}

bool FanSeasons::IsSeasonalHouse(int house) {
    return !(house >= 28 && house <= 29) && !(house >= 40 && house <= 48) && house < 90;
}

int FanSeasons::RainwearArtFor(const std::vector<std::string>& suitNames) {
    int art = 0;
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c; };
    for (const auto& name : suitNames) {
        if (name.size() < 16 || !Base::EqualsOrdinalIgnoreCase(std::string_view(name).substr(0, 12), "seasons-rain"))
            continue;
        if (name[12] < '1' || name[12] > '4' || name[13] != '-') continue;
        const char gender = lower(name[14]);
        const char ageLetter = lower(name[15]);
        const int age = ageLetter == 'a' ? 0 : ageLetter == 'c' ? 2 : -1;
        if (age < 0) continue;
        if (gender == 'm' || gender == 'u') art |= 1 << age;
        if (gender == 'f' || gender == 'u') art |= 2 << age;
    }
    return art;
}

FanSeasonsState FanSeasons::State(SimulationWorld& world) const {
    const int house = world[SimulationGlobal::CurrentHouse];
    const bool follows = house > 0 && IsSeasonalHouse(house);
    float intensity = 0;
    const auto weather = PublishedWeather(world, intensity);
    return {follows ? Season(world) : FanSeason::Summer,
            weather,
            intensity,
            IsSnowIsland(house) ? 1.0f : snow_,
            leaf_,
            follows};
}

bool FanSeasons::ControllerActive(SimulationWorld& world) const {
    const int beat = world.Globals.at(HeartbeatGlobal);
    if (beat <= 0 || beat > 1440) return false;
    const int now = world[SimulationGlobal::Hour] * 60 + world[SimulationGlobal::Minute] + 1;
    return (now - beat + 1440) % 1440 <= HeartbeatMinutes;
}

FanSeason FanSeasons::Season(SimulationWorld& world) const {
    if (!Options.Seasons) return FanSeason::Summer;
    if (ControllerActive(world)) {
        const int season = world.Globals.at(SeasonGlobal);
        return season >= 0 && season < 4 ? static_cast<FanSeason>(season) : FanSeason::Summer;
    }
    const int day = std::max(1, static_cast<int>(world[SimulationGlobal::DaysRunning]));
    return static_cast<FanSeason>((day - 1) / Options.SeasonLength % 4);
}

void FanSeasons::Update(SimulationWorld& world) {
    float intensity = 0;
    const auto weather = CurrentWeather(world, intensity);
    UpdateGround(world, weather == FanWeather::Snow ? intensity : 0.0f);
    Publish(world, weather, intensity);
}

FanWeather FanSeasons::CurrentWeather(SimulationWorld& world, float& intensity) const {
    intensity = 0.0f;
    if (!Options.Seasons || !ControllerActive(world)) return FanWeather::Clear;
    const int kind = world.Globals.at(WeatherGlobal);
    if (kind < 0 || kind > 3) return FanWeather::Clear;
    if (kind == 0) return FanWeather::Clear;
    intensity = std::clamp(static_cast<int>(world.Globals.at(WeatherIntensityGlobal)), 0, 100) / 100.0f;
    return static_cast<FanWeather>(kind);
}

FanWeather FanSeasons::PublishedWeather(SimulationWorld& world, float& intensity) const {
    const int kind = world.Globals.at(WeatherGlobal);
    intensity = std::clamp(static_cast<int>(world.Globals.at(WeatherIntensityGlobal)), 0, 100) / 100.0f;
    if (!Options.Seasons || kind <= 0 || kind > 3 || intensity <= 0.0f) {
        intensity = 0.0f;
        return FanWeather::Clear;
    }
    return static_cast<FanWeather>(kind);
}

void FanSeasons::UpdateGround(SimulationWorld& world, float snowfall) {
    const int house = world[SimulationGlobal::CurrentHouse];
    const bool seasonal = IsSeasonalHouse(house);
    const auto season = seasonal ? Season(world) : FanSeason::Summer;
    const int now = world[SimulationGlobal::DaysRunning] * 1440 + world[SimulationGlobal::Hour] * 60 +
                    world[SimulationGlobal::Minute];
    const int delta = now - lastMinute_;
    auto& globals = world.Globals;
    if (lastMinute_ < 0 || house != stateHouse_ || delta < 0 || delta > 6 * 60) {
        snow_ = seasonal ? Clamp01(globals.at(SnowCoverGlobal) / 100.0f) : 0.0f;
        leaf_ = seasonal ? Clamp01(globals.at(LeafCoverGlobal) / 100.0f) : 0.0f;
        Winterwear = seasonal && globals.at(WinterwearGlobal) == 1;
        if (!Options.Seasons) {
            snow_ = leaf_ = 0.0f;
            Winterwear = false;
        }
        globals.at(LotLoadedGlobal) = 1;
        if (house != stateHouse_) {
            outfitBefore_.Clear();
            doorOutfit_.Clear();
        }
        stateHouse_ = house;
        lastMinute_ = now;
        return;
    }
    if (!seasonal) {
        snow_ = leaf_ = 0.0f;
        Winterwear = false;
        lastMinute_ = now;
        return;
    }
    if (!Options.Seasons) {
        snow_ = leaf_ = 0.0f;
        Winterwear = false;
        globals.at(SnowSeedGlobal) = 0;
        globals.at(LeafSeedGlobal) = 0;
        lastMinute_ = now;
        return;
    }
    const int snowSeed = globals.at(SnowSeedGlobal);
    const int leafSeed = globals.at(LeafSeedGlobal);
    if (snowSeed > 0) {
        snow_ = Clamp01((snowSeed - 1) / 100.0f);
        Winterwear = snow_ >= WinterwearOnCover;
        globals.at(SnowSeedGlobal) = 0;
    }
    if (leafSeed > 0) {
        leaf_ = Clamp01((leafSeed - 1) / 100.0f);
        globals.at(LeafSeedGlobal) = 0;
    }
    if (delta <= 0) return;
    lastMinute_ = now;
    const float minutes = static_cast<float>(delta);
    if (season == FanSeason::Autumn)
        leaf_ = Approach(leaf_, 1.0f, minutes / 300.0f);
    else if (season != FanSeason::Winter && snow_ < 0.05f)
        leaf_ = Approach(leaf_, 0.0f, minutes / 480.0f);
    if (snowfall > 0.0f)
        snow_ = Approach(snow_, 1.0f, minutes / 180.0f * snowfall);
    else if (!Options.Weather && season == FanSeason::Winter)
        snow_ = Approach(snow_, 1.0f, minutes / 360.0f);
    else if (season != FanSeason::Winter)
        snow_ = Approach(snow_, 0.0f, minutes / (season == FanSeason::Summer ? 720.0f : 1440.0f));
    if (snow_ >= WinterwearOnCover)
        Winterwear = true;
    else if (snow_ <= WinterwearOffCover)
        Winterwear = false;
}

void FanSeasons::Publish(SimulationWorld& world, FanWeather weather, float intensity) {
    const int house = world[SimulationGlobal::CurrentHouse];
    auto& globals = world.Globals;
    const auto word = [](auto value) { return static_cast<std::int16_t>(value); };
    globals.at(SnowCoverGlobal) = IsSnowIsland(house) ? std::int16_t{100} : word(snow_ * 100.0f + 0.5f);
    globals.at(LeafCoverGlobal) = word(leaf_ * 100.0f + 0.5f);
    globals.at(WinterwearGlobal) = word(Winterwear ? 1 : 0);
    Rainwear = !Winterwear && IsSeasonalHouse(house) &&
               (weather == FanWeather::Rain || weather == FanWeather::Storm) && intensity > 0.0f;
    globals.at(RainwearGlobal) = word(Rainwear ? 1 : 0);
    globals.at(RainwearArtGlobal) = word(rainwearArt_);
    globals.at(SeasonLengthGlobal) = word(Options.SeasonLength);
    globals.at(OptionsGlobal) = word(Options.Flags());
    if (ControllerActive(world)) return;
    globals.at(SeasonGlobal) = word(Season(world));
    globals.at(WeatherGlobal) = word(weather);
    globals.at(WeatherIntensityGlobal) = word(intensity * 100.0f + 0.5f);
}

void FanSeasons::PersonRoomChanged(SimulationWorld& world, XPerson* person, std::int16_t oldRoom,
                                   std::int16_t newRoom) {
    if (!IsSeasonalHouse(world[SimulationGlobal::CurrentHouse])) return;
    if ((*person)[PersonData::Gender] >= 2 || ((*person)[PersonData::IsGhost] & 1) != 0 ||
        (*person)[PersonData::PersonType] > 1)
        return;
    if (InWater(person) || IsPoolRoom(world, oldRoom) || IsPoolRoom(world, newRoom)) return;
    const bool wasOut = IsOutsideRoom(world, oldRoom);
    const bool isOut = IsOutsideRoom(world, newRoom);
    if (wasOut == isOut) return;
    const auto outfit = (*person)[PersonData::CurrentOutfit];
    const auto id = person->Id;
    doorOutfit_.Remove(id);
    if (isOut) {
        if (Winterwear && vacation_) {
            if (outfit == 0 || outfit == 2 || outfit == 4 || outfit == 5) {
                outfitBefore_.Set(id, outfit);
                doorOutfit_.Set(id, WinterOutfit);
            }
        } else if (Rainwear && (outfit == 0 || outfit == 4 || outfit == 5) && hasRaincoat_(person)) {
            outfitBefore_.Set(id, outfit);
            doorOutfit_.Set(id, FanRainwear::Outfit);
        }
        return;
    }
    if (outfit != WinterOutfit && outfit != FanRainwear::Outfit) {
        outfitBefore_.Remove(id);
        return;
    }
    const auto* before = outfitBefore_.Find(id);
    doorOutfit_.Set(id, before ? *before : EverydayOutfit);
    outfitBefore_.Remove(id);
}

bool FanSeasons::TakeDoorOutfit(XPerson* person, std::int16_t& outfit) {
    const auto* found = doorOutfit_.Find(person->Id);
    outfit = found ? *found : std::int16_t{0};
    if (!found) return false;
    doorOutfit_.Remove(person->Id);
    return !InWater(person);
}

bool FanSeasons::InWater(XPerson* person) {
    return (*person)[PersonData::IsSwimming] != 0 || (*person)[PersonData::ObjectSocialObjectID] != 0;
}

bool FanSeasons::IsOutsideRoom(SimulationWorld& world, std::int16_t room) {
    if (room == OutsideRoom) return true;
    for (const auto& [level, map] : world.LotRoomMaps)
        if (map->IsOutside(static_cast<std::uint16_t>(room))) return true;
    return false;
}

bool FanSeasons::IsPoolRoom(SimulationWorld& world, std::int16_t room) {
    const auto* found = world.LotRoomMaps.Find(1);
    if (room == OutsideRoom || !found) return false;
    const auto& map = **found;
    const auto key = static_cast<std::uint16_t>(room);
    for (int y = 0; y < map.Height; y++)
        for (int x = 0; x < map.Width; x++) {
            if (map.RoomAt(x, y) != key) continue;
            std::uint8_t water = 0;
            return map.TryGetWaterGridByte(x, y, water) && water < 0x10;
        }
    return false;
}

float FanSeasons::Clamp01(float value) { return std::clamp(value, 0.0f, 1.0f); }

float FanSeasons::Approach(float value, float target, float step) {
    return value < target ? std::min(value + step, target) : std::max(value - step, target);
}

}  // namespace SimsEngine::Simulation
