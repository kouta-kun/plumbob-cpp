#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include <span>

namespace SimsEngine::Simulation {

struct FanSeasonsOptions {
    bool Seasons = true;
    bool Weather = true;
    int SeasonLength = 7;
    bool Holidays = true;

    static const FanSeasonsOptions& Default();
    static FanSeasonsOptions& Current();  // `{ get; set; }`, starts as Default
    int Flags() const { return (Weather ? 0 : 1) | (Seasons ? 0 : 4) | (Holidays ? 0 : 8); }
    static int SnapSeasonLength(int days);
    friend bool operator==(const FanSeasonsOptions&, const FanSeasonsOptions&) = default;
};

enum class FanSeason : std::int16_t { Summer, Autumn, Winter, Spring };

enum class FanWeather : std::int16_t { Clear, Rain, Snow, Storm };

struct FanSeasonsState {
    FanSeason Season{};
    FanWeather Weather{};
    float Intensity = 0;
    float SnowCover = 0;
    float LeafCover = 0;
    bool FollowsSeasons = false;
    friend bool operator==(const FanSeasonsState&, const FanSeasonsState&) = default;
};

class FanSeasons {
public:
    static constexpr std::uint32_t ControllerGuid = 0x80AD9D75;
    static constexpr std::int16_t EditionBit = 0x100;
    static constexpr int FirstGlobal = 38;
    static constexpr int LastTreeWritableGlobal = 47;

private:
    static constexpr int SeasonGlobal = 38;
    static constexpr int WeatherGlobal = 39;
    static constexpr int WeatherIntensityGlobal = 40;
    static constexpr int SnowCoverGlobal = 41;
    static constexpr int LeafCoverGlobal = 42;
    static constexpr int HeartbeatGlobal = 43;
    static constexpr int WinterwearGlobal = 44;
    static constexpr int LotLoadedGlobal = 45;
    static constexpr int SnowSeedGlobal = 46;
    static constexpr int LeafSeedGlobal = 47;
    static constexpr int RainwearGlobal = 48;
    static constexpr int RainwearArtGlobal = 49;
    static constexpr int SeasonLengthGlobal = 50;
    static constexpr int OptionsGlobal = 51;
    static constexpr int HeartbeatMinutes = 10;
    static constexpr float WinterwearOnCover = 0.25f;
    static constexpr float WinterwearOffCover = 0.05f;
    static constexpr std::int16_t EverydayOutfit = 0;
    static constexpr std::int16_t WinterOutfit = 17;
    static constexpr std::int16_t OutsideRoom = -5;

public:
    FanSeasons(const FanSeasonsOptions& options, int rainwearArt, bool vacation,
               std::function<bool(XPerson*)> hasRaincoat);

    FanSeasonsOptions Options;
    bool Winterwear = false;
    bool Rainwear = false;
    static bool IsInstalled(const Content::ObjectRegistry* registry);
    static bool IsSnowDrift(std::uint32_t guid) { return guid == 0xADAD9DF9; }
    static Base::Bytes LevelSnowDrift(Base::ByteSpan depth, Base::ByteSpan alpha, int width, int height, float zoom);
    static bool IsSeasonalHouse(int house);
    static bool IsSnowIsland(int house) { return house >= 40 && house <= 42; }
    static int RainwearArtFor(const std::vector<std::string>& suitNames);
    FanSeasonsState State(SimulationWorld& world) const;
    bool ControllerActive(SimulationWorld& world) const;
    FanSeason Season(SimulationWorld& world) const;
    void Update(SimulationWorld& world);

private:
    FanWeather CurrentWeather(SimulationWorld& world, float& intensity) const;
    FanWeather PublishedWeather(SimulationWorld& world, float& intensity) const;
    void UpdateGround(SimulationWorld& world, float snowfall);
    void Publish(SimulationWorld& world, FanWeather weather, float intensity);

public:
    void PersonRoomChanged(SimulationWorld& world, XPerson* person, std::int16_t oldRoom, std::int16_t newRoom);
    bool HasRaincoat(XPerson* person) const { return hasRaincoat_(person); }
    bool TakeDoorOutfit(XPerson* person, std::int16_t& outfit);

private:
    static bool InWater(XPerson* person);
    static bool IsOutsideRoom(SimulationWorld& world, std::int16_t room);
    static bool IsPoolRoom(SimulationWorld& world, std::int16_t room);
    static float Clamp01(float value);
    static float Approach(float value, float target, float step);

    int rainwearArt_ = 0;
    bool vacation_ = false;
    std::function<bool(XPerson*)> hasRaincoat_;
    Base::Dictionary<std::int16_t, std::int16_t> outfitBefore_;
    Base::Dictionary<std::int16_t, std::int16_t> doorOutfit_;
    float snow_ = 0;
    float leaf_ = 0;
    int lastMinute_ = -1;
    int stateHouse_ = -1;
};

}  // namespace SimsEngine::Simulation
