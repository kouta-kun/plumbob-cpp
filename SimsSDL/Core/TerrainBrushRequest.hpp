#pragma once

// TerrainBrushRequest.cs: the modes of the terrain brush, the gesture that collects a drag, and the architecture
// commands sent to the server. `Payload` is the dictionary the C# sends; the JSON member names are its keys.
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "Base/Json.hpp"
#include "SimsSDL/Core/BuildBrushes.hpp"
#include "SimsSDL/Core/LotScene.hpp"

namespace SimsSDL {

enum class TerrainBrushMode { Lower, Level, Raise, Grass };

// TerrainBrushModeExtensions. Throw Base::ArgumentOutOfRangeException for a value outside the enum.
std::string Label(TerrainBrushMode mode);
std::string RawValue(TerrainBrushMode mode);

enum class ConstructionHistoryAction { Undo, Redo };

std::string RawValue(ConstructionHistoryAction action);

struct ArchitectureCommandRequest {
    std::string Command;
    int X = 0, Y = 0, Level = 0, X2 = 0, Y2 = 0;
    std::uint16_t Pattern = 0, Style = 0;

    // The same members as an object, in the order the C# writes them.
    Base::Json Payload() const;
    friend bool operator==(const ArchitectureCommandRequest&, const ArchitectureCommandRequest&) = default;
};

namespace TerrainHeightDrag {

constexpr double SceneUnitsPerHeightLevel = 0.75;

// Throws ContentError for a position that is not finite or a mode other than raise or lower.
std::int16_t Delta(double startY, double endY, double viewportScale, TerrainBrushMode mode);

}  // namespace TerrainHeightDrag

class TerrainBrushGesture {
public:
    const std::optional<GroundTile>& Start() const { return start_; }
    const std::optional<GroundTile>& End() const { return end_; }
    const std::vector<GroundTile>& Samples() const { return samples_; }

    void Begin(GroundTile tile);
    void Move(GroundTile tile);
    std::vector<GroundTile> DrainPendingGrassSamples();
    void Cancel();

    ArchitectureCommandRequest Finish(TerrainBrushMode mode, int level, const LotScene& scene,
                                      std::optional<std::int16_t> heightDelta = std::nullopt,
                                      std::int16_t grassStep = -32, bool smooth = false);
    std::vector<ArchitectureCommandRequest> FinishStroke(TerrainBrushMode mode, int level, const LotScene& scene,
                                                         std::optional<std::int16_t> heightDelta = std::nullopt,
                                                         std::int16_t grassStep = -32, bool smooth = false);

private:
    static std::vector<GroundTile> Rasterize(GroundTile start, GroundTile end);

    std::optional<GroundTile> start_, end_;
    std::vector<GroundTile> samples_;
    std::set<GroundTile> visited_;
    int flushedGrassCount_ = 0;
};

namespace TerrainBrushRequest {

std::vector<ArchitectureCommandRequest> MakeStroke(TerrainBrushMode mode, GroundTile start,
                                                   const std::optional<GroundTile>& end,
                                                   const std::vector<GroundTile>& samples, int level,
                                                   const LotScene& scene,
                                                   std::optional<std::int16_t> heightDelta = std::nullopt,
                                                   std::int16_t grassStep = -32, bool smooth = false);

// `smooth` has no default here so that a call without `stories` picks the overload below.
ArchitectureCommandRequest MakeLiveRaise(TerrainBrushMode mode, GroundTile vertex, std::uint8_t baseHeight, int level,
                                         int lotWidth, int lotHeight, int stories, std::int16_t heightDelta,
                                         bool smooth);

// Stories is LotScene::MaxSupportedStories.
ArchitectureCommandRequest MakeLiveRaise(TerrainBrushMode mode, GroundTile vertex, std::uint8_t baseHeight, int level,
                                         int lotWidth, int lotHeight, std::int16_t heightDelta, bool smooth = false);

ArchitectureCommandRequest Make(TerrainBrushMode mode, GroundTile start, const std::optional<GroundTile>& end,
                                int level, const LotScene& scene,
                                std::optional<std::int16_t> heightDelta = std::nullopt, std::int16_t grassStep = -32,
                                bool smooth = false);

}  // namespace TerrainBrushRequest

}  // namespace SimsSDL
