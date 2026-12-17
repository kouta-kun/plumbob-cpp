#include "SimsSDL/UI/RoofShapeIconArt.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include "Base/Numerics.hpp"
#include "SimsEngine/World/RoofShapeMesh.hpp"

namespace SimsSDL::RoofShapeIconArt {

namespace {

using Base::Vector2;
using Base::Vector3;
using namespace SimsEngine::World;

constexpr int Supersample = 4;
constexpr float WallHeight = 1.15f;
constexpr float IconPitch = 0.75f;

const Vector3 Light = Base::Normalize(Vector3{0.35f, 1.0f, 0.8f});
constexpr Vector3 Viewer{1.0f, 1.0f, 1.0f};
constexpr Vector3 RoofColor{0.86f, 0.88f, 0.94f};
constexpr Vector3 WallColor{0.66f, 0.70f, 0.82f};
constexpr Vector3 OutlineColor{0.07f, 0.09f, 0.27f};
constexpr Vector3 BoardColor{1.0f, 1.0f, 1.0f};
constexpr Vector3 TrimRoofColor{0.55f, 0.6f, 0.78f};
constexpr Vector3 TrimEdgeColor{0.4f, 0.44f, 0.6f};
constexpr Vector3 MatchingBoardColor{0.3f, 0.33f, 0.47f};
constexpr Vector3 ButtonFace{0.82f, 0.84f, 0.9f};
constexpr Vector3 ButtonFaceHovered{0.95f, 0.96f, 1.0f};
constexpr Vector3 ButtonFaceSelected{0.1f, 0.85f, 0.9f};
constexpr Vector3 ButtonFaceDisabled{0.33f, 0.35f, 0.5f};

struct Triangle {
    Vector3 A, B, C, Color;
    bool Box;
};
using Triangles = std::vector<Triangle>;

Vector3 Face(ButtonState state) {
    switch (state) {
        case ButtonState::Selected: return ButtonFaceSelected;
        case ButtonState::Hovered: return ButtonFaceHovered;
        case ButtonState::Disabled: return ButtonFaceDisabled;
        default: return ButtonFace;
    }
}

float Toward(Vector3 p) { return p.X + p.Y + p.Z; }
float Depth(const Triangle& t) {
    return (t.A.X + t.B.X + t.C.X + t.A.Z + t.B.Z + t.C.Z + (t.A.Y + t.B.Y + t.C.Y) * 0.6f) / 3.0f;
}
Vector2 Project(Vector3 p) { return {(p.X - p.Z) * 0.866f, (p.X + p.Z) * 0.5f - p.Y}; }
std::uint8_t ToByte(float value) {
    return static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::nearbyint(value * 255.0f)), 0, 255));
}
float Edge(Vector2 a, Vector2 b, Vector2 p) { return (b.X - a.X) * (p.Y - a.Y) - (b.Y - a.Y) * (p.X - a.X); }

void Fill(std::vector<Vector3>& samples, std::vector<std::uint8_t>& covered, std::vector<float>& nearest, int width,
          int height, Vector2 a, Vector2 b, Vector2 c, Vector3 toward, Vector3 color) {
    const int minX = std::max(0, static_cast<int>(std::floor(std::min(a.X, std::min(b.X, c.X)))));
    const int maxX = std::min(width - 1, static_cast<int>(std::ceil(std::max(a.X, std::max(b.X, c.X)))));
    const int minY = std::max(0, static_cast<int>(std::floor(std::min(a.Y, std::min(b.Y, c.Y)))));
    const int maxY = std::min(height - 1, static_cast<int>(std::ceil(std::max(a.Y, std::max(b.Y, c.Y)))));
    const float area = Edge(a, b, c);
    if (std::abs(area) < 1e-6f) return;
    for (int y = minY; y <= maxY; y++)
        for (int x = minX; x <= maxX; x++) {
            const Vector2 p{x + 0.5f, y + 0.5f};
            const float w0 = Edge(b, c, p) / area, w1 = Edge(c, a, p) / area, w2 = Edge(a, b, p) / area;
            if (w0 < -1e-4f || w1 < -1e-4f || w2 < -1e-4f) continue;
            const float depth = w0 * toward.X + w1 * toward.Y + w2 * toward.Z;
            const auto at = static_cast<std::size_t>(y * width + x);
            if (depth < nearest[at] - 1e-3f) continue;
            nearest[at] = std::max(depth, nearest[at]);
            samples[at] = color;
            covered[at] = 1;
        }
}

