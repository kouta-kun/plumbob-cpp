#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/LotArray.hpp"
#include "SimsEngine/Formats/SimulatorConstants.hpp"
#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/World/LotWalls.hpp"

namespace SimsEngine::World {

struct RoomWallTile {
    std::uint8_t Segments = 0, Byte1 = 0, Side1Style = 0, Side2Style = 0, Byte4 = 0, Byte5 = 0, Byte6 = 0, Byte7 = 0;
    bool operator==(const RoomWallTile&) const = default;
};

struct RoomRuntimeWallCell {
    std::uint8_t Segments = 0, Byte1 = 0;
    std::uint16_t Word2 = 0, Word4 = 0, Word6 = 0, Word8 = 0, Word10 = 0, Word12 = 0;
    bool operator==(const RoomRuntimeWallCell&) const = default;

    static RoomRuntimeWallCell FromSavedRecord(const RoomWallTile& tile) {
        return {tile.Segments, tile.Byte1, tile.Side1Style, tile.Side2Style,
                tile.Byte4,    tile.Byte5, tile.Byte6,      tile.Byte7};
    }
};

struct RoomExpandedWallRecord {
    std::vector<std::uint8_t> Bytes;

    std::vector<std::uint8_t> ToArray() const { return Bytes; }
    std::uint32_t UInt32At(int offset) const;
    std::uint16_t UInt16At(int offset) const;
    RoomExpandedWallRecord WithWallStyleOverlay(std::uint16_t wallStyle, std::uint32_t selectedSegments) const;
    std::uint8_t WallSideOrientation(std::uint32_t wallBit) const;
    RoomExpandedWallRecord WithWallSideOrientation(std::uint32_t wallBit, std::uint8_t orientation) const;
    RoomExpandedWallRecord WithRotatedSides(int quarterTurns) const;
    static int CategoryIndex(std::uint32_t wallBit);
    std::uint16_t WallCategory(std::uint32_t wallBit) const { return UInt16At(8 + CategoryIndex(wallBit) * 2); }
    std::uint16_t AdjacentWallCategory(std::uint32_t wallBit, int sideSelector = 0) const;
    static bool IsRoomWallCategory(std::uint16_t category);

private:
    static constexpr int DiagonalAdjacentRotation[4][4] = {{0, 1, 2, 3}, {3, 2, 0, 1}, {1, 0, 3, 2}, {2, 3, 1, 0}};
};

struct RoomTileStatisticsInput {
    std::optional<std::uint8_t> RawGroundWaterGridByte;
    std::optional<std::uint16_t> FloorGridWord;
    RoomExpandedWallRecord Walls;
};

struct RoomTileStatisticsContribution {
    int Counter38 = 0, Counter3C = 0, Counter54 = 0, Counter60 = 0, Counter64 = 0;
    bool operator==(const RoomTileStatisticsContribution&) const = default;
};

struct RoomLightCoordinateCell {
    static constexpr std::int8_t EmptyCoordinate = 0x7f;

    std::int8_t FirstX = 0, FirstY = 0, SecondX = 0, SecondY = 0;
    bool operator==(const RoomLightCoordinateCell&) const = default;

