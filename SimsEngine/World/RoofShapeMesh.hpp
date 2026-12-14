#pragma once

#include <functional>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "SimsEngine/World/LotRoofPlan.hpp"
#include "SimsEngine/World/RoofCellMesh.hpp"

namespace SimsEngine::World {

struct RoofWallFace {
    std::vector<RoofMeshVertex> Vertices;
    int OutwardX = 0;
    int OutwardY = 0;
    int Line = 0;
    int From = 0;
    int To = 0;
};

struct RoofShapeGeometry {
    std::vector<RoofMeshVertex> Surface;
    std::vector<RoofWallFace> Walls;
    std::vector<RoofMeshVertex> Trim;
};

struct RoofCut {
    float A = 0;
    float B = 0;
    float C = 0;

    float Inward(float x, float y) const { return A * x + B * y + C; }
};

class RoofShapeMesh {
public:
    // (x, y, height) -> hidden. An empty function is the C# null.
    using PointHidden = std::function<bool(float, float, float)>;
    using TileHidden = std::function<bool(int, int)>;
    using FaceHidden = std::function<bool(const RoofWallFace&, int, int)>;

    static constexpr float Eave = 0.5f;
    static constexpr float Rake = 0.25f;
    // Trim strips: the top share is the roofing's own edge (V below it), the rest the board beneath.
    static constexpr float TrimShingleShare = 0.35f;
    static constexpr float DormerRise = 1.4f;
    // Near-zoom wall art: 64 pixels per tile across, 232 pixels per 2.95-unit story.
    static constexpr int WallPixelsPerTile = 64;
    static constexpr float WallPixelsPerUnit = 232.0f / 2.95f;
    static constexpr int WindowOverhangPixels = 4;
    static constexpr float WindowSill = 0.15f;

private:
    static constexpr float WindowHeadroom = 0.08f;

public:
    static std::optional<float> DormerRiseForWindow(int windowWidth, int windowHeight, float pitch);

    static float DormerRidge(const DrawnRoof& dormer, float pitch, float dormerBase) {
        return dormerBase + dormer.Rise.value_or(DormerRise) + dormer.Pitch.value_or(pitch) * (Rake + 0.5f);
    }

private:
    struct Point {
        float X;
        float Y;
    };

    struct Direction {
        int X;
        int Y;
    };

    struct Frame {
        float A0;
        float A1;
        float B0;
        float B1;
        bool Swap;
        bool Flip;
        float FlipSum;

        Point World(float a, float b) const {
            if (Flip) b = FlipSum - b;
            return Swap ? Point{b, a} : Point{a, b};
        }

        Direction Outward(int da, int db) const {
            if (Flip) db = -db;
            return Swap ? Direction{db, da} : Direction{da, db};
        }
    };

    // The C# (float A, float B, float H), (float B, float H) and (float X, float H, float Y) tuples.
    struct ABH {
        float A;
        float B;
        float H;
    };

    struct BH {
        float B;
        float H;
    };

    struct XHY {
        float X;
        float H;
        float Y;
    };

    struct Edge {
        int OutA;
        int OutB;
        std::vector<ABH> Points;
    };

    struct Corner {
        Point At;
        float Height;
        float Along;
    };

public:
    static RoofShapeGeometry Build(const DrawnRoof& roof, float pitch, float dormerBase = 0, float trimDepth = 0,
                                   const PointHidden& trimHidden = {}, const std::vector<RoofCut>& cuts = {}) {
        return BuildCore(roof, pitch, dormerBase, trimDepth, trimHidden, cuts, Rake);
    }

private:
    static RoofShapeGeometry BuildCore(const DrawnRoof& roof, float pitch, float dormerBase, float trimDepth,
                                       const PointHidden& trimHidden, const std::vector<RoofCut>& cuts,
                                       float gableRake);

    static void Trim(const Frame& f, std::vector<RoofMeshVertex>& output, float depth, int outA, int outB,
                     const std::vector<ABH>& points, const PointHidden& hidden);

public:
    static std::vector<RoofMeshVertex> Above(const std::vector<RoofMeshVertex>& triangles,
                                             std::span<const RoofMeshVertex> cover, bool clipCoplanar = false);

    static std::optional<float> HeightAt(std::span<const RoofMeshVertex> triangles, float x, float y);

private:
    struct PlaneEquation {
        float A;
        float B;
        float C;
    };

