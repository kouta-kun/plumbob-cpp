#pragma once

// SceneModels.cs: the camera, the lighting table and the small descriptors. SceneAnimation, AudioEvent and
// PositionalSound come with the live lot.
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "SimsSDL/Core/GeometryAndJsonPrimitives.hpp"

namespace SimsSDL {

enum class LotCamera { TopLeft = 0, TopRight = 1, BottomRight = 2, BottomLeft = 3 };

inline Base::Vector2 CameraPoint(LotCamera camera, Base::Vector2 point, Base::Vector2 lotSize) {
    switch (camera) {
        case LotCamera::TopRight: return {lotSize.Y - point.Y, point.X};
        case LotCamera::BottomRight: return {lotSize.X - point.X, lotSize.Y - point.Y};
        case LotCamera::BottomLeft: return {point.Y, lotSize.X - point.X};
        default: return point;
    }
}

inline Base::Vector2 LotPoint(LotCamera camera, Base::Vector2 point, Base::Vector2 lotSize) {
    switch (camera) {
        case LotCamera::TopRight: return {point.Y, lotSize.Y - point.X};
        case LotCamera::BottomRight: return {lotSize.X - point.X, lotSize.Y - point.Y};
        case LotCamera::BottomLeft: return {lotSize.X - point.Y, point.X};
        default: return point;
    }
}

inline Base::Vector2 ProjectedPoint(LotCamera camera, Base::Vector2 point, Base::Vector2 lotSize, float altitude = 0) {
    const auto c = CameraPoint(camera, point, lotSize);
    return {(c.X - c.Y) * 32.0f + 34.0f, (c.X + c.Y) * 16.0f + 158.0f - altitude};
}

inline std::pair<int, int> SourceTile(LotCamera camera, std::pair<int, int> tile, std::pair<int, int> lotSize) {
    const auto [x, y] = tile;
    switch (camera) {
        case LotCamera::TopRight: return {y, lotSize.second - 1 - x};
        case LotCamera::BottomRight: return {lotSize.first - 1 - x, lotSize.second - 1 - y};
        case LotCamera::BottomLeft: return {lotSize.first - 1 - y, x};
        default: return tile;
    }
}

struct SceneLighting {
    struct RGB {
        std::uint8_t R = 0, G = 0, B = 0;
        Base::Vector4 Multiplier() const { return {R / 255.0f, G / 255.0f, B / 255.0f, 1.0f}; }
    };
    struct Room {
        int Id = 0;
        bool Outside = false;
        int Ambient = 0, Daylight = 0;
        std::uint8_t R = 0, G = 0, B = 0;
        Base::Vector4 Multiplier() const { return {R / 255.0f, G / 255.0f, B / 255.0f, 1.0f}; }
    };
    // X/Y in medium-zoom pixels; Toward = depth in camera projection units.
    struct Light {
        float X = 0, Y = 0, Toward = 0;
        int Strength = 0, Level = 0;
        bool Fire = false;
    };
    // Lot tile coordinates (includes components on both sides of the wall).
    struct Window {
        int X = 0, Y = 0, Level = 0;
        int Side = -1;
    };

    RGB Outside;
    std::vector<Room> Rooms;
    std::optional<int> Minutes;
    std::optional<int> Phase;
    std::optional<std::vector<Light>> Lights;
    std::optional<std::vector<Window>> Windows;
    std::optional<RGB> Backdrop;

    static constexpr int PoolAttachmentRoom = 65534;

    void Validate() const {
        if (Rooms.empty() || Rooms.size() > 65535) throw ContentError("Invalid room lighting table");
        for (std::size_t i = 0; i < Rooms.size(); i++) {
            const auto& room = Rooms[i];
            if (room.Id != static_cast<int>(i) || room.Ambient < 0 || room.Ambient > 100 || room.Daylight < 0 ||
                room.Daylight > 100)
                throw ContentError("Invalid room lighting table");
        }
    }

    Base::Vector4 Multiplier(std::optional<int> room) const {
        const Base::Vector4 one{1, 1, 1, 1};
        if (!room || *room == 65535) return one;
        const int index = *room;
        const int count = static_cast<int>(Rooms.size());
        if (index == PoolAttachmentRoom)
            return Phase.value_or(0) == 0 ? one
                                          : Base::Vector4{204.0f / 255.0f, 204.0f / 255.0f, 204.0f / 255.0f, 1.0f};
        if (index == 255 && index >= count) return Outside.Multiplier();
        if (index < 0 || index >= count) return one;
        return Rooms[static_cast<std::size_t>(index)].Multiplier();
    }

    void ValidateRoom(std::optional<int> room) const {
        // Outdoor tiles use index 255, no-room sentinels use 65535, and pools use 65534.
        if (room && *room != 255 && *room != PoolAttachmentRoom && *room != 65535 &&
            (*room < 0 || *room >= static_cast<int>(Rooms.size())))
            throw ContentError("Material references missing room lighting");
    }
};

struct OverheadFeedbackDescriptor {
    std::int16_t ObjectID = 0;
    std::string Kind, Text;
    std::uint32_t BackgroundRgb = 0, ForegroundRgb = 0;
    int Delta = 0;
    float X = 0, Y = 0;
    int Level = 0, StackIndex = 0, RemainingTicks = 0;
};

struct SkillMeterDescriptor {
    std::int16_t ObjectID = 0;
    int SpriteId = 0, ProgressTenths = 0;
    float X = 0, Y = 0;
    int Level = 0;
};

}  // namespace SimsSDL