    static RoomLightCoordinateCell Empty() {
        return {EmptyCoordinate, EmptyCoordinate, EmptyCoordinate, EmptyCoordinate};
    }
    int Count() const { return (FirstX != EmptyCoordinate ? 1 : 0) + (SecondX != EmptyCoordinate ? 1 : 0); }
    RoomLightCoordinateCell AddCandidate(std::int8_t x, std::int8_t y) const;
    RoomLightCoordinateCell RemoveCandidate(std::int8_t x, std::int8_t y) const;
};

struct RoomObjectStatisticsContribution {
    int EligibleObjects = 0, Category4Objects = 0, Category5To7Objects = 0;
    std::optional<bool> Category8Flag;
    int PersonObjects = 0, RoomImpactSum26 = 0, RoomImpactSum28 = 0, NonnegativeImpactCount2A = 0, LightingObjects140 = 0,
        Type8LightContribution22 = 0, OtherLightContribution24 = 0, ZeroContributionLightCallbacks = 0;
    bool operator==(const RoomObjectStatisticsContribution&) const = default;
};

struct RoomScoreInput;
struct RoomScoreResult {
    float RoomScore = 0, Light = 0, TileLight = 0;
    bool operator==(const RoomScoreResult&) const = default;
};

struct RoomScoreTuning {
    static constexpr float DaylightCeiling = 0.8f;
    float ObjectLightContributionFactor = 30.0f;
    float AreaClipToScore = 60.0f;
    float AreaScoreForZeroTiles = -30.0f;
    float AreaScoreForClipTile = 30.0f;
    float LightScoreForZero = -20.0f;
    float LightScoreForOne = 20.0f;
    float RoomImpactEffectiveAreaMin = 10.0f;
    float RoomImpactEffectiveAreaMax = 45.0f;
    float RoomImpactMultiplier = 10.0f;
    float OutdoorRoomImpactFactor = 2.0f;
    float OutdoorGoodObjectCountFactor = 1.0f;
    float OutdoorObjectDivisor = 3.0f;
    float OutdoorDaylightBonus = 0.0f;
    float OutdoorDawnDuskBonus = -20.0f;
    float OutdoorNighttimeBonus = -50.0f;
    float FloorScoreForZero = -40.0f;
    float FloorScoreFor100 = 0.0f;
    float WallScoreForZero = -40.0f;
    float WallScoreFor100 = 0.0f;
    bool operator==(const RoomScoreTuning&) const = default;

    RoomScoreResult Calculate(const RoomScoreInput& input) const;
    static RoomScoreTuning FromSimulatorConstants(const Formats::SimulatorConstants& constants);
};

struct RoomScoreInput {
    int Field38 = 0, Field3C = 0, Field44 = 0, Field48 = 0, Field50 = 0, Field54 = 0, Field60 = 0, Field64 = 0;
    float Daylight = 0;
    bool Outdoor = false;
    std::uint8_t LightOverrideFlag75 = 0, LightsEnabledFlag73 = 0;
    int LightingObjectCount140 = 0, PersonObjectCount142 = 0;
    float DaylightCeiling = RoomScoreTuning::DaylightCeiling;
};

struct RoomRuntimeScalarDefaults {
    static constexpr float SimsExecutableInitialDaylightScalar = 1.0f;
    static float DaylightForTimePhase(int phase, float daylightScalar) {
        return daylightScalar * (phase == 1 || phase == 3 ? 0.5f : phase == 2 ? 0.0f : 1.0f);
    }
};

using RoomAtFunction = std::function<std::int16_t(int, int, int)>;
using AdjacentRoomsFunction =
    std::function<std::pair<std::optional<std::int16_t>, std::optional<std::int16_t>>(int, int, int)>;

class RoomLightCoordinateGrid {
public:
    static constexpr int GridSize = 64;
    static constexpr float SimsExecutableInitialLightingScalar = 0.0f;

    static int RadiusFromLightingScalar(float lightingScalar);
    RoomLightCoordinateCell At(int firstCoordinate, int secondCoordinate, int level) const;
    int RemoveSource(int centerFirstCoordinate, int centerSecondCoordinate, int level, float lightingScalar,
                     int mapDimension = GridSize);
    int AddSource(int centerFirstCoordinate, int centerSecondCoordinate, int level, float lightingScalar,
                  const RoomAtFunction& roomAt, const AdjacentRoomsFunction& adjacentRooms = nullptr,
                  bool bridgeUnassignedRoomCells = false, int mapDimension = GridSize);

private:
    static constexpr std::int16_t UnassignedDividerRoom = -5;

    static bool IsInterior(int x, int y, int level, int mapDimension);
    static bool IsCellInBounds(int x, int y, int level);
    static int Index(int firstCoordinate, int secondCoordinate, int level) {
        return (level - 1) * GridSize * GridSize + secondCoordinate * GridSize + firstCoordinate;
    }