SimsBitmapFont::HiDpiRaster Rasterize(const Triangles& triangles, int logicalWidth, int logicalHeight, int scale) {
    const int pw = logicalWidth * scale, ph = logicalHeight * scale;
    struct Projected {
        const Triangle* Tri;
        Vector2 A, B, C;
    };
    std::vector<Projected> projected;
    for (const auto& t : triangles) projected.push_back({&t, Project(t.A), Project(t.B), Project(t.C)});
    float minX = std::numeric_limits<float>::max(), minY = minX, maxX = std::numeric_limits<float>::lowest(), maxY = maxX;
    for (const auto& p : projected)
        for (const Vector2 q : {p.A, p.B, p.C}) {
            minX = std::min(minX, q.X);
            maxX = std::max(maxX, q.X);
            minY = std::min(minY, q.Y);
            maxY = std::max(maxY, q.Y);
        }
    const float pad = 2.5f * static_cast<float>(scale);
    const float fit = std::min((static_cast<float>(pw) - pad * 2) / (maxX - minX),
                               (static_cast<float>(ph) - pad * 2) / (maxY - minY)) * Supersample;
    const Vector2 offset{(static_cast<float>(pw * Supersample) - (maxX - minX) * fit) * 0.5f - minX * fit,
                         (static_cast<float>(ph * Supersample) - (maxY - minY) * fit) * 0.5f - minY * fit};
    const int sw = pw * Supersample, sh = ph * Supersample;
    std::vector<Vector3> samples(static_cast<std::size_t>(sw * sh));
    std::vector<std::uint8_t> covered(samples.size(), 0);
    std::vector<float> nearest(samples.size(), std::numeric_limits<float>::lowest());
    std::stable_sort(projected.begin(), projected.end(), [](const Projected& a, const Projected& b) {
        const int ka = a.Tri->Box ? 0 : 1, kb = b.Tri->Box ? 0 : 1;
        if (ka != kb) return ka < kb;
        return Depth(*a.Tri) < Depth(*b.Tri);
    });
    for (const auto& item : projected) {
        const Triangle& t = *item.Tri;
        Vector3 normal = Base::Cross(t.B - t.A, t.C - t.A);
        if (Base::LengthSquared(normal) < 1e-8f) continue;
        normal = Base::Normalize(normal);
        if (Base::Dot(normal, Viewer) <= 0) continue;
        const float shade = 0.48f + 0.52f * std::max(0.0f, Base::Dot(normal, Light));
        Fill(samples, covered, nearest, sw, sh, item.A * fit + offset, item.B * fit + offset, item.C * fit + offset,
             {Toward(t.A), Toward(t.B), Toward(t.C)}, t.Color * shade);
    }

    SimsBitmapFont::HiDpiRaster raster;
    raster.LogicalWidth = logicalWidth;
    raster.LogicalHeight = logicalHeight;
    raster.PixelWidth = pw;
    raster.PixelHeight = ph;
    raster.Rgba.resize(static_cast<std::size_t>(pw * ph * 4));
    auto& rgba = raster.Rgba;
    std::vector<float> alpha(static_cast<std::size_t>(pw * ph));
    for (int y = 0; y < ph; y++)
        for (int x = 0; x < pw; x++) {
            Vector3 sum{};
            int count = 0;
            for (int sy = 0; sy < Supersample; sy++)
                for (int sx = 0; sx < Supersample; sx++) {
                    const auto index = static_cast<std::size_t>((y * Supersample + sy) * sw + x * Supersample + sx);
                    if (!covered[index]) continue;
                    sum = sum + samples[index];
                    count++;
                }
            const float coverage = static_cast<float>(count) / static_cast<float>(Supersample * Supersample);
            alpha[static_cast<std::size_t>(y * pw + x)] = coverage;
            const Vector3 color = count > 0 ? sum / static_cast<float>(count) : OutlineColor;
            const auto at = static_cast<std::size_t>((y * pw + x) * 4);
            rgba[at] = ToByte(color.X);
            rgba[at + 1] = ToByte(color.Y);
            rgba[at + 2] = ToByte(color.Z);
            rgba[at + 3] = ToByte(coverage);
        }
    const int radius = std::max(1, scale * 3 / 4);
    for (int y = 0; y < ph; y++)
        for (int x = 0; x < pw; x++) {
            const float own = alpha[static_cast<std::size_t>(y * pw + x)];
            if (own >= 1.0f) continue;
            float near = 0.0f;
            for (int dy = -radius - 1; dy <= radius + 1 && near < 1.0f; dy++)
                for (int dx = -radius - 1; dx <= radius + 1; dx++) {
                    const int nx = x + dx, ny = y + dy;
                    if (nx < 0 || ny < 0 || nx >= pw || ny >= ph) continue;
                    const float reach = std::clamp(static_cast<float>(radius) + 0.5f -
                                                       std::sqrt(static_cast<float>(dx * dx + dy * dy)),
                                                   0.0f, 1.0f);
                    near = std::max(near, alpha[static_cast<std::size_t>(ny * pw + nx)] * reach);
                }
            if (near <= 0.0f) continue;
            const auto at = static_cast<std::size_t>((y * pw + x) * 4);
            const Vector3 fill = Vector3{static_cast<float>(rgba[at]), static_cast<float>(rgba[at + 1]),
                                         static_cast<float>(rgba[at + 2])} / 255.0f;
            const Vector3 mixed = own > 0 ? OutlineColor + (fill - OutlineColor) * own : OutlineColor;
            rgba[at] = ToByte(mixed.X);
            rgba[at + 1] = ToByte(mixed.Y);
            rgba[at + 2] = ToByte(mixed.Z);
            rgba[at + 3] = ToByte(own + (1.0f - own) * near);
        }
    return raster;
}

