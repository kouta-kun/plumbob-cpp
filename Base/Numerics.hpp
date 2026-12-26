#pragma once

#include <cmath>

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

// a * b + c, fused as .NET does on x64. The PS2 has no fused operation: newlib's fmaf computes it in software double,
// at six calls each, so there the two float operations are rounded separately (the low bit can differ).
inline float MulAdd(float a, float b, float c) {
#ifdef _EE
    return a * b + c;
#else
    return std::fma(a, b, c);
#endif
}

// ---- System.Numerics operations. Written as plain scalar code in the same evaluation order as .NET; the `leaf`
// oracle mode checks them against the real thing.

inline Vector2 operator+(Vector2 a, Vector2 b) { return {a.X + b.X, a.Y + b.Y}; }
inline Vector2 operator-(Vector2 a, Vector2 b) { return {a.X - b.X, a.Y - b.Y}; }
inline Vector2 operator*(Vector2 a, float s) { return {a.X * s, a.Y * s}; }
inline Vector2 operator*(float s, Vector2 a) { return a * s; }
inline Vector2 operator/(Vector2 a, float s) { return {a.X / s, a.Y / s}; }
inline float Dot(Vector2 a, Vector2 b) { return a.X * b.X + a.Y * b.Y; }
inline float LengthSquared(Vector2 a) { return Dot(a, a); }
inline float Length(Vector2 a) { return std::sqrt(LengthSquared(a)); }
inline float DistanceSquared(Vector2 a, Vector2 b) { return LengthSquared(a - b); }
inline float Distance(Vector2 a, Vector2 b) { return std::sqrt(DistanceSquared(a, b)); }
inline Vector2 Normalize(Vector2 a) {
    const float length = Length(a);
    return {a.X / length, a.Y / length};
}

inline Vector3 operator+(Vector3 a, Vector3 b) { return {a.X + b.X, a.Y + b.Y, a.Z + b.Z}; }
inline Vector3 operator-(Vector3 a, Vector3 b) { return {a.X - b.X, a.Y - b.Y, a.Z - b.Z}; }
inline Vector3 operator-(Vector3 a) { return {-a.X, -a.Y, -a.Z}; }
inline Vector3 operator*(Vector3 a, float s) { return {a.X * s, a.Y * s, a.Z * s}; }
inline Vector3 operator*(float s, Vector3 a) { return a * s; }
inline Vector3 operator/(Vector3 a, float s) { return {a.X / s, a.Y / s, a.Z / s}; }
inline float Dot(Vector3 a, Vector3 b) { return a.X * b.X + a.Y * b.Y + a.Z * b.Z; }
inline float LengthSquared(Vector3 a) { return Dot(a, a); }
inline float Length(Vector3 a) { return std::sqrt(LengthSquared(a)); }
inline float DistanceSquared(Vector3 a, Vector3 b) { return LengthSquared(a - b); }
inline float Distance(Vector3 a, Vector3 b) { return std::sqrt(DistanceSquared(a, b)); }
inline Vector3 Normalize(Vector3 a) { return a / Length(a); }
inline Vector3 Cross(Vector3 a, Vector3 b) {
    return {MulAdd(-a.Z, b.Y, a.Y * b.Z), MulAdd(-a.X, b.Z, a.Z * b.X), MulAdd(-a.Y, b.X, a.X * b.Y)};
}
inline Vector3 Lerp(Vector3 a, Vector3 b, float amount) {
    return {MulAdd(a.X, 1.0f - amount, b.X * amount), MulAdd(a.Y, 1.0f - amount, b.Y * amount), MulAdd(a.Z, 1.0f - amount, b.Z * amount)};
}

