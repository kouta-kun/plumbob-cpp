#pragma once

// System.Numerics, as far as the engine uses it. Same conventions: row vectors, float components.
namespace Base {

struct Vector2 {
    float X = 0;
    float Y = 0;
    friend bool operator==(const Vector2&, const Vector2&) = default;
};

struct Vector3 {
    float X = 0;
    float Y = 0;
    float Z = 0;
    friend bool operator==(const Vector3&, const Vector3&) = default;
};

struct Vector4 {
    float X = 0;
    float Y = 0;
    float Z = 0;
    float W = 0;
    friend bool operator==(const Vector4&, const Vector4&) = default;
};

struct Quaternion {
    float X = 0;
    float Y = 0;
    float Z = 0;
    float W = 0;
    friend bool operator==(const Quaternion&, const Quaternion&) = default;
};

}  // namespace Base