void Quad(Triangles& triangles, Vector3 a, Vector3 b, Vector3 c, Vector3 d, Vector3 color, bool box = false) {
    triangles.push_back({a, b, c, color, box});
    triangles.push_back({a, c, d, color, box});
}

// Both faces of a quad (the C# adds the triangles reversed too).
void TwoSided(Triangles& triangles, Vector3 a, Vector3 b, Vector3 c, Vector3 d, Vector3 color) {
    for (const auto& [p, q, r] : {std::array{a, b, c}, std::array{a, c, d}, std::array{a, c, b}, std::array{a, d, c}})
        triangles.push_back({p, q, r, color, false});
}

void Box(Triangles& triangles, float width, float depth, float height, bool top) {
    Quad(triangles, {width, 0, depth}, {width, height, depth}, {0, height, depth}, {0, 0, depth}, WallColor, true);
    Quad(triangles, {width, 0, 0}, {width, height, 0}, {width, height, depth}, {width, 0, depth}, WallColor, true);
    if (top) Quad(triangles, {0, height, 0}, {0, height, depth}, {width, height, depth}, {width, height, 0}, RoofColor, true);
}

Triangles FoundationScene(bool steps, float height) {
    constexpr float width = 3.0f, depth = 2.2f;
    Triangles triangles;
    const auto block = [&](float x0, float z0, float x1, float z1, float top) {
        Quad(triangles, {x1, 0, z1}, {x1, top, z1}, {x0, top, z1}, {x0, 0, z1}, WallColor);
        Quad(triangles, {x1, 0, z0}, {x1, top, z0}, {x1, top, z1}, {x1, 0, z1}, WallColor);
        Quad(triangles, {x0, top, z0}, {x0, top, z1}, {x1, top, z1}, {x1, top, z0}, RoofColor);
    };
    block(0, 0, width, depth, height);
    if (steps) {
        constexpr int count = 3;
        for (int step = 0; step < count; step++) {
            const float reach = depth + 0.3f * static_cast<float>(count - step);
            block(1.0f, depth + 0.3f * static_cast<float>(count - step - 1), 2.0f, reach,
                  height * static_cast<float>(step + 1) / static_cast<float>(count + 1));
        }
    }
    return triangles;
}

