#pragma once

#include <utility>

#include "Base/Numerics.hpp"
#include "SimsSimulation/SceneDepth.hpp"

namespace SimsSimulation {

class LotCamera {
public:
    LotCamera(int orientation, int lotWidth, int lotHeight)
        : orientation_(((orientation % 4) + 4) % 4), lotWidth_(lotWidth), lotHeight_(lotHeight) {}

    int Orientation() const { return orientation_; }
    int LotWidth() const { return lotWidth_; }
    int LotHeight() const { return lotHeight_; }

    Base::Vector2 CameraPoint(float x, float y) const {
        const float w = static_cast<float>(lotWidth_);
        const float h = static_cast<float>(lotHeight_);
        switch (orientation_) {
            case 0: return {x, y};
            case 1: return {h - y, x};
            case 2: return {w - x, h - y};
            default: return {y, w - x};
        }
    }
    std::pair<int, int> SourceTile(int x, int y) const {
        switch (orientation_) {
            case 0: return {x, y};
            case 1: return {y, lotHeight_ - 1 - x};
            case 2: return {lotWidth_ - 1 - x, lotHeight_ - 1 - y};
            default: return {lotWidth_ - 1 - y, x};
        }
    }
    int SourceWallDirection(int cameraDirection) const { return (cameraDirection - orientation_ + 4) % 4; }
    Base::Vector2 SourcePoint(float x, float y) const {
        const float w = static_cast<float>(lotWidth_);
        const float h = static_cast<float>(lotHeight_);
        switch (orientation_) {
            case 0: return {x, y};
            case 1: return {y, h - x};
            case 2: return {w - x, h - y};
            default: return {w - y, x};
        }
    }
    Base::Vector2 SourceVector(float x, float y) const {
        switch (orientation_) {
            case 0: return {x, y};
            case 1: return {y, -x};
            case 2: return {-x, -y};
            default: return {-y, x};
        }
    }
    Base::Vector2 ProjectCamera(float x, float y, float altitudePixels = 0) const {
        return {(x - y) * 32 + 34, (x + y) * 16 + 158 - altitudePixels};
    }
    Base::Vector3 CameraNormal(Base::Vector3 normal) const {
        switch (orientation_) {
            case 0: return normal;
            case 1: return {-normal.Z, normal.Y, normal.X};
            case 2: return {-normal.X, normal.Y, -normal.Z};
            default: return {normal.Z, normal.Y, -normal.X};
        }
    }
    Base::Vector2 Project(float x, float y, float altitudePixels = 0) const {
        const auto point = CameraPoint(x, y);
        return {(point.X - point.Y) * 32 + 34, (point.X + point.Y) * 16 + 158 - altitudePixels};
    }
    float DepthOrder(float x, float y) const {
        const auto point = CameraPoint(x, y);
        return point.X + point.Y;
    }
    float DepthOrderCamera(float x, float y) const { return x + y; }
    Base::Vector2 TexturePoint(float u, float v) const {
        switch (orientation_) {
            case 0: return {u, v};
            case 1: return {v, 1 - u};
            case 2: return {1 - u, 1 - v};
            default: return {1 - v, u};
        }
    }
    int RotateJunction(int flags) const {
        const int lower = (flags & 15) << orientation_;
        const int upper = (flags & 240) << orientation_;
        return (lower & 15) | (lower >> 4) | ((upper | upper >> 4) & 240);
    }
    int UnrotateJunction(int flags) const { return LotCamera((4 - orientation_) % 4, lotWidth_, lotHeight_).RotateJunction(flags); }
    int CameraJunction(int flags) const {
        const int shift = (4 - orientation_) % 4;
        const int lower = (flags & 15) << shift;
        const int upper = (flags & 240) << shift;
        return (lower & 15) | (lower >> 4) | ((upper | upper >> 4) & 240);
    }
    float Depth(float x, float y, float altitude) const {
        const auto point = CameraPoint(x, y);
        return SceneDepth::Project(point.X, point.Y, altitude);
    }
    float DepthCamera(float x, float y, float altitude) const { return SceneDepth::Project(x, y, altitude); }
    std::pair<float, float> SpriteDepth(float x, float y, float altitude) const {
        const auto point = CameraPoint(x, y);
        return SceneDepth::Sprite(point.X, point.Y, altitude);
    }
    std::pair<float, float> SpriteDepthCamera(float x, float y, float altitude) const { return SceneDepth::Sprite(x, y, altitude); }

private:
    int orientation_;
    int lotWidth_;
    int lotHeight_;
};

}  // namespace SimsSimulation