    std::vector<RoomLightCoordinateCell> cells_ = std::vector<RoomLightCoordinateCell>(
        GridSize * GridSize * Simulation::LotGeometry::MaxSupportedStories, RoomLightCoordinateCell::Empty());
};

struct RoomLightGridCallbackContext {
    std::shared_ptr<RoomLightCoordinateGrid> Grid;
    float LightingScalar = 0;
    std::function<int(Simulation::XObject*)> LevelAt;
    RoomAtFunction RoomAt;
    AdjacentRoomsFunction AdjacentRooms;
    bool BridgeUnassignedRoomCells = false;
    int MapDimension = RoomLightCoordinateGrid::GridSize;

    void RefreshObject(Simulation::XObject* item, bool hasNonzeroContribution) const;
};

class RoomRuntimeStatistics {
public:
    int EligibleObjects20 = 0, Type8LightContribution22 = 0, OtherLightContribution24 = 0, RoomImpactSum26 = 0,
        RoomImpactSum28 = 0, NonnegativeImpactCount2A = 0, Category4Objects2C = 0, Category5To7Objects2E = 0,
        Counter38 = 0;
    bool Category8Flag3A = false;
    int Counter3C = 0, LightingObjects140 = 0, PersonObjects142 = 0, ZeroContributionLightCallbacks = 0, Counter54 = 0,
        Counter60 = 0, Counter64 = 0;

    RoomScoreInput ToScoreInput(float daylight, bool outdoor, std::uint8_t lightOverrideFlag75 = 0,
                                std::uint8_t lightsEnabledFlag73 = 0,
                                float daylightCeiling = RoomScoreTuning::DaylightCeiling) const;
    void Add(const RoomTileStatisticsContribution& contribution);
    void Add(const RoomObjectStatisticsContribution& contribution);
};

struct RoomObjectStatistics {
    using LightingGate = std::function<bool(Simulation::XObject*)>;

    // Defined in RoomMap.World.cpp.
    static RoomObjectStatisticsContribution AccumulateTile(Simulation::SimulationWorld& world, int tileX, int tileY,
                                                           int level, std::uint16_t statisticsWord0, bool roomBranchFlag,
                                                           const LightingGate& lightingGate,
                                                           const RoomLightGridCallbackContext* lightGrid = nullptr);
    static RoomObjectStatisticsContribution AccumulateKnown(const std::vector<Simulation::XObject*>& objects,
                                                            std::uint16_t statisticsWord0, bool roomBranchFlag,
                                                            const LightingGate& lightingGate,
                                                            const RoomLightGridCallbackContext* lightGrid = nullptr);
};

struct RoomTileStatistics {
    static RoomTileStatisticsContribution AccumulateKnown(const RoomTileStatisticsInput& input, bool roomBranchFlag);

private:
    static int AdjustedIndex(int index, int selector) {
        return selector == 1 || selector == 4 ? index + 1 : selector == 3 ? index + 2 : index;
    }
};

class RoomMap {
public:
    using Tile = std::pair<int, int>;
    static constexpr std::uint16_t NoRoom = 0xFF;

    int Width = 0;
    int Height = 0;
    int Level = 0;
    int RoomCount = 0;
    std::vector<std::uint16_t> RoomIds;
    bool HasAuthoritativeOutsideRooms = false;
    int WallRevision = 0;
    bool HasWaterGrid() const { return waterGrid_.has_value(); }

