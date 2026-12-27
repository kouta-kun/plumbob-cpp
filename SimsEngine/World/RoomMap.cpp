#include "Base/FloatClass.hpp"
#include "SimsEngine/World/RoomMap.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <deque>
#include <limits>
#include <stdexcept>
#include <string>

#include "Base/BinaryPrimitives.hpp"
#include "SimsEngine/Formats/ResourceReader.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"

namespace SimsEngine::World {

using namespace Formats;
namespace Binary = Base::BinaryPrimitives;
using Simulation::ObjectData;

namespace {
constexpr int FloodFillSides[4][3] = {{0, 1, 8}, {0, -1, 2}, {1, 0, 4}, {-1, 0, 1}};  // (dx, dy, side)

// MathF.Min: NaN propagates and -0 is below +0.
float DotNetMin(float a, float b) {
    if (a != b) {
        if (!Base::IsNaN(a)) return a < b ? a : b;
        return a;
    }
    return std::signbit(a) ? a : b;
}

std::span<std::uint8_t> Slice(std::vector<std::uint8_t>& bytes, int offset, int length) {
    return std::span<std::uint8_t>(bytes).subspan(static_cast<std::size_t>(offset), static_cast<std::size_t>(length));
}
void Write16(std::vector<std::uint8_t>& bytes, int offset, std::uint16_t value) {
    Binary::WriteUInt16LittleEndian(Slice(bytes, offset, 2), value);
}
void Write32(std::vector<std::uint8_t>& bytes, int offset, std::uint32_t value) {
    Binary::WriteUInt32LittleEndian(Slice(bytes, offset, 4), value);
}
}  // namespace

std::uint32_t RoomExpandedWallRecord::UInt32At(int offset) const {
    return Binary::ReadUInt32LittleEndian(Base::ByteSpan(Bytes).subspan(static_cast<std::size_t>(offset), 4));
}

std::uint16_t RoomExpandedWallRecord::UInt16At(int offset) const {
    return Binary::ReadUInt16LittleEndian(Base::ByteSpan(Bytes).subspan(static_cast<std::size_t>(offset), 2));
}

RoomExpandedWallRecord RoomExpandedWallRecord::WithWallStyleOverlay(std::uint16_t wallStyle,
                                                                    std::uint32_t selectedSegments) const {
    auto bytes = ToArray();
    for (int index = 0; index < 6; index++) {
        if ((selectedSegments & (1u << index)) == 0) continue;
        Write16(bytes, 8 + index * 2, wallStyle);
    }
    Write32(bytes, 0x28, UInt32At(0x28) | 0x10);
    return {std::move(bytes)};
}

std::uint8_t RoomExpandedWallRecord::WallSideOrientation(std::uint32_t wallBit) const {
    const int index = CategoryIndex(wallBit);
    return index < 4 ? static_cast<std::uint8_t>((UInt32At(4) >> (index * 2)) & 3) : std::uint8_t{3};
}

RoomExpandedWallRecord RoomExpandedWallRecord::WithWallSideOrientation(std::uint32_t wallBit,
                                                                       std::uint8_t orientation) const {
    const int index = CategoryIndex(wallBit);
    if (index >= 4) return *this;
    auto bytes = ToArray();
    const int shift = index * 2;
    auto directions = UInt32At(4);
    directions = (directions & ~(3u << shift)) | (static_cast<std::uint32_t>(orientation & 3) << shift);
    Write32(bytes, 4, directions);
    return {std::move(bytes)};
}

RoomExpandedWallRecord RoomExpandedWallRecord::WithRotatedSides(int quarterTurns) const {
    const int turns = quarterTurns & 3;
    auto bytes = ToArray();
    const auto sourceSegments = UInt32At(0);
    auto rotatedSegments = sourceSegments & ~0x3fu;
    const auto sourceDirections = UInt32At(4);
    std::uint32_t rotatedDirections = sourceDirections & ~0xffu;
    std::uint16_t sourceCategories[6];
    std::uint16_t sourceAdjacent[4];
    std::uint16_t sourceDiagonalAdjacent[4];
    for (int index = 0; index < 6; index++) sourceCategories[index] = UInt16At(8 + index * 2);
    for (int index = 0; index < 4; index++) sourceAdjacent[index] = UInt16At(20 + index * 2);
    for (int index = 0; index < 4; index++) sourceDiagonalAdjacent[index] = UInt16At(28 + index * 2);
    std::ranges::fill(Slice(bytes, 28, 8), std::uint8_t{0});

    for (int sourceIndex = 0; sourceIndex < 6; sourceIndex++) {
        const int destinationIndex = sourceIndex < 4 ? (sourceIndex + turns) & 3 : 4 + ((sourceIndex - 4) ^ (turns & 1));
        const auto sourceBit = 1u << sourceIndex;
        const auto destinationBit = 1u << destinationIndex;
        if ((sourceSegments & sourceBit) != 0) rotatedSegments |= destinationBit;
        Write16(bytes, 8 + destinationIndex * 2, sourceCategories[sourceIndex]);
        if (sourceIndex < 4) {
            const auto orientation = (sourceDirections >> (sourceIndex * 2)) & 3;
            rotatedDirections |= orientation << (destinationIndex * 2);
            Write16(bytes, 20 + destinationIndex * 2, sourceAdjacent[sourceIndex]);
        }
    }
    for (int sourceIndex = 0; sourceIndex < 4; sourceIndex++)
        Write16(bytes, 28 + DiagonalAdjacentRotation[turns][sourceIndex] * 2, sourceDiagonalAdjacent[sourceIndex]);

    Write32(bytes, 0, rotatedSegments);
    Write32(bytes, 4, rotatedDirections);
    Write32(bytes, 0x28, UInt32At(0x28) | 0x10);
    return {std::move(bytes)};
}

int RoomExpandedWallRecord::CategoryIndex(std::uint32_t wallBit) {
    if (!std::has_single_bit(wallBit)) throw std::out_of_range("Expected one set wall bit. (Parameter 'wallBit')");
    return std::countr_zero(wallBit);
}

std::uint16_t RoomExpandedWallRecord::AdjacentWallCategory(std::uint32_t wallBit, int sideSelector) const {
    const int index = CategoryIndex(wallBit);
    const int adjusted = sideSelector == 1 || sideSelector == 4 ? index + 1 : sideSelector == 3 ? index + 2 : index;
    return UInt16At(20 + adjusted * 2);
}

bool RoomExpandedWallRecord::IsRoomWallCategory(std::uint16_t category) {
    switch (category) {
        case 1: case 3: case 5: case 6: case 7: case 8: case 9: case 15: case 22: case 23: return true;
        default: return false;
    }
}

RoomLightCoordinateCell RoomLightCoordinateCell::AddCandidate(std::int8_t x, std::int8_t y) const {
    const int count = Count();
    if (count == 0) return {x, y, SecondX, SecondY};
    if (count == 1) return {FirstX, FirstY, x, y};

    const int distance = x * x + y * y;
    if (distance < FirstX * FirstX + FirstY * FirstY) return {x, y, SecondX, SecondY};
    if (SecondX * SecondX + SecondY * SecondY <= distance) return *this;
    return {FirstX, FirstY, x, y};
}

RoomLightCoordinateCell RoomLightCoordinateCell::RemoveCandidate(std::int8_t x, std::int8_t y) const {
    if (Count() == 1) return FirstX == x && FirstY == y ? Empty() : *this;
    if (Count() != 2) return *this;
    if (FirstX == x && FirstY == y) return {SecondX, SecondY, EmptyCoordinate, EmptyCoordinate};
    return SecondX == x && SecondY == y ? RoomLightCoordinateCell{FirstX, FirstY, EmptyCoordinate, EmptyCoordinate} : *this;
}

RoomScoreResult RoomScoreTuning::Calculate(const RoomScoreInput& input) const {
    const int tileArea = input.Field38 / 2;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    float light;
    float score;
    if (input.Outdoor) {
        light = input.Daylight;
        score = input.Field50 * OutdoorRoomImpactFactor + input.Field54 * OutdoorGoodObjectCountFactor;
    } else {
        const float windowLight =
            tileArea == 0 ? nan : (input.Field44 * 0.01f / tileArea) * ObjectLightContributionFactor;
        const float lampLight = tileArea == 0 ? nan : (input.Field48 * 0.01f / tileArea) * ObjectLightContributionFactor;
        const float daylightContribution = DotNetMin(windowLight * input.Daylight, input.Daylight);
        const float combinedLight = daylightContribution + lampLight;
        light = combinedLight < 0.01f ? 0.0f : combinedLight > 0.99f ? 1.0f : combinedLight;

        const float effectiveImpactArea =
            std::clamp(static_cast<float>(tileArea), RoomImpactEffectiveAreaMin, RoomImpactEffectiveAreaMax);
        const float clippedArea = DotNetMin(static_cast<float>(tileArea), AreaClipToScore);
        const float floorRange = FloorScoreFor100 - FloorScoreForZero;
        const float wallRange = WallScoreFor100 - WallScoreForZero;
        score = (effectiveImpactArea == 0 ? nan : input.Field50 * RoomImpactMultiplier / effectiveImpactArea)
            + (input.Field3C / static_cast<float>(input.Field38)) * floorRange + FloorScoreForZero
            + (input.Field64 / static_cast<float>(input.Field60)) * wallRange + WallScoreForZero
            + light * (LightScoreForOne - LightScoreForZero) + LightScoreForZero
            + (clippedArea / AreaClipToScore) * (AreaScoreForClipTile - AreaScoreForZeroTiles)
            + AreaScoreForZeroTiles;
        if (score >= -100.0f) {
            if (score > 100.0f) score = 100.0f;
        } else {
            score = -100.0f;
        }
    }

    const bool keepRoomLight = input.Outdoor ||
        (input.LightOverrideFlag75 == 0 &&
         (input.LightsEnabledFlag73 == 0 || input.LightingObjectCount140 != 0 || input.PersonObjectCount142 == 0 ||
          input.DaylightCeiling <= light));
    const float tileLight = keepRoomLight ? light : input.DaylightCeiling;

    return {score, light, tileLight};
}

RoomScoreTuning RoomScoreTuning::FromSimulatorConstants(const SimulatorConstants& constants) {
    RoomScoreTuning tuning;
    tuning.ObjectLightContributionFactor = constants.Get("object light contribution factor", 30.0f);
    tuning.AreaClipToScore = constants.Get("area clip to score", 60.0f);
    tuning.AreaScoreForZeroTiles = constants.Get("area score for zero tiles", -30.0f);
    tuning.AreaScoreForClipTile = constants.Get("area score for clip tile", 30.0f);
    tuning.LightScoreForZero = constants.Get("light score for 0.0", -20.0f);
    tuning.LightScoreForOne = constants.Get("light score for 1.0", 20.0f);
    tuning.RoomImpactEffectiveAreaMin = constants.Get("room impact effective area min", 10.0f);
    tuning.RoomImpactEffectiveAreaMax = constants.Get("room impact effective area max", 45.0f);
    tuning.RoomImpactMultiplier = constants.Get("room impact multiplier", 10.0f);
    tuning.OutdoorRoomImpactFactor = constants.Get("outdoor room impact factor", 2.0f);
    tuning.OutdoorGoodObjectCountFactor = constants.Get("outdoor good object count factor", 1.0f);
    tuning.OutdoorObjectDivisor = constants.Get("outdoor object divisor", 3.0f);
    tuning.OutdoorDaylightBonus = constants.Get("outdoor daylight bonus", 0.0f);
    tuning.OutdoorDawnDuskBonus = constants.Get("outdoor dawn/dusk bonus", -20.0f);
    tuning.OutdoorNighttimeBonus = constants.Get("outdoor nighttime bonus", -50.0f);
    tuning.FloorScoreForZero = constants.Get("floor score for 0%", -40.0f);
    tuning.FloorScoreFor100 = constants.Get("floor score for 100%", 0.0f);
    tuning.WallScoreForZero = constants.Get("wall score for 0%", -40.0f);
    tuning.WallScoreFor100 = constants.Get("wall score for 100%", 0.0f);
    return tuning;
}

int RoomLightCoordinateGrid::RadiusFromLightingScalar(float lightingScalar) {
    const float radius = std::trunc(lightingScalar / 3.0f);
    if (!(radius >= -2147483648.0f && radius < 2147483648.0f)) throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
    return static_cast<int>(radius);
}

RoomLightCoordinateCell RoomLightCoordinateGrid::At(int firstCoordinate, int secondCoordinate, int level) const {
    return IsCellInBounds(firstCoordinate, secondCoordinate, level)
               ? cells_[Index(firstCoordinate, secondCoordinate, level)]
               : RoomLightCoordinateCell::Empty();
}

int RoomLightCoordinateGrid::RemoveSource(int centerFirstCoordinate, int centerSecondCoordinate, int level,
                                          float lightingScalar, int mapDimension) {
    if (!IsInterior(centerFirstCoordinate, centerSecondCoordinate, level, mapDimension)) return 0;
    const int radius = RadiusFromLightingScalar(lightingScalar);
    int updated = 0;
    for (int yOffset = -radius; yOffset <= radius; yOffset++)
        for (int xOffset = -radius; xOffset <= radius; xOffset++) {
            const int first = centerFirstCoordinate + xOffset;
            const int second = centerSecondCoordinate + yOffset;
            if (!IsInterior(first, second, level, mapDimension)) continue;
            const int index = Index(first, second, level);
            const auto next = cells_[index].RemoveCandidate(static_cast<std::int8_t>(xOffset),
                                                            static_cast<std::int8_t>(yOffset));
            if (next == cells_[index]) continue;
            cells_[index] = next;
            updated++;
        }
    return updated;
}

int RoomLightCoordinateGrid::AddSource(int centerFirstCoordinate, int centerSecondCoordinate, int level,
                                       float lightingScalar, const RoomAtFunction& roomAt,
                                       const AdjacentRoomsFunction& adjacentRooms, bool bridgeUnassignedRoomCells,
                                       int mapDimension) {
    if (!IsInterior(centerFirstCoordinate, centerSecondCoordinate, level, mapDimension)) return 0;
    const auto sourceRoom = roomAt(centerFirstCoordinate, centerSecondCoordinate, level);
    const int radius = RadiusFromLightingScalar(lightingScalar);
    int updated = 0;
    for (int yOffset = -radius; yOffset <= radius; yOffset++)
        for (int xOffset = -radius; xOffset <= radius; xOffset++) {
            const int first = centerFirstCoordinate + xOffset;
            const int second = centerSecondCoordinate + yOffset;
            if (!IsInterior(first, second, level, mapDimension)) continue;
            const auto candidateRoom = roomAt(first, second, level);
            bool include = candidateRoom == sourceRoom;
            if (!include && candidateRoom == UnassignedDividerRoom && bridgeUnassignedRoomCells && adjacentRooms) {
                const auto [adjacentFirstRoom, adjacentSecondRoom] = adjacentRooms(first, second, level);
                include = adjacentFirstRoom == sourceRoom || adjacentSecondRoom == sourceRoom;
            }
            if (!include) continue;
            const int index = Index(first, second, level);
            const auto next = cells_[index].AddCandidate(static_cast<std::int8_t>(xOffset),
                                                         static_cast<std::int8_t>(yOffset));
            if (next == cells_[index]) continue;
            cells_[index] = next;
            updated++;
        }
    return updated;
}

bool RoomLightCoordinateGrid::IsInterior(int x, int y, int level, int mapDimension) {
    return level >= 1 && level <= Simulation::LotGeometry::MaxSupportedStories && mapDimension > 2 &&
           mapDimension <= GridSize && x > 0 && y > 0 && x < mapDimension - 1 && y < mapDimension - 1;
}

bool RoomLightCoordinateGrid::IsCellInBounds(int x, int y, int level) {
    return x >= 0 && x < GridSize && y >= 0 && y < GridSize && level >= 1 &&
           level <= Simulation::LotGeometry::MaxSupportedStories;
}

void RoomLightGridCallbackContext::RefreshObject(Simulation::XObject* item, bool hasNonzeroContribution) const {
    const int firstCoordinate = item->Position.Y >> 4;
    const int secondCoordinate = item->Position.X >> 4;
    const int level = LevelAt(item);
    Grid->RemoveSource(firstCoordinate, secondCoordinate, level, LightingScalar, MapDimension);
    if (hasNonzeroContribution)
        Grid->AddSource(firstCoordinate, secondCoordinate, level, LightingScalar, RoomAt, AdjacentRooms,
                        BridgeUnassignedRoomCells, MapDimension);
}

RoomScoreInput RoomRuntimeStatistics::ToScoreInput(float daylight, bool outdoor, std::uint8_t lightOverrideFlag75,
                                                   std::uint8_t lightsEnabledFlag73, float daylightCeiling) const {
    return {Counter38, Counter3C, Type8LightContribution22, OtherLightContribution24, RoomImpactSum28,
            Counter54 + NonnegativeImpactCount2A, Counter60, Counter64, daylight, outdoor, lightOverrideFlag75,
            lightsEnabledFlag73, LightingObjects140, PersonObjects142, daylightCeiling};
}

void RoomRuntimeStatistics::Add(const RoomTileStatisticsContribution& contribution) {
    Counter38 += contribution.Counter38;
    Counter3C += contribution.Counter3C;
    Counter54 += contribution.Counter54;
    Counter60 += contribution.Counter60;
    Counter64 += contribution.Counter64;
}

void RoomRuntimeStatistics::Add(const RoomObjectStatisticsContribution& contribution) {
    EligibleObjects20 += contribution.EligibleObjects;
    Type8LightContribution22 += contribution.Type8LightContribution22;
    OtherLightContribution24 += contribution.OtherLightContribution24;
    RoomImpactSum26 += contribution.RoomImpactSum26;
    RoomImpactSum28 += contribution.RoomImpactSum28;
    NonnegativeImpactCount2A += contribution.NonnegativeImpactCount2A;
    Category4Objects2C += contribution.Category4Objects;
    Category5To7Objects2E += contribution.Category5To7Objects;
    if (contribution.Category8Flag) Category8Flag3A = *contribution.Category8Flag;
    LightingObjects140 += contribution.LightingObjects140;
    PersonObjects142 += contribution.PersonObjects;
    ZeroContributionLightCallbacks += contribution.ZeroContributionLightCallbacks;
}

RoomObjectStatisticsContribution RoomObjectStatistics::AccumulateKnown(const std::vector<Simulation::XObject*>& objects,
                                                                       std::uint16_t statisticsWord0, bool roomBranchFlag,
                                                                       const LightingGate& lightingGate,
                                                                       const RoomLightGridCallbackContext* lightGrid) {
    RoomObjectStatisticsContribution total;
    for (auto* item : objects) {
        const auto& data = *item;
        if (data[ObjectData::Hidden] != 0 || data.RoomWord84() < 0) continue;
        total.EligibleObjects++;
        const auto category = data[ObjectData::Category];
        if (category == 4)
            total.Category4Objects++;
        else if (category >= 5 && category < 8)
            total.Category5To7Objects++;
        else if (category == 8)
            total.Category8Flag = (statisticsWord0 & 0x3ff) != 0;
        const auto definitionType = data.Definition.at(static_cast<std::size_t>(ObjdField::Type));
        if (definitionType == Simulation::XPerson::PersonType) total.PersonObjects++;
        const auto roomImpact = data[ObjectData::RoomImpact];
        total.RoomImpactSum26 += roomImpact;
        if (!roomBranchFlag || roomImpact < 0) total.RoomImpactSum28 += roomImpact;
        if (roomImpact >= 0) total.NonnegativeImpactCount2A++;

        if ((data[ObjectData::FlagField2] & 0x400) != 0 && lightingGate(item)) {
            if (definitionType != 8) total.LightingObjects140++;
            const auto contribution = data[ObjectData::LightingContribution0100];
            if (contribution == 0) {
                total.ZeroContributionLightCallbacks++;
                if (lightGrid) lightGrid->RefreshObject(item, false);
            } else {
                if (definitionType == 8)
                    total.Type8LightContribution22 += contribution;
                else
                    total.OtherLightContribution24 += contribution;
                if (lightGrid) lightGrid->RefreshObject(item, true);
            }
        }
    }
    return total;
}

RoomTileStatisticsContribution RoomTileStatistics::AccumulateKnown(const RoomTileStatisticsInput& input,
                                                                   bool roomBranchFlag) {
    if (!input.RawGroundWaterGridByte)
        throw Base::InvalidOperationException("FUN_00467c93 requires the ground grid byte.");
    const int counter54 = *input.RawGroundWaterGridByte < 0x10 ? 1 : 0;
    if (roomBranchFlag) return {2, 0, counter54, 0, 0};

    const auto flags = input.Walls.UInt32At(0);
    const auto diagonals = flags & 0x30;
    if (diagonals != 0) {
        const bool diagonal = (diagonals & 0x10) != 0;
        const auto bit = diagonal ? 0x10u : 0x20u;
        const int firstSelector = diagonal ? 2 : 1;
        const int secondSelector = diagonal ? 4 : 3;
        const int baseIndex = RoomExpandedWallRecord::CategoryIndex(bit);
        const auto baseCategory = input.Walls.WallCategory(bit);
        const auto selectedCategory = firstSelector == 1 ? input.Walls.UInt16At(8) : input.Walls.UInt16At(20);
        const bool adjacentPresent = input.Walls.UInt16At(20 + AdjustedIndex(baseIndex, firstSelector) * 2) != 0 ||
                                     input.Walls.UInt16At(20 + AdjustedIndex(baseIndex, secondSelector) * 2) != 0;
        return {1, selectedCategory != 0 ? 1 : 0, counter54,
                RoomExpandedWallRecord::IsRoomWallCategory(baseCategory) ? 1 : 0,
                RoomExpandedWallRecord::IsRoomWallCategory(baseCategory) && adjacentPresent ? 1 : 0};
    }

    if (!input.FloorGridWord)
        throw Base::InvalidOperationException("FUN_00467c93 requires the per-level floor grid word.");
    const int counter3C = *input.FloorGridWord != 0 ? 2 : 0;
    int counter60 = 0;
    int counter64 = 0;
    for (std::uint32_t bit = 1; bit < 0x20; bit <<= 1) {
        if ((flags & bit) == 0) continue;
        if (!RoomExpandedWallRecord::IsRoomWallCategory(input.Walls.WallCategory(bit))) continue;
        counter60++;
        if (input.Walls.AdjacentWallCategory(bit) != 0) counter64++;
    }
    return {2, counter3C, counter54, counter60, counter64};
}

bool RoomMap::TryGetWaterGridByte(int x, int y, std::uint8_t& value) const {
    if (Level == 1 && waterGrid_ && InBounds(x, y)) {
        value = (*waterGrid_)[y * Width + x];
        return true;
    }
    value = 0;
    return false;
}

std::uint8_t RoomMap::WaterGridByteAt(int x, int y) const {
    if (Level != 1 || !InBoundsUnsigned(x, y)) return 0;
    return waterGrid_ ? (*waterGrid_)[y * Width + x] : std::uint8_t{0xff};
}

bool RoomMap::TryGetFloorGridWord(int x, int y, std::uint16_t& value) const {
    if (floorGrid_ && InBounds(x, y)) {
        value = (*floorGrid_)[y * Width + x];
        return true;
    }
    value = 0;
    return false;
}

std::uint16_t RoomMap::FloorGridWordOrZeroAt(int x, int y) const {
    if (!InBoundsUnsigned(x, y)) return 0;
    return floorGrid_ ? (*floorGrid_)[y * Width + x] : std::uint16_t{0};
}

bool RoomMap::HasRoomDividingDiagonal(int x, int y) const {
    return InBounds(x, y) && diagonalDividers_[y * Width + x] != 0;
}

bool RoomMap::HasDiagonalWall(int x, int y) const { return InBounds(x, y) && diagonalWalls_[y * Width + x] != 0; }

std::uint32_t RoomMap::RouteBlockingMaskAt(int x, int y) const {
    if (!InBoundsUnsigned(x, y)) return 0;
    const auto segments = runtimeWallTiles_[y * Width + x].Segments;
    std::uint32_t mask = 0;
    if ((segments & 0x01) != 0) mask |= 0x40;
    if ((segments & 0x02) != 0) mask |= 0x01;
    if ((segments & 0x04) != 0) mask |= 0x04;
    if ((segments & 0x08) != 0) mask |= 0x10;
    return mask;
}

bool RoomMap::BlocksRouteDirection(std::uint32_t mask, int direction) {
    direction &= 7;
    if (direction != 0) {
        mask <<= (8 - direction) & 31;
        mask = (mask & 0xff) | ((mask >> 8) & 0xff);
    }
    return (mask & 1) != 0;
}

void RoomMap::Initialize(const std::optional<std::vector<std::uint8_t>>& tileFlags,
                         const std::optional<std::vector<bool>>& wallOutsideMask) {
    roomKeyWallAdjacency_.assign(static_cast<std::size_t>(Width * Height), 0);
    for (int x = 0; x < Width; x++)
        for (int y = 0; y < Height; y++) roomKeyWallAdjacency_[y * Width + x] = ComputeRoomKeyWallAdjacency(x, y);
    RoomIds.clear();
    for (const auto room : rooms_)
        if (room != NoRoom) RoomIds.push_back(room);
    std::ranges::sort(RoomIds);
    RoomIds.erase(std::unique(RoomIds.begin(), RoomIds.end()), RoomIds.end());
    HasAuthoritativeOutsideRooms = tileFlags.has_value() || Level >= 2;
    for (const auto& [room, tiles] : roomTileOrder_) {
        if (tiles.empty()) continue;
        const int firstIdx = tiles[0].second * Width + tiles[0].first;
        if (tileFlags) {
            if (((*tileFlags)[firstIdx] & 4) != 0) outsideRooms_.insert(room);
        } else if (wallOutsideMask) {
            if ((*wallOutsideMask)[firstIdx]) outsideRooms_.insert(room);
        } else if (std::ranges::any_of(tiles, [&](const Tile& t) {
                       return t.first == 0 || t.second == 0 || t.first == Width - 1 || t.second == Height - 1;
                   })) {
            outsideRooms_.insert(room);
        }
    }
}

bool RoomMap::LightControlFlag75(std::uint16_t room) const {
    if (Level != 1 || !waterGrid_) return false;
    const auto found = roomTileOrder_.find(room);
    if (found == roomTileOrder_.end() || found->second.empty()) return false;
    const auto [x, y] = found->second[0];
    return (*waterGrid_)[y * Width + x] < 0x10;
}

std::vector<RoomMap::Tile> RoomMap::TilesInRoom(std::uint16_t room) const {
    const auto found = roomTileOrder_.find(room);
    return found == roomTileOrder_.end() ? std::vector<Tile>{} : found->second;
}

int RoomMap::RoomHalfArea(std::uint16_t room, bool roomBranchFlag) const {
    int counter38 = 0;
    for (const auto& [x, y] : TilesInRoom(room)) {
        const auto input = StatisticsInputAt(x, y);
        if (!input)
            throw Base::InvalidDataException("Room " + std::to_string(room) + " contains a tile without wall statistics at (" +
                                             std::to_string(x) + ", " + std::to_string(y) + ").");
        counter38 += RoomTileStatistics::AccumulateKnown(*input, roomBranchFlag).Counter38;
    }
    return counter38 / 2;
}

std::optional<RoomWallTile> RoomMap::WallAt(int x, int y) const {
    return InBounds(x, y) ? std::optional(wallTiles_[y * Width + x]) : std::nullopt;
}

std::optional<RoomRuntimeWallCell> RoomMap::RuntimeWallAt(int x, int y) const {
    return InBounds(x, y) ? std::optional(runtimeWallTiles_[y * Width + x]) : std::nullopt;
}

std::uint8_t RoomMap::RoomKeyWallAdjacencyAt(int x, int y) const {
    return InBoundsUnsigned(x, y) ? ComputeRoomKeyWallAdjacency(x, y) : std::uint8_t{0};
}

std::uint8_t RoomMap::RoomKeyWallAdjacencyGridByteAt(int x, int y) const {
    return InBoundsUnsigned(x, y) ? roomKeyWallAdjacency_[y * Width + x] : std::uint8_t{0};
}

std::uint8_t RoomMap::ComputeRoomKeyWallAdjacency(int x, int y) const {
    const auto segments = [&](int cellX, int cellY) -> std::uint8_t {
        if (cellX < 1 || cellY < 1 || cellX >= Width - 1 || cellY >= Height - 1) return 0;
        return runtimeWallTiles_[cellY * Width + cellX].Segments;
    };

    const auto northwest = segments(x - 1, y - 1);
    const auto northeast = segments(x, y - 1);
    const auto southwest = segments(x - 1, y);
    const auto southeast = segments(x, y);
    std::uint8_t result = 0;
    if ((northwest & 0x08) != 0) result |= 0x02;
    if ((northwest & 0x20) != 0) result |= 0x10;
    if ((northeast & 0x01) != 0) result |= 0x01;
    if ((northeast & 0x10) != 0) result |= 0x80;
    if ((southwest & 0x04) != 0) result |= 0x04;
    if ((southwest & 0x10) != 0) result |= 0x20;
    if ((southeast & 0x02) != 0) result |= 0x08;
    if ((southeast & 0x20) != 0) result |= 0x40;
    return result;
}

void RoomMap::RefreshRoomKeyWallAdjacencyWindow(int x, int y) {
    const Tile window[] = {{x, y}, {x + 1, y}, {x, y + 1}, {x + 1, y + 1}};
    for (const auto& [cellX, cellY] : window)
        if (InBoundsUnsigned(cellX, cellY))
            roomKeyWallAdjacency_[cellY * Width + cellX] = ComputeRoomKeyWallAdjacency(cellX, cellY);
}

std::optional<RoomExpandedWallRecord> RoomMap::ExpandedWallAt(int x, int y) const {
    if (!InBounds(x, y)) return std::nullopt;
    const auto cell = runtimeWallTiles_[y * Width + x];
    const auto hasDiagonal = [&](int nx, int ny) {
        return InBounds(nx, ny) && (runtimeWallTiles_[ny * Width + nx].Segments & 0x30) != 0;
    };
    std::vector<std::uint8_t> bytes(44);
    Write32(bytes, 0, cell.Segments);
    Write32(bytes, 4, cell.Byte1);
    Write16(bytes, 8, cell.Word2);
    Write16(bytes, 10, cell.Word4);
    Write16(bytes, 16, cell.Word4);
    Write16(bytes, 18, cell.Word4);
    Write16(bytes, 20, cell.Word6);
    Write16(bytes, 22, cell.Word8);
    Write16(bytes, 24, cell.Word12);
    Write16(bytes, 26, cell.Word10);
    const std::uint16_t none = 0;
    Write16(bytes, 28, (cell.Segments & 0x10) != 0 ? cell.Word10 : none);
    Write16(bytes, 30, (cell.Segments & 0x10) != 0 ? cell.Word12 : none);
    Write16(bytes, 32, (cell.Segments & 0x20) != 0 ? cell.Word10 : none);
    Write16(bytes, 34, (cell.Segments & 0x20) != 0 ? cell.Word12 : none);
    const int neighbors = (hasDiagonal(x - 1, y) ? 4 : 0) | (hasDiagonal(x, y - 1) ? 8 : 0) |
                          (hasDiagonal(x, y + 1) ? 1 : 0) | (hasDiagonal(x + 1, y) ? 2 : 0);
    Write32(bytes, 40, static_cast<std::uint32_t>(0x10 | neighbors));

    const auto overlayDirection = [&](std::uint8_t value, std::uint32_t mask) {
        const int shift = std::countr_zero(mask) * 2;
        auto flags = Binary::ReadUInt32LittleEndian(Slice(bytes, 4, 4));
        flags = (flags & ~(3u << shift)) | (static_cast<std::uint32_t>(value) << shift);
        Write32(bytes, 4, flags);
    };
    if (y + 1 < Height && (runtimeWallTiles_[(y + 1) * Width + x].Segments & 2) != 0) {
        Write16(bytes, 14, runtimeWallTiles_[(y + 1) * Width + x].Word4);
        overlayDirection(static_cast<std::uint8_t>((runtimeWallTiles_[(y + 1) * Width + x].Byte1 & 0x0c) >> 2), 8);
    }
    if (x + 1 < Width && (runtimeWallTiles_[y * Width + x + 1].Segments & 1) != 0) {
        Write16(bytes, 12, runtimeWallTiles_[y * Width + x + 1].Word2);
        overlayDirection(static_cast<std::uint8_t>(runtimeWallTiles_[y * Width + x + 1].Byte1 & 3), 4);
    }
    if (const auto overlays = wallStyleOverlays_.find({x, y}); overlays != wallStyleOverlays_.end()) {
        for (const auto& [index, style] : overlays->second) Write16(bytes, 8 + index * 2, style);
        Write32(bytes, 40, Binary::ReadUInt32LittleEndian(Slice(bytes, 40, 4)) | 0x10);
    }
    return RoomExpandedWallRecord{std::move(bytes)};
}

bool RoomMap::ApplyWallStyleOverlay(int x, int y, std::uint16_t wallStyle, std::uint32_t selectedSegments,
                                    const RoomExpandedWallRecord& refreshedWall) {
    if (!ExpandedWallAt(x, y)) return false;
    WallRevision++;
    const int currentIndex = y * Width + x;
    const auto current = runtimeWallTiles_[currentIndex];
    const auto sourceSegments = refreshedWall.UInt32At(0);
    auto currentSegments = current.Segments;
    auto currentByte1 = current.Byte1;
    auto word2 = current.Word2;
    auto word4 = current.Word4;
    auto word6 = current.Word6;
    auto word8 = current.Word8;
    auto word10 = current.Word10;
    auto word12 = current.Word12;

    const auto addSegment = [&](int tileX, int tileY, std::uint8_t segment, std::optional<std::uint16_t> newWord2 = {},
                                std::optional<std::uint16_t> newWord4 = {}, std::optional<std::uint8_t> orientation = {},
                                int orientationShift = 0) {
        auto& cell = runtimeWallTiles_[tileY * Width + tileX];
        cell.Segments = static_cast<std::uint8_t>(cell.Segments | segment);
        if (newWord2) cell.Word2 = *newWord2;
        if (newWord4) cell.Word4 = *newWord4;
        if (orientation) cell.Byte1 = static_cast<std::uint8_t>(cell.Byte1 | ((*orientation & 3) << orientationShift));
    };
    // The word named by `cleared` is the one the C# zeroes.
    const auto removeSegment = [&](int tileX, int tileY, std::uint8_t segment,
                                   std::uint16_t RoomRuntimeWallCell::* cleared) {
        auto& cell = runtimeWallTiles_[tileY * Width + tileX];
        cell.Segments = static_cast<std::uint8_t>(cell.Segments & ~segment);
        cell.*cleared = 0;
    };

    // Bit 0x20 takes precedence if both diagonal segment bits are present.
    if ((sourceSegments & 0x10) != 0)
        currentSegments = 0x10;
    else
        currentSegments &= 0xef;
    if ((sourceSegments & 0x10) != 0) {
        word2 = refreshedWall.WallCategory(0x01);
        word4 = refreshedWall.WallCategory(0x10);
        word6 = refreshedWall.AdjacentWallCategory(0x01);
        word10 = refreshedWall.AdjacentWallCategory(0x10, 2);
        word12 = refreshedWall.AdjacentWallCategory(0x10, 4);
    }
    if ((sourceSegments & 0x20) != 0)
        currentSegments = 0x20;
    else
        currentSegments &= 0xdf;
    if ((sourceSegments & 0x20) != 0) {
        word2 = refreshedWall.WallCategory(0x01);
        word4 = refreshedWall.WallCategory(0x20);
        word8 = refreshedWall.AdjacentWallCategory(0x01);
        word10 = refreshedWall.AdjacentWallCategory(0x20, 1);
        word12 = refreshedWall.AdjacentWallCategory(0x20, 3);
    }

    if ((sourceSegments & 0x01) != 0) {
        currentSegments |= 0x01;
        currentByte1 |= refreshedWall.WallSideOrientation(0x01);
        word2 = refreshedWall.WallCategory(0x01);
        word6 = refreshedWall.AdjacentWallCategory(0x01);
        if (x > 0) addSegment(x - 1, y, 0x04);
    } else if ((currentSegments & 0x01) != 0) {
        currentSegments &= 0xfe;
        if (x > 0) removeSegment(x - 1, y, 0x04, &RoomRuntimeWallCell::Word12);
    }

    if ((sourceSegments & 0x02) != 0) {
        currentSegments |= 0x02;
        currentByte1 |= static_cast<std::uint8_t>(refreshedWall.WallSideOrientation(0x02) << 2);
        word4 = refreshedWall.WallCategory(0x02);
        word8 = refreshedWall.AdjacentWallCategory(0x02);
        if (y > 0) addSegment(x, y - 1, 0x08);
    } else if ((currentSegments & 0x02) != 0) {
        currentSegments &= 0xfd;
        if (y > 0) removeSegment(x, y - 1, 0x08, &RoomRuntimeWallCell::Word10);
    }

    if ((sourceSegments & 0x04) != 0) {
        currentSegments |= 0x04;
        word12 = refreshedWall.AdjacentWallCategory(0x04);
        if (x + 1 < Width) {
            const auto category = refreshedWall.WallCategory(0x04);
            const auto orientation = refreshedWall.WallSideOrientation(0x04);
            addSegment(x + 1, y, 0x01, category, {}, orientation);
        }
    } else if ((currentSegments & 0x04) != 0) {
        currentSegments &= 0xfb;
        if (x + 1 < Width) removeSegment(x + 1, y, 0x01, &RoomRuntimeWallCell::Word6);
    }

    if ((sourceSegments & 0x08) != 0) {
        currentSegments |= 0x08;
        word10 = refreshedWall.AdjacentWallCategory(0x08);
        if (y + 1 < Height) {
            const auto category = refreshedWall.WallCategory(0x08);
            const auto orientation = refreshedWall.WallSideOrientation(0x08);
            addSegment(x, y + 1, 0x02, {}, category, orientation, 2);
        }
    } else if ((currentSegments & 0x08) != 0) {
        currentSegments &= 0xf7;
        if (y + 1 < Height) removeSegment(x, y + 1, 0x02, &RoomRuntimeWallCell::Word8);
    }

    runtimeWallTiles_[currentIndex] = {currentSegments, currentByte1, word2, word4, word6, word8, word10, word12};

    auto& overlays = wallStyleOverlays_[{x, y}];
    for (int index = 0; index < 6; index++)
        if ((selectedSegments & (1u << index)) != 0) overlays[index] = wallStyle;
    RefreshRoomKeyWallAdjacencyWindow(x, y);
    return true;
}

std::optional<RoomTileStatisticsInput> RoomMap::StatisticsInputAt(int x, int y) const {
    auto walls = ExpandedWallAt(x, y);
    if (!walls) return std::nullopt;
    const std::uint8_t groundByte = waterGrid_ ? (*waterGrid_)[y * Width + x] : std::uint8_t{0xff};
    const std::uint16_t floorWord = floorGrid_ ? (*floorGrid_)[y * Width + x] : std::uint16_t{0};
    return RoomTileStatisticsInput{groundByte, floorWord, std::move(*walls)};
}

std::optional<std::pair<std::uint16_t, std::uint16_t>> RoomMap::AdjacentRoomsAtTile(int x, int y) const {
    if (!InBounds(x, y)) return std::nullopt;
    const auto diagonal = diagonalDividers_[y * Width + x];
    if ((diagonal & 0x10) != 0)
        return std::pair{RoomAtPosition(x * 16 + 1, y * 16 + 1), RoomAtPosition(x * 16 + 14, y * 16 + 14)};
    if ((diagonal & 0x20) != 0)
        return std::pair{RoomAtPosition(x * 16 + 14, y * 16 + 1), RoomAtPosition(x * 16 + 1, y * 16 + 14)};
    return std::nullopt;
}

std::uint16_t RoomMap::RoomAtPosition(int worldX, int worldY) const {
    const int x = worldX >> 4;
    const int y = worldY >> 4;
    if (!InBounds(x, y)) return NoRoom;
    auto room = RoomAt(x, y);
    if (room != NoRoom) return room;
    const auto diagonal = diagonalDividers_[y * Width + x];
    if (diagonal == 0) return NoRoom;

    const int fractionX = worldX & 0x0f;
    const int fractionY = worldY & 0x0f;
    int adjacentX, adjacentY;
    if ((diagonal & 0x10) != 0) {
        if (fractionY < 16 - fractionX) {
            adjacentX = x - 1;
            adjacentY = y - 1;
        } else {
            adjacentX = x + 1;
            adjacentY = y + 1;
        }
    } else {
        if (fractionX < fractionY) {
            adjacentX = x - 1;
            adjacentY = y + 1;
        } else {
            adjacentX = x + 1;
            adjacentY = y - 1;
        }
    }

    if (InBounds(adjacentX, y)) {
        room = RoomAt(adjacentX, y);
        if (room != NoRoom) return room;
    }
    if (InBounds(x, adjacentY)) {
        room = RoomAt(x, adjacentY);
        if (room != NoRoom) return room;
    }
    return NoRoom;
}

bool RoomMap::HasLevel(const IffFile& file, int level) {
    if (level < 1 || level > Simulation::LotGeometry::MaxSupportedStories) return false;
    const auto arry = ResourceType::Parse("Arry");
    return file.Find(arry, WallLayerId(level)) != nullptr ||
           file.Find(arry, static_cast<std::uint16_t>(WallLayerId(level) + 10)) != nullptr ||
           file.Find(arry, FloorLayerId(level)) != nullptr ||
           file.Find(arry, static_cast<std::uint16_t>(FloorLayerId(level) + 10)) != nullptr ||
           file.Find(arry, FlagsLayerId(level)) != nullptr;
}

std::vector<bool> RoomMap::ComputeWallOutsideMask(LotWalls& walls) {
    constexpr int size = LotWalls::Size;
    const Blocks blocks = [&](int x, int y, int side) {
        const auto record = walls.At(x, y);
        if ((record[0] & side) != side) return false;
        std::optional<int> style;
        if (side == 1)
            style = walls.GetStyle(x, y, 0);
        else if (side == 2)
            style = walls.GetStyle(x, y, 1);
        else if (side == 4) {
            if (x + 1 < size && (walls.At(x + 1, y)[0] & 1) != 0) style = walls.GetStyle(x + 1, y, 0);
        } else if (y + 1 < size && (walls.At(x, y + 1)[0] & 2) != 0) {
            style = walls.GetStyle(x, y + 1, 1);
        }
        return !style || !Open(*style);
    };
    const Diagonal diagonal = [&](int x, int y) {
        return (walls.At(x, y)[0] & 0x30) != 0 && !Open(walls.GetStyle(x, y, 1));
    };
    return FloodFillWallOutside(size, size, blocks, diagonal);
}

std::vector<bool> RoomMap::FloodFillWallOutside(int width, int height, const Blocks& blocks, const Diagonal& diagonal) {
    std::vector<bool> outside(static_cast<std::size_t>(width * height));
    std::deque<Tile> queue;
    for (int x = 0; x < width; x++)
        for (int y = 0; y < height; y++) {
            if ((x != 0 && y != 0 && x != width - 1 && y != height - 1) || diagonal(x, y)) continue;
            outside[y * width + x] = true;
            queue.emplace_back(x, y);
        }

    while (!queue.empty()) {
        const auto [cx, cy] = queue.front();
        queue.pop_front();
        for (const auto& [dx, dy, side] : FloodFillSides) {
            const int nx = cx + dx, ny = cy + dy;
            if (nx < 0 || ny < 0 || nx >= width || ny >= height) continue;
            const int nIdx = ny * width + nx;
            if (outside[nIdx] || diagonal(nx, ny) || blocks(cx, cy, side)) continue;
            outside[nIdx] = true;
            queue.emplace_back(nx, ny);
        }
    }

    return outside;
}

RoomMap RoomMap::Build(const IffFile& file, int level, int width, int height, bool importRuntimeWallGrid) {
    const auto arry = ResourceType::Parse("Arry");
    const auto walls = ReadWallLayerOrEmpty(file, level, width, height);
    const auto* waterChunk = file.Find(arry, WaterLayerId);
    std::optional<LotArray> groundGrid;
    if (waterChunk) groundGrid = LotArray::Read(file, *waterChunk);
    if (groundGrid && (width > groundGrid->Rows() || height > groundGrid->Width() || groundGrid->ElementSize() != 1))
        throw std::out_of_range(
            "lot is larger than the stored ground water layer or its element size is invalid (Parameter 'width')");
    const auto* floorChunk = file.Find(arry, static_cast<std::uint16_t>(FloorLayerId(level) + 10));
    if (!floorChunk) floorChunk = file.Find(arry, FloorLayerId(level));
    std::optional<LotArray> savedFloorGrid;
    if (floorChunk) savedFloorGrid = LotArray::Read(file, *floorChunk);
    if (savedFloorGrid && (width > savedFloorGrid->Rows() || height > savedFloorGrid->Width() ||
                           (savedFloorGrid->ElementSize() != 1 && savedFloorGrid->ElementSize() != 2)))
        throw std::out_of_range("lot is larger than the stored floor layer or its element size is invalid (Parameter 'width')");
    const auto& classification = level == 1 ? groundGrid : savedFloorGrid;
    if (width > walls.Rows() || height > walls.Width())
        throw std::out_of_range("lot is larger than the stored layer (Parameter 'width')");

    RoomMap map;
    map.Width = width;
    map.Height = height;
    map.Level = level;
    const auto area = static_cast<std::size_t>(width * height);
    if (groundGrid) {
        map.waterGrid_.emplace(area);
        for (int x = 0; x < width; x++)
            for (int y = 0; y < height; y++) (*map.waterGrid_)[y * width + x] = groundGrid->Element(x, y)[0];
    }
    std::optional<std::vector<std::uint8_t>> tileFlags;
    if (const auto* flagChunk = file.Find(arry, FlagsLayerId(level))) {
        const auto flagGrid = LotArray::Read(file, *flagChunk);
        if (flagGrid.ElementSize() == 1 && width <= flagGrid.Rows() && height <= flagGrid.Width()) {
            tileFlags.emplace(area);
            for (int x = 0; x < width; x++)
                for (int y = 0; y < height; y++) (*tileFlags)[y * width + x] = flagGrid.Element(x, y)[0];
        }
    }
    if (savedFloorGrid) {
        map.floorGrid_.emplace(area);
        for (int x = 0; x < width; x++)
            for (int y = 0; y < height; y++)
                (*map.floorGrid_)[y * width + x] = savedFloorGrid->ElementSize() == 2
                    ? Binary::ReadUInt16LittleEndian(savedFloorGrid->Element(x, y))
                    : savedFloorGrid->Element(x, y)[0];
    }
    const auto classify = [&](int x, int y) {
        return classification.has_value() &&
               (level == 1 ? classification->Element(x, y)[0] < 0x10 : (*map.floorGrid_)[y * width + x] != 0);
    };
    const auto record = [&](int x, int y) { return walls.Element(x, y); };
    const Blocks blocks = [&](int x, int y, int side) {
        const auto cell = record(x, y);
        if ((cell[0] & side) != side) return false;
        std::optional<int> style;
        if (side == 1)
            style = cell[2];
        else if (side == 2)
            style = cell[3];
        else if (side == 4) {
            if (x + 1 < width && (record(x + 1, y)[0] & 1) != 0) style = record(x + 1, y)[2];
        } else if (y + 1 < height && (record(x, y + 1)[0] & 2) != 0) {
            style = record(x, y + 1)[3];
        }
        return !style || !Open(*style);
    };
    const Diagonal diagonal = [&](int x, int y) { return (record(x, y)[0] & 0x30) != 0 && !Open(record(x, y)[3]); };

    map.rooms_.assign(area, NoRoom);
    const auto roomKeyBase = static_cast<std::uint16_t>((level + 0x3f) * 0x400);
    map.wallTiles_.resize(area);
    map.runtimeWallTiles_.resize(area);
    map.diagonalDividers_.resize(area);
    map.diagonalWalls_.resize(area);
    for (int x = 0; x < width; x++)
        for (int y = 0; y < height; y++) {
            const auto cell = record(x, y);
            if (cell.size() < 8) throw std::out_of_range("Index was outside the bounds of the array.");
            const int index = y * width + x;
            map.wallTiles_[index] = {cell[0], cell[1], cell[2], cell[3], cell[4], cell[5], cell[6], cell[7]};
            // SIMI chunk versions 22 and earlier omit runtime wall cells for upper levels.
            if (importRuntimeWallGrid)
                map.runtimeWallTiles_[index] = RoomRuntimeWallCell::FromSavedRecord(map.wallTiles_[index]);
            map.diagonalWalls_[index] = static_cast<std::uint8_t>(cell[0] & 0x30);
            if ((cell[0] & 0x30) != 0 && !Open(cell[3])) map.diagonalDividers_[index] = static_cast<std::uint8_t>(cell[0] & 0x30);
        }
    std::vector<bool> assigned(area);
    std::deque<Tile> queue;
    std::uint16_t next = 0;
    for (int x = 0; x < width; x++)
        for (int y = 0; y < height; y++) {
            if (assigned[y * width + x] || diagonal(x, y)) continue;
            const auto room = static_cast<std::uint16_t>(roomKeyBase | next++);
            const bool classificationClass = classify(x, y);
            std::vector<Tile> visited{{x, y}};
            assigned[y * width + x] = true;
            map.rooms_[y * width + x] = room;
            queue.emplace_back(x, y);
            while (!queue.empty()) {
                const auto [cx, cy] = queue.front();
                queue.pop_front();
                for (const auto& [dx, dy, side] : FloodFillSides) {
                    const int nx = cx + dx, ny = cy + dy;
                    if (nx < 0 || ny < 0 || nx >= width || ny >= height) continue;
                    if (assigned[ny * width + nx] || diagonal(nx, ny) || classify(nx, ny) != classificationClass ||
                        blocks(cx, cy, side))
                        continue;
                    assigned[ny * width + nx] = true;
                    map.rooms_[ny * width + nx] = room;
                    visited.emplace_back(nx, ny);
                    queue.emplace_back(nx, ny);
                }
            }
            if (!map.roomTileOrder_.try_emplace(room, std::move(visited)).second)
                throw std::invalid_argument("An item with the same key has already been added.");
        }
    std::optional<std::vector<bool>> wallOutsideMask;
    if (!tileFlags) wallOutsideMask = FloodFillWallOutside(width, height, blocks, diagonal);
    map.RoomCount = next;
    map.Initialize(tileFlags, wallOutsideMask);
    return map;
}

LotArray RoomMap::ReadWallLayerOrEmpty(const IffFile& file, int level, int width, int height) {
    const auto arry = ResourceType::Parse("Arry");
    const auto baseId = WallLayerId(level);
    if (const auto* baseChunk = file.Find(arry, baseId)) return LotArray::Read(file, *baseChunk);
    if (const auto* advChunk = file.Find(arry, static_cast<std::uint16_t>(baseId + 10))) {
        const auto adv = LotArray::Read(file, *advChunk);
        if (adv.ElementSize() == LotWalls::AdvancedRecordSize) {
            std::vector<std::uint8_t> converted(static_cast<std::size_t>(adv.Rows() * adv.Width() * LotWalls::RecordSize));
            for (int r = 0; r < adv.Rows(); r++)
                for (int c = 0; c < adv.Width(); c++) {
                    const auto src = adv.Element(r, c);
                    const auto dst = static_cast<std::size_t>((r * adv.Width() + c) * LotWalls::RecordSize);
                    converted[dst] = src[0];
                    converted[dst + 1] = src[1];
                    converted[dst + 2] = src[2];
                    converted[dst + 3] = src[4];
                    for (int p = 0; p < 4; p++) converted[dst + 4 + p] = src[6 + p * 2];
                }
            return LotArray::Read(file, IffChunk(arry, baseId, 0, "", 0,
                                                 LotArray::CreateEmpty(adv.Rows(), adv.Width(), LotWalls::RecordSize)
                                                     .ToChunkData(converted, LotWalls::RecordSize)));
        }
    }
    if (level >= 2)
        return LotArray::CreateEmpty(std::max(width, LotWalls::Size), std::max(height, LotWalls::Size), LotWalls::RecordSize);
    throw ResourceFormatException(file.Source(), std::nullopt, 0, "no lot layer " + std::to_string(baseId));
}

}  // namespace SimsEngine::World