// .NET 9 vectorises Quaternion.Multiply; the terms are added in its order.
inline Quaternion operator*(Quaternion a, Quaternion b) {
    return {b.X * a.W + b.W * a.X + b.Z * a.Y - b.Y * a.Z, b.Y * a.W - b.Z * a.X + b.W * a.Y + b.X * a.Z,
            b.Z * a.W + b.Y * a.X - b.X * a.Y + b.W * a.Z, b.W * a.W - b.X * a.X - b.Y * a.Y - b.Z * a.Z};
}
inline Quaternion Conjugate(Quaternion q) { return {-q.X, -q.Y, -q.Z, q.W}; }
// Summed in pairs, as the vector dot product is.
inline float Dot(Quaternion a, Quaternion b) { return (a.X * b.X + a.Y * b.Y) + (a.Z * b.Z + a.W * b.W); }
inline float LengthSquared(Quaternion q) { return Dot(q, q); }
inline float Length(Quaternion q) { return std::sqrt(LengthSquared(q)); }
inline Quaternion Normalize(Quaternion q) {
    const float length = Length(q);
    return {q.X / length, q.Y / length, q.Z / length, q.W / length};
}

// Row-major with row vectors, as in .NET.
struct Matrix4x4 {
    float M11 = 1, M12 = 0, M13 = 0, M14 = 0;
    float M21 = 0, M22 = 1, M23 = 0, M24 = 0;
    float M31 = 0, M32 = 0, M33 = 1, M34 = 0;
    float M41 = 0, M42 = 0, M43 = 0, M44 = 1;

    static Matrix4x4 Identity() { return {}; }
    static Matrix4x4 CreateTranslation(Vector3 p) {
        Matrix4x4 m;
        m.M41 = p.X;
        m.M42 = p.Y;
        m.M43 = p.Z;
        return m;
    }
    static Matrix4x4 CreateScale(Vector3 s) {
        Matrix4x4 m;
        m.M11 = s.X;
        m.M22 = s.Y;
        m.M33 = s.Z;
        return m;
    }
    static Matrix4x4 CreateScale(float s) { return CreateScale(Vector3{s, s, s}); }
    static Matrix4x4 CreateRotationX(float radians) {
        const float c = std::cos(radians);
        const float s = std::sin(radians);
        Matrix4x4 m;
        m.M22 = c;
        m.M23 = s;
        m.M32 = -s;
        m.M33 = c;
        return m;
    }
    static Matrix4x4 CreateRotationY(float radians) {
        const float c = std::cos(radians);
        const float s = std::sin(radians);
        Matrix4x4 m;
        m.M11 = c;
        m.M13 = -s;
        m.M31 = s;
        m.M33 = c;
        return m;
    }
    static Matrix4x4 CreateRotationZ(float radians) {
        const float c = std::cos(radians);
        const float s = std::sin(radians);
        Matrix4x4 m;
        m.M11 = c;
        m.M12 = s;
        m.M21 = -s;
        m.M22 = c;
        return m;
    }
    static Matrix4x4 CreateFromQuaternion(Quaternion q) {
        const float xx = q.X * q.X, yy = q.Y * q.Y, zz = q.Z * q.Z;
        const float xy = q.X * q.Y, wz = q.Z * q.W, xz = q.Z * q.X;
        const float wy = q.Y * q.W, yz = q.Y * q.Z, wx = q.X * q.W;
        Matrix4x4 m;
        m.M11 = 1.0f - 2.0f * (yy + zz);
        m.M12 = 2.0f * (xy + wz);
        m.M13 = 2.0f * (xz - wy);
        m.M21 = 2.0f * (xy - wz);
        m.M22 = 1.0f - 2.0f * (zz + xx);
        m.M23 = 2.0f * (yz + wx);
        m.M31 = 2.0f * (xz + wy);
        m.M32 = 2.0f * (yz - wx);
        m.M33 = 1.0f - 2.0f * (yy + xx);
        return m;
    }
    static Matrix4x4 Transpose(const Matrix4x4& a) {
        Matrix4x4 m;
        m.M11 = a.M11; m.M12 = a.M21; m.M13 = a.M31; m.M14 = a.M41;
        m.M21 = a.M12; m.M22 = a.M22; m.M23 = a.M32; m.M24 = a.M42;
        m.M31 = a.M13; m.M32 = a.M23; m.M33 = a.M33; m.M34 = a.M43;
        m.M41 = a.M14; m.M42 = a.M24; m.M43 = a.M34; m.M44 = a.M44;
        return m;
    }
    friend bool operator==(const Matrix4x4&, const Matrix4x4&) = default;
};