    static std::optional<PlaneEquation> Plane(const RoofMeshVertex& p, const RoofMeshVertex& q,
                                              const RoofMeshVertex& r);

    static float Area(const std::vector<RoofMeshVertex>& polygon);

    static std::vector<RoofMeshVertex> Hipped(const std::vector<RoofMeshVertex>& triangles, const RoofCut& cut,
                                              float pitch, const std::optional<DrawnRoof>& gableClip = std::nullopt);

    static std::vector<RoofMeshVertex> CutWall(const std::vector<RoofMeshVertex>& triangles, const RoofCut& cut,
                                               float pitch);

    static std::vector<RoofMeshVertex> ClipSpace(const std::vector<RoofMeshVertex>& polygon, float a, float b, float c,
                                                 float h);

    static std::vector<RoofMeshVertex> ClipLinear(const std::vector<RoofMeshVertex>& polygon, float a, float b,
                                                  float c);

    static std::vector<RoofMeshVertex> PerimeterTrim(const DrawnRoof& roof, std::span<const RoofMeshVertex> triangles,
                                                     const std::vector<RoofCut>& cuts, float depth,
                                                     const PointHidden& hidden);

public:
    static std::vector<RoofMeshVertex> EaveTrim(std::span<const RoofMeshVertex> triangles, float depth,
                                                const PointHidden& hidden = {});

private:
    static void AddStrip(std::vector<RoofMeshVertex>& output, float ox, float oy, XHY from, XHY to, float u0, float u1,
                         float depth);

    static void AddFacing(std::vector<RoofMeshVertex>& output, float ox, float oy, const RoofMeshVertex& v0,
                          const RoofMeshVertex& v1, const RoofMeshVertex& v2);

    static void Gable(const Frame& f, float pitch, std::vector<RoofMeshVertex>& surface,
                      std::vector<RoofWallFace>& walls, std::vector<Edge>& edges, float rise, float rake);

    static RoofWallFace SideWall(const Frame& f, float b, int outwardB, float from, float to, float height,
                                 float pad = 0.0f);

    static void Hip(const Frame& f, float pitch, std::vector<RoofMeshVertex>& surface, std::vector<Edge>& edges);

    static void Shed(const Frame& f, float pitch, std::vector<RoofMeshVertex>& surface,
                     std::vector<RoofWallFace>& walls, std::vector<Edge>& edges);

    static void Slope(const Frame& f, std::vector<RoofMeshVertex>& output, ABH p0, ABH p1, ABH p2, ABH p3, float eave,
                      int inward);

    static void EndSlope(const Frame& f, std::vector<RoofMeshVertex>& output, float eave, int inward, ABH p0, ABH p1,
                         ABH apex);

    static void AddUpward(std::vector<RoofMeshVertex>& output, const RoofMeshVertex& v0, const RoofMeshVertex& v1,
                          const RoofMeshVertex& v2);

    static RoofWallFace Wall(const Frame& f, float a, int outwardA, std::span<const BH> outline);

    static int Line(Point point, int ox, int oy);

    static void AddTriangle(std::vector<RoofMeshVertex>& output, int ox, int oy, const Corner (&corners)[3]);

public:
    static RoofShapeGeometry Without(const RoofShapeGeometry& geometry, const TileHidden& hidden,
                                     const TileHidden& wallsHidden = {}, const FaceHidden& faceWallsHidden = {});

    static std::vector<RoofMeshVertex> ExposedCutTrim(std::span<const RoofMeshVertex> surface, const TileHidden& hidden,
                                                      const TileHidden& solidWall, float depth,
                                                      const PointHidden& trimHidden = {});

    static std::vector<RoofMeshVertex> CutCaps(std::span<const RoofMeshVertex> surface, const TileHidden& open);

private:
    static std::vector<RoofMeshVertex> ClipWallFace(const RoofWallFace& face, const TileHidden& hidden,
                                                    const FaceHidden& faceHidden = {});

public:
    static std::vector<RoofMeshVertex> Clip(const std::vector<RoofMeshVertex>& triangles, const TileHidden& hidden);

    static std::vector<RoofMeshVertex> ClipAxis(std::span<const RoofMeshVertex> polygon, bool alongX, float limit,
                                                bool keepAbove);
};

}  // namespace SimsEngine::World
