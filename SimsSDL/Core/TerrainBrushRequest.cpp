#include "Base/FloatClass.hpp"
#include "SimsSDL/Core/TerrainBrushRequest.hpp"

#include <algorithm>
#include <cmath>

#include "Base/Exceptions.hpp"

namespace SimsSDL {

std::string Label(TerrainBrushMode mode) {
    switch (mode) {
        case TerrainBrushMode::Lower: return "Lower terrain";
        case TerrainBrushMode::Level: return "Level terrain";
        case TerrainBrushMode::Raise: return "Raise terrain";
        case TerrainBrushMode::Grass: return "Grass";
    }
    throw Base::ArgumentOutOfRangeException("mode");
}

std::string RawValue(TerrainBrushMode mode) {
    switch (mode) {
        case TerrainBrushMode::Lower: return "lower";
        case TerrainBrushMode::Level: return "level";
        case TerrainBrushMode::Raise: return "raise";
        case TerrainBrushMode::Grass: return "grass";
    }
    throw Base::ArgumentOutOfRangeException("mode");
}

std::string RawValue(ConstructionHistoryAction action) {
    switch (action) {
        case ConstructionHistoryAction::Undo: return "undo";
        case ConstructionHistoryAction::Redo: return "redo";
    }
    throw Base::ArgumentOutOfRangeException("action");
}

Base::Json ArchitectureCommandRequest::Payload() const {
    return Base::Json::Object({{"command", Command},
                               {"x", X},
                               {"y", Y},
                               {"level", Level},
                               {"x2", X2},
                               {"y2", Y2},
                               {"pattern", static_cast<unsigned>(Pattern)},
                               {"style", static_cast<unsigned>(Style)}});
}

std::int16_t TerrainHeightDrag::Delta(double startY, double endY, double viewportScale, TerrainBrushMode mode) {
    if (!Base::IsFinite(startY) || !Base::IsFinite(endY) || !Base::IsFinite(viewportScale) || viewportScale <= 0)
        throw ContentError("Terrain height drag requires finite screen positions and viewport scale");

    const double heightLevels = std::round((startY - endY) / (viewportScale * SceneUnitsPerHeightLevel));
    if (!Base::IsFinite(heightLevels)) throw ContentError("Terrain height drag is outside the supported range");

    double direction;
    switch (mode) {
        case TerrainBrushMode::Raise: direction = 1.0; break;
        case TerrainBrushMode::Lower: direction = -1.0; break;
        default: throw ContentError("Height delta is only valid for raise or lower gestures");
    }

    return static_cast<std::int16_t>(std::min(32767.0, std::max(-32768.0, heightLevels * direction)));
}

void TerrainBrushGesture::Begin(GroundTile tile) {
    start_ = tile;
    end_ = tile;
    samples_.clear();
    samples_.push_back(tile);
    visited_.clear();
    visited_.insert(tile);
    flushedGrassCount_ = 0;
}

void TerrainBrushGesture::Move(GroundTile tile) {
    if (!start_) return;

    end_ = tile;
    if (samples_.empty()) return;

    const GroundTile previous = samples_.back();
    if (previous == tile) return;

    const auto points = Rasterize(previous, tile);
    for (std::size_t i = 1; i < points.size(); i++) {
        const GroundTile point = points[i];
        if (visited_.insert(point).second) samples_.push_back(point);
    }
}

std::vector<GroundTile> TerrainBrushGesture::DrainPendingGrassSamples() {
    if (!start_) return {};

    std::vector<GroundTile> pending(samples_.begin() + flushedGrassCount_, samples_.end());
    flushedGrassCount_ = static_cast<int>(samples_.size());
    return pending;
}

void TerrainBrushGesture::Cancel() {
    start_.reset();
    end_.reset();
    samples_.clear();
    visited_.clear();
    flushedGrassCount_ = 0;
}

ArchitectureCommandRequest TerrainBrushGesture::Finish(TerrainBrushMode mode, int level, const LotScene& scene,
                                                       std::optional<std::int16_t> heightDelta,
                                                       std::int16_t grassStep, bool smooth) {
    if (!start_) throw ContentError("Terrain gesture has no start tile");

    const GroundTile start = *start_;
    const auto end = end_;
    start_.reset();
    end_.reset();
    flushedGrassCount_ = 0;
    return TerrainBrushRequest::Make(mode, start, end, level, scene, heightDelta, grassStep, smooth);
}

std::vector<ArchitectureCommandRequest> TerrainBrushGesture::FinishStroke(TerrainBrushMode mode, int level,
                                                                          const LotScene& scene,
                                                                          std::optional<std::int16_t> heightDelta,
                                                                          std::int16_t grassStep, bool smooth) {
    if (!start_) throw ContentError("Terrain gesture has no start tile");

    const GroundTile start = *start_;
    const auto end = end_;
    const std::vector<GroundTile> samples = samples_;
    const int flushedGrassCount = flushedGrassCount_;
    start_.reset();
    end_.reset();
    samples_.clear();
    visited_.clear();
    flushedGrassCount_ = 0;

    if (mode == TerrainBrushMode::Grass && flushedGrassCount > 0) {
        if (static_cast<std::size_t>(flushedGrassCount) >= samples.size()) return {};

        const std::vector<GroundTile> remaining(samples.begin() + flushedGrassCount, samples.end());
        return TerrainBrushRequest::MakeStroke(TerrainBrushMode::Grass, start, end, remaining, level, scene,
                                               heightDelta, grassStep, smooth);
    }

    return TerrainBrushRequest::MakeStroke(mode, start, end, samples, level, scene, heightDelta, grassStep, smooth);
}

std::vector<GroundTile> TerrainBrushGesture::Rasterize(GroundTile start, GroundTile end) {
    int x = start.X;
    int y = start.Y;
    const int dx = std::abs(end.X - start.X);
    const int sx = start.X < end.X ? 1 : -1;
    const int dy = -std::abs(end.Y - start.Y);
    const int sy = start.Y < end.Y ? 1 : -1;
    int error = dx + dy;
    std::vector<GroundTile> result{start};

    while (x != end.X || y != end.Y) {
        const int twice = 2 * error;
        if (twice >= dy) {
            error += dy;
            x += sx;
        }

        if (twice <= dx) {
            error += dx;
            y += sy;
        }

        result.push_back(GroundTile(x, y));
    }
    return result;
}

namespace TerrainBrushRequest {

namespace {

ArchitectureCommandRequest MakeRaiseCommand(GroundTile vertex, int currentHeight, int level, std::int16_t heightDelta,
                                            bool smooth) {
    const int target = std::min(64, std::max(0, currentHeight + heightDelta));
    return ArchitectureCommandRequest{"TERRAIN_RAISE",
                                      vertex.X,
                                      vertex.Y,
                                      level,
                                      0,
                                      0,
                                      static_cast<std::uint16_t>(smooth ? 1 : 0),
                                      static_cast<std::uint16_t>(static_cast<std::int16_t>(target))};
}

}  // namespace

std::vector<ArchitectureCommandRequest> MakeStroke(TerrainBrushMode mode, GroundTile start,
                                                   const std::optional<GroundTile>& end,
                                                   const std::vector<GroundTile>& samples, int level,
                                                   const LotScene& scene, std::optional<std::int16_t> heightDelta,
                                                   std::int16_t grassStep, bool smooth) {
    switch (mode) {
        case TerrainBrushMode::Level: return {Make(mode, start, end, level, scene, heightDelta, grassStep, smooth)};

        case TerrainBrushMode::Raise:
        case TerrainBrushMode::Lower:
            if (!heightDelta) throw ContentError("Terrain raise or lower requires a vertical drag delta");
            return {Make(mode, start, std::nullopt, level, scene, heightDelta, grassStep, smooth)};

        case TerrainBrushMode::Grass: {
            const std::vector<GroundTile> single{start};
            const std::vector<GroundTile>& points = samples.empty() ? single : samples;
            if (!scene.LotWidth || !scene.LotHeight ||
                points.size() > static_cast<std::size_t>(*scene.LotWidth * *scene.LotHeight))
                throw ContentError("Terrain stroke exceeds the lot tile count");

            std::vector<ArchitectureCommandRequest> requests;
            requests.reserve(points.size());
            for (const GroundTile& point : points)
                requests.push_back(Make(mode, point, std::nullopt, level, scene, heightDelta, grassStep, smooth));
            return requests;
        }
    }
    throw Base::ArgumentOutOfRangeException("mode");
}

ArchitectureCommandRequest MakeLiveRaise(TerrainBrushMode mode, GroundTile vertex, std::uint8_t baseHeight, int level,
                                         int lotWidth, int lotHeight, int stories, std::int16_t heightDelta,
                                         bool smooth) {
    if (mode != TerrainBrushMode::Raise && mode != TerrainBrushMode::Lower)
        throw ContentError("Live terrain raise requires raise or lower brush mode");

    if (lotWidth <= 0 || lotHeight <= 0 || stories < 1 || level < 1 || level > stories || vertex.X < 0 ||
        vertex.X >= lotWidth || vertex.Y < 0 || vertex.Y >= lotHeight)
        throw ContentError("Terrain edit requires valid lot dimensions, level, and vertex");

    return MakeRaiseCommand(vertex, baseHeight, level, heightDelta, smooth);
}

ArchitectureCommandRequest MakeLiveRaise(TerrainBrushMode mode, GroundTile vertex, std::uint8_t baseHeight, int level,
                                         int lotWidth, int lotHeight, std::int16_t heightDelta, bool smooth) {
    return MakeLiveRaise(mode, vertex, baseHeight, level, lotWidth, lotHeight, LotScene::MaxSupportedStories,
                         heightDelta, smooth);
}

ArchitectureCommandRequest Make(TerrainBrushMode mode, GroundTile start, const std::optional<GroundTile>& end,
                                int level, const LotScene& scene, std::optional<std::int16_t> heightDelta,
                                std::int16_t grassStep, bool smooth) {
    const int maxStories = scene.Stories.value_or(LotScene::MaxSupportedStories);
    if (!scene.LotWidth || !scene.LotHeight || *scene.LotWidth <= 0 || *scene.LotHeight <= 0 || level < 1 ||
        level > maxStories || start.X < 0 || start.X >= *scene.LotWidth || start.Y < 0 ||
        start.Y >= *scene.LotHeight || !scene.TerrainHeights ||
        scene.TerrainHeights->size() != static_cast<std::size_t>(*scene.LotWidth * *scene.LotHeight))
        throw ContentError("Terrain edit requires a valid lot height grid and start tile");
    const int width = *scene.LotWidth, height = *scene.LotHeight;

    const int startIndex = start.Y * width + start.X;
    const std::int16_t currentHeight = (*scene.TerrainHeights)[static_cast<std::size_t>(startIndex)];
    const std::uint16_t encodedPattern = smooth ? 1 : 0;

    switch (mode) {
        case TerrainBrushMode::Raise:
        case TerrainBrushMode::Lower:
            if (!heightDelta) throw ContentError("Terrain raise or lower requires a vertical drag delta");
            return MakeRaiseCommand(start, currentHeight, level, *heightDelta, smooth);

        case TerrainBrushMode::Level: {
            if (!end || end->X < 0 || end->X >= width || end->Y < 0 || end->Y >= height)
                throw ContentError("Terrain flatten requires an end tile inside the lot");

            const int left = std::min(start.X, end->X);
            const int top = std::min(start.Y, end->Y);
            const int right = std::max(start.X, end->X);
            const int bottom = std::max(start.Y, end->Y);
            return ArchitectureCommandRequest{"TERRAIN_FLATTEN", left,  top, level, right - left, bottom - top,
                                              encodedPattern,    static_cast<std::uint16_t>(currentHeight)};
        }

        case TerrainBrushMode::Grass:
            return ArchitectureCommandRequest{"GRASS_DOT", start.X, start.Y, level, 0, 0,
                                              static_cast<std::uint16_t>(grassStep), 0};
    }
    throw Base::ArgumentOutOfRangeException("mode");
}

}  // namespace TerrainBrushRequest

}  // namespace SimsSDL