inline Matrix4x4 operator*(const Matrix4x4& a, const Matrix4x4& b) {
    Matrix4x4 m;
    m.M11 = MulAdd(a.M14, b.M41, MulAdd(a.M13, b.M31, MulAdd(a.M12, b.M21, a.M11 * b.M11)));
    m.M12 = MulAdd(a.M14, b.M42, MulAdd(a.M13, b.M32, MulAdd(a.M12, b.M22, a.M11 * b.M12)));
    m.M13 = MulAdd(a.M14, b.M43, MulAdd(a.M13, b.M33, MulAdd(a.M12, b.M23, a.M11 * b.M13)));
    m.M14 = MulAdd(a.M14, b.M44, MulAdd(a.M13, b.M34, MulAdd(a.M12, b.M24, a.M11 * b.M14)));
    m.M21 = MulAdd(a.M24, b.M41, MulAdd(a.M23, b.M31, MulAdd(a.M22, b.M21, a.M21 * b.M11)));
    m.M22 = MulAdd(a.M24, b.M42, MulAdd(a.M23, b.M32, MulAdd(a.M22, b.M22, a.M21 * b.M12)));
    m.M23 = MulAdd(a.M24, b.M43, MulAdd(a.M23, b.M33, MulAdd(a.M22, b.M23, a.M21 * b.M13)));
    m.M24 = MulAdd(a.M24, b.M44, MulAdd(a.M23, b.M34, MulAdd(a.M22, b.M24, a.M21 * b.M14)));
    m.M31 = MulAdd(a.M34, b.M41, MulAdd(a.M33, b.M31, MulAdd(a.M32, b.M21, a.M31 * b.M11)));
    m.M32 = MulAdd(a.M34, b.M42, MulAdd(a.M33, b.M32, MulAdd(a.M32, b.M22, a.M31 * b.M12)));
    m.M33 = MulAdd(a.M34, b.M43, MulAdd(a.M33, b.M33, MulAdd(a.M32, b.M23, a.M31 * b.M13)));
    m.M34 = MulAdd(a.M34, b.M44, MulAdd(a.M33, b.M34, MulAdd(a.M32, b.M24, a.M31 * b.M14)));
    m.M41 = MulAdd(a.M44, b.M41, MulAdd(a.M43, b.M31, MulAdd(a.M42, b.M21, a.M41 * b.M11)));
    m.M42 = MulAdd(a.M44, b.M42, MulAdd(a.M43, b.M32, MulAdd(a.M42, b.M22, a.M41 * b.M12)));
    m.M43 = MulAdd(a.M44, b.M43, MulAdd(a.M43, b.M33, MulAdd(a.M42, b.M23, a.M41 * b.M13)));
    m.M44 = MulAdd(a.M44, b.M44, MulAdd(a.M43, b.M34, MulAdd(a.M42, b.M24, a.M41 * b.M14)));
    return m;
}

// Vector3.Transform(position, matrix) and Vector3.TransformNormal(normal, matrix).
inline Vector3 Transform(Vector3 v, const Matrix4x4& m) {
    return {MulAdd(v.Z, m.M31, MulAdd(v.Y, m.M21, v.X * m.M11)) + m.M41, MulAdd(v.Z, m.M32, MulAdd(v.Y, m.M22, v.X * m.M12)) + m.M42, MulAdd(v.Z, m.M33, MulAdd(v.Y, m.M23, v.X * m.M13)) + m.M43};
}
inline Vector3 TransformNormal(Vector3 v, const Matrix4x4& m) {
    return {MulAdd(v.Z, m.M31, MulAdd(v.Y, m.M21, v.X * m.M11)), MulAdd(v.Z, m.M32, MulAdd(v.Y, m.M22, v.X * m.M12)), MulAdd(v.Z, m.M33, MulAdd(v.Y, m.M23, v.X * m.M13))};
}

}  // namespace Base
