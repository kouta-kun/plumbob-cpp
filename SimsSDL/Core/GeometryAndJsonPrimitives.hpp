#pragma once

// GeometryAndJsonPrimitives.cs. JsonMapExtensions and MainThreadDispatcher come with the live controller.
#include <algorithm>

#include "Base/Exceptions.hpp"
#include "Base/Numerics.hpp"

namespace SimsSDL {

class ContentError : public Base::Exception {
public:
    using Base::Exception::Exception;
};

// GCC 15.2 for the EE stops with an internal error on passing a struct of doubles (the FPU is single precision); a
// destructor of its own makes the struct be passed by reference. It stays an aggregate.
#ifdef _EE
#define SIMS_BY_REFERENCE(T) constexpr ~T() {}
#else
#define SIMS_BY_REFERENCE(T)
#endif

struct CGPoint {
    double X = 0, Y = 0;
    SIMS_BY_REFERENCE(CGPoint)
    friend bool operator==(const CGPoint&, const CGPoint&) = default;
};

struct CGSize {
    double Width = 0, Height = 0;
    SIMS_BY_REFERENCE(CGSize)
    friend bool operator==(const CGSize&, const CGSize&) = default;
};

struct CGRect {
    double X = 0, Y = 0, Width = 0, Height = 0;
    SIMS_BY_REFERENCE(CGRect)

    CGPoint Origin() const { return {X, Y}; }
    CGSize Size() const { return {Width, Height}; }
    double MinX() const { return Width >= 0 ? X : X + Width; }
    double MaxX() const { return Width >= 0 ? X + Width : X; }
    double MidX() const { return X + Width * 0.5; }
    double MinY() const { return Height >= 0 ? Y : Y + Height; }
    double MaxY() const { return Height >= 0 ? Y + Height : Y; }
    double MidY() const { return Y + Height * 0.5; }
    bool IsEmpty() const { return Width <= 0 || Height <= 0; }
    bool Contains(CGPoint point) const {
        return point.X >= MinX() && point.X < MaxX() && point.Y >= MinY() && point.Y < MaxY();
    }
    bool Intersects(const CGRect& other) const {
        return MinX() < other.MaxX() && other.MinX() < MaxX() && MinY() < other.MaxY() && other.MinY() < MaxY();
    }
    CGRect InsetBy(double dx, double dy) const { return {X + dx, Y + dy, Width - 2 * dx, Height - 2 * dy}; }
    CGRect OffsetBy(double dx, double dy) const { return {X + dx, Y + dy, Width, Height}; }
    friend bool operator==(const CGRect&, const CGRect&) = default;
};

}  // namespace SimsSDL