Triangles BasementScene() {
    constexpr float width = 3.0f, depth = 2.2f, top = 0.95f, rim = 0.42f, floor = 0.1f;
    constexpr float x0 = rim, x1 = width - rim, z0 = rim, z1 = depth - rim;
    Triangles t;
    TwoSided(t, {0, 0, depth}, {width, 0, depth}, {width, top, depth}, {0, top, depth}, WallColor);
    TwoSided(t, {width, 0, 0}, {width, 0, depth}, {width, top, depth}, {width, top, 0}, WallColor);
    TwoSided(t, {0, top, 0}, {width, top, 0}, {width, top, z0}, {0, top, z0}, RoofColor);
    TwoSided(t, {0, top, z1}, {width, top, z1}, {width, top, depth}, {0, top, depth}, RoofColor);
    TwoSided(t, {0, top, z0}, {x0, top, z0}, {x0, top, z1}, {0, top, z1}, RoofColor);
    TwoSided(t, {x1, top, z0}, {width, top, z0}, {width, top, z1}, {x1, top, z1}, RoofColor);
    TwoSided(t, {x0, floor, z0}, {x1, floor, z0}, {x1, top, z0}, {x0, top, z0}, WallColor);
    TwoSided(t, {x0, floor, z0}, {x0, floor, z1}, {x0, top, z1}, {x0, top, z0}, WallColor);
    TwoSided(t, {x0, floor, z0}, {x1, floor, z0}, {x1, floor, z1}, {x0, floor, z1}, TrimRoofColor);
    return t;
}

Triangles RaisedHouseScene() {
    constexpr float width = 3.0f, depth = 2.2f, slab = 0.5f, inset = 0.35f, wall = 0.8f;
    Triangles triangles = FoundationScene(false, slab);
    const float x0 = inset, x1 = width - inset, z0 = inset, z1 = depth - inset, top = slab + wall;
    Quad(triangles, {x1, slab, z1}, {x1, top, z1}, {x0, top, z1}, {x0, slab, z1}, WallColor);
    Quad(triangles, {x1, slab, z0}, {x1, top, z0}, {x1, top, z1}, {x1, slab, z1}, WallColor);
    DrawnRoof roof;
    roof.Level = 1;
    roof.X = 0;
    roof.Y = 0;
    roof.Width = 2;
    roof.Depth = 1;
    roof.Shape = RoofShape::Hip;
    roof.Facing = DrawnRoof::DefaultFacing(RoofShape::Hip, 2, 1);
    const auto geometry = RoofShapeMesh::Build(roof, IconPitch, IconPitch * RoofShapeMesh::Eave);
    const auto point = [&](const RoofMeshVertex& v) {
        return Vector3{x0 + v.X * (x1 - x0) / 2.0f, v.Height * 0.8f + top, z0 + v.Y * (z1 - z0)};
    };
    for (std::size_t i = 0; i + 2 < geometry.Surface.size(); i += 3)
        triangles.push_back({point(geometry.Surface[i]), point(geometry.Surface[i + 1]), point(geometry.Surface[i + 2]),
                             RoofColor, false});
    return triangles;
}

Triangles FoundationHeightScene(int units, Vector3 face) {
    constexpr float length = 2.6f;
    const float height = 0.12f + static_cast<float>(units) * 0.16f;
    Triangles t;
    TwoSided(t, {0, 0, length}, {length, 0, length}, {length, height, length}, {0, height, length}, WallColor);
    TwoSided(t, {length, 0, 0}, {length, 0, length}, {length, height, length}, {length, height, 0}, WallColor);
    TwoSided(t, {0, height, 0}, {length, height, 0}, {length, height, length}, {0, height, length}, face);
    return t;
}

Triangles TrimScene(RoofTrim trim, RoofTrimColor color) {
    constexpr int width = 3, depth = 2;
    Triangles triangles;
    Box(triangles, width, depth, WallHeight, false);
    DrawnRoof roof;
    roof.Level = 1;
    roof.Width = width;
    roof.Depth = depth;
    roof.Shape = RoofShape::Hip;
    roof.Facing = 0;
    const auto geometry = RoofShapeMesh::Build(roof, IconPitch, 0, Depth(trim) * 3.0f);
    const auto point = [](const RoofMeshVertex& v) { return Vector3{v.X, v.Height + WallHeight, v.Y}; };
    const auto add = [&](const RoofMeshVertex* vertices, std::size_t count, Vector3 tint) {
        for (std::size_t i = 0; i + 2 < count; i += 3)
            triangles.push_back({point(vertices[i]), point(vertices[i + 1]), point(vertices[i + 2]), tint, false});
    };
    add(geometry.Surface.data(), geometry.Surface.size(), TrimRoofColor);
    for (std::size_t i = 0; i + 2 < geometry.Trim.size(); i += 3) {
        const bool edge = std::max(geometry.Trim[i].V, std::max(geometry.Trim[i + 1].V, geometry.Trim[i + 2].V)) <=
                          RoofShapeMesh::TrimShingleShare + 1e-4f;
        add(&geometry.Trim[i], 3,
            edge ? TrimEdgeColor : color == RoofTrimColor::White ? BoardColor : MatchingBoardColor);
    }
    return triangles;
}