    bool TryGetWaterGridByte(int x, int y, std::uint8_t& value) const;
    std::uint8_t WaterGridByteAt(int x, int y) const;
    bool TryGetFloorGridWord(int x, int y, std::uint16_t& value) const;
    std::uint16_t FloorGridWordOrZeroAt(int x, int y) const;
    bool HasRoomDividingDiagonal(int x, int y) const;
    bool HasDiagonalWall(int x, int y) const;
    std::uint32_t RouteBlockingMaskAt(int x, int y) const;
    static bool BlocksRouteDirection(std::uint32_t mask, int direction);
    bool BlocksRouteDirectionAt(int x, int y, int direction) const {
        return BlocksRouteDirection(RouteBlockingMaskAt(x, y), direction);
    }
    bool IsOutside(std::uint16_t room) const { return outsideRooms_.contains(room); }
    bool LightControlFlag75(std::uint16_t room) const;
    std::vector<Tile> TilesInRoom(std::uint16_t room) const;
    int RoomHalfArea(std::uint16_t room, bool roomBranchFlag) const;
    std::optional<RoomWallTile> WallAt(int x, int y) const;
    std::optional<RoomRuntimeWallCell> RuntimeWallAt(int x, int y) const;
    std::uint8_t RoomKeyWallAdjacencyAt(int x, int y) const;
    std::uint8_t RoomKeyWallAdjacencyGridByteAt(int x, int y) const;
    std::optional<RoomExpandedWallRecord> ExpandedWallAt(int x, int y) const;
    bool ApplyWallStyleOverlay(int x, int y, std::uint16_t wallStyle, std::uint32_t selectedSegments,
                               const RoomExpandedWallRecord& refreshedWall);
    std::optional<RoomTileStatisticsInput> StatisticsInputAt(int x, int y) const;
    std::uint16_t RoomAt(int x, int y) const { return rooms_.at(static_cast<std::size_t>(y * Width + x)); }
    std::uint8_t DiagonalKind(int x, int y) const {
        return InBounds(x, y) ? diagonalDividers_[y * Width + x] : std::uint8_t{0};
    }
    std::optional<std::pair<std::uint16_t, std::uint16_t>> AdjacentRoomsAtTile(int x, int y) const;
    std::uint16_t RoomAtPosition(int worldX, int worldY) const;

    static bool HasLevel(const Formats::IffFile& file, int level);
    static std::vector<bool> ComputeWallOutsideMask(LotWalls& walls);
    static RoomMap Build(const Formats::IffFile& file, int level, int width, int height,
                         bool importRuntimeWallGrid = true);

private:
    using Blocks = std::function<bool(int, int, int)>;
    using Diagonal = std::function<bool(int, int)>;

    // Fence and railing wall styles do not divide rooms.
    static bool Open(int style) { return style == 2 || style == 0xc || style == 0xd || style == 0xe; }

    RoomMap() = default;
    void Initialize(const std::optional<std::vector<std::uint8_t>>& tileFlags,
                    const std::optional<std::vector<bool>>& wallOutsideMask);
    std::uint8_t ComputeRoomKeyWallAdjacency(int x, int y) const;
    void RefreshRoomKeyWallAdjacencyWindow(int x, int y);
    bool InBounds(int x, int y) const { return x >= 0 && y >= 0 && x < Width && y < Height; }
    bool InBoundsUnsigned(int x, int y) const {
        return static_cast<std::uint32_t>(x) < static_cast<std::uint32_t>(Width) &&
               static_cast<std::uint32_t>(y) < static_cast<std::uint32_t>(Height);
    }
    static std::vector<bool> FloodFillWallOutside(int width, int height, const Blocks& blocks, const Diagonal& diagonal);
    static std::uint16_t WallLayerId(int level) { return static_cast<std::uint16_t>((level - 1) * 100 + 2); }
    static constexpr std::uint16_t WaterLayerId = 9;
    static std::uint16_t FloorLayerId(int level) { return static_cast<std::uint16_t>((level - 1) * 100 + 1); }
    static std::uint16_t FlagsLayerId(int level) { return static_cast<std::uint16_t>((level - 1) * 100 + 8); }
    static Formats::LotArray ReadWallLayerOrEmpty(const Formats::IffFile& file, int level, int width, int height);

    std::vector<std::uint16_t> rooms_;
    std::vector<RoomWallTile> wallTiles_;
    std::vector<RoomRuntimeWallCell> runtimeWallTiles_;
    std::vector<std::uint8_t> roomKeyWallAdjacency_;
    std::map<Tile, std::map<int, std::uint16_t>> wallStyleOverlays_;
    std::vector<std::uint8_t> diagonalDividers_;
    std::vector<std::uint8_t> diagonalWalls_;
    std::optional<std::vector<std::uint8_t>> waterGrid_;
    std::optional<std::vector<std::uint16_t>> floorGrid_;
    std::set<std::uint16_t> outsideRooms_;
    std::map<std::uint16_t, std::vector<Tile>> roomTileOrder_;
};

}  // namespace SimsEngine::World