Triangles Scene(Kind kind) {
    constexpr int width = 3, depth = 2;
    Triangles triangles;
    const bool house = kind == Kind::AutoClassic || kind == Kind::AutoGable || kind == Kind::AutoNone;
    const float baseHeight = house ? WallHeight : 0.0f;
    if (house) Box(triangles, width, depth, WallHeight, kind == Kind::AutoNone);
    if (kind == Kind::AutoNone) return triangles;
    const RoofShape shape = kind == Kind::AutoGable || kind == Kind::DrawGable ? RoofShape::Gable
                            : kind == Kind::DrawShed                           ? RoofShape::Shed
                                                                               : RoofShape::Hip;
    std::vector<DrawnRoof> roofs;
    const auto make = [](int x, int y, int w, int d, RoofShape s, int facing) {
        DrawnRoof roof;
        roof.Level = 1;
        roof.X = x;
        roof.Y = y;
        roof.Width = w;
        roof.Depth = d;
        roof.Shape = s;
        roof.Facing = facing;
        return roof;
    };
    if (kind == Kind::DrawDormer) {
        roofs.push_back(make(0, 0, width, width, RoofShape::Gable, 0));
        roofs.push_back(make(1, 2, 1, 1, RoofShape::Dormer, 1));
    } else {
        roofs.push_back(make(0, 0, width, depth, shape, DrawnRoof::DefaultFacing(shape, width, depth)));
    }
    const auto add = [&](const std::vector<RoofMeshVertex>& vertices, Vector3 tint) {
        for (std::size_t i = 0; i + 2 < vertices.size(); i += 3) {
            const auto point = [&](const RoofMeshVertex& v) { return Vector3{v.X, v.Height + baseHeight, v.Y}; };
            triangles.push_back({point(vertices[i]), point(vertices[i + 1]), point(vertices[i + 2]), tint, false});
        }
    };
    for (const auto& roof : roofs) {
        const auto geometry = RoofShapeMesh::Build(roof, IconPitch, IconPitch * RoofShapeMesh::Eave);
        add(geometry.Surface, RoofColor);
        for (const auto& wall : geometry.Walls) add(wall.Vertices, WallColor);
    }
    return triangles;
}

}  // namespace

SimsBitmapFont::HiDpiRaster Render(Kind kind, int w, int h, int scale) { return Rasterize(Scene(kind), w, h, scale); }
SimsBitmapFont::HiDpiRaster RenderTrim(RoofTrim trim, RoofTrimColor color, int w, int h, int scale) {
    return Rasterize(TrimScene(trim, color), w, h, scale);
}
SimsBitmapFont::HiDpiRaster RenderFoundation(bool steps, int w, int h, int scale) {
    return Rasterize(FoundationScene(steps, 0.5f), w, h, scale);
}
SimsBitmapFont::HiDpiRaster RenderRaisedHouse(int w, int h, int scale) { return Rasterize(RaisedHouseScene(), w, h, scale); }
SimsBitmapFont::HiDpiRaster RenderBasement(int w, int h, int scale) { return Rasterize(BasementScene(), w, h, scale); }
SimsBitmapFont::HiDpiRaster RenderFoundationHeightButton(int units, ButtonState state, int w, int h, int scale) {
    return Rasterize(FoundationHeightScene(units, Face(state)), w, h, scale);
}
SimsBitmapFont::HiDpiRaster RenderFoundationHeight(int units, int w, int h, int scale) {
    return Rasterize(FoundationScene(true, static_cast<float>(units) * 0.125f), w, h, scale);
}

}  // namespace SimsSDL::RoofShapeIconArt
