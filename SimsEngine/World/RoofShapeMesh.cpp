#include "Base/FloatClass.hpp"
#include "SimsEngine/World/RoofShapeMesh.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <tuple>

#include "Base/Exceptions.hpp"
#include "SimsEngine/World/LotRoof.hpp"
#include "SimsEngine/World/RoofMath.hpp"

namespace SimsEngine::World {

namespace {

using Vertices = std::vector<RoofMeshVertex>;
using VertexKey = std::tuple<int, int, int>;
using EdgeKeyPair = std::pair<VertexKey, VertexKey>;

VertexKey Key(const RoofMeshVertex& v) {
    return {RoofMath::ToInt32(std::nearbyint(v.X * 256)), RoofMath::ToInt32(std::nearbyint(v.Y * 256)),
            RoofMath::ToInt32(std::nearbyint(v.Height * 256))};
}

void Append(Vertices& output, const Vertices& more) { output.insert(output.end(), more.begin(), more.end()); }

// The fan of a convex polygon.
void Fan(Vertices& output, const Vertices& piece) {
    for (std::size_t k = 1; k + 1 < piece.size(); k++) {
        output.push_back(piece[0]);
        output.push_back(piece[k]);
        output.push_back(piece[k + 1]);
    }
}

struct Outward {
    float Ox;
    float Oy;
};

}  // namespace

std::optional<float> RoofShapeMesh::DormerRiseForWindow(int windowWidth, int windowHeight, float pitch) {
    if (windowWidth > WallPixelsPerTile + WindowOverhangPixels * 2) return std::nullopt;
    const float halfSpan = std::min(windowWidth, WallPixelsPerTile) / (2.0f * WallPixelsPerTile);
    const float top = WindowSill + windowHeight / WallPixelsPerUnit + WindowHeadroom;
    return RoofMath::Max(DormerRise, top - pitch * (Rake + 0.5f - halfSpan));
}

RoofShapeGeometry RoofShapeMesh::BuildCore(const DrawnRoof& roof, float pitch, float dormerBase, float trimDepth,
                                           const PointHidden& trimHidden, const std::vector<RoofCut>& cuts,
                                           float gableRake) {
    if (!cuts.empty() && roof.Shape != RoofShape::Dormer) {
        const float slope = roof.Pitch.value_or(pitch);
        auto whole = BuildCore(roof, pitch, dormerBase, 0.0f, {}, {},
                               roof.Shape == RoofShape::Gable ? Eave * std::sqrt(2.0f) : Rake);
        auto hipSurface = std::move(whole.Surface);
        auto hipWalls = std::move(whole.Walls);
        for (const auto& cut : cuts) {
            hipSurface = Hipped(hipSurface, cut, slope,
                                roof.Shape == RoofShape::Gable ? std::optional<DrawnRoof>(roof) : std::nullopt);
            for (auto& face : hipWalls) face.Vertices = CutWall(face.Vertices, cut, slope);
        }
        Vertices hipTrim;
        if (trimDepth > 0) hipTrim = PerimeterTrim(roof, hipSurface, cuts, trimDepth, trimHidden);
        return RoofShapeGeometry{std::move(hipSurface), std::move(hipWalls), std::move(hipTrim)};
    }
    pitch = roof.Pitch.value_or(pitch);
    if (!Base::IsFinite(pitch) || pitch < 0 || pitch > LotRoof::MaxPitch)
        throw Base::ArgumentOutOfRangeException("pitch");
    bool swap;
    switch (roof.Shape) {
        case RoofShape::Shed: swap = roof.Facing == 1 || roof.Facing == 3; break;
        case RoofShape::Hip: swap = roof.Depth > roof.Width; break;
        default: swap = roof.Facing == 1; break;
    }
    const bool flip = roof.Shape == RoofShape::Shed && (roof.Facing == 1 || roof.Facing == 2);
    const auto f = [](int value) { return static_cast<float>(value); };
    const Frame frame = swap ? Frame{f(roof.Y), f(roof.Bottom()), f(roof.X), f(roof.Right()), true, flip,
                                     f(roof.X + roof.Right())}
                             : Frame{f(roof.X), f(roof.Right()), f(roof.Y), f(roof.Bottom()), false, flip,
                                     f(roof.Y + roof.Bottom())};
    Vertices surface;
    std::vector<RoofWallFace> walls;
    std::vector<Edge> edges;
    switch (roof.Shape) {
        case RoofShape::Gable: Gable(frame, pitch, surface, walls, edges, 0, gableRake); break;
        case RoofShape::Dormer:
            Gable(frame, pitch, surface, walls, edges, dormerBase + roof.Rise.value_or(DormerRise), Rake);
            break;
        case RoofShape::Hip: Hip(frame, pitch, surface, edges); break;
        default: Shed(frame, pitch, surface, walls, edges); break;
    }
    Vertices trim;
    if (trimDepth > 0)
        for (const auto& [outA, outB, points] : edges)
            Trim(frame, trim, trimDepth, outA, outB, points, trimHidden);
    return RoofShapeGeometry{std::move(surface), std::move(walls), std::move(trim)};
}

void RoofShapeMesh::Trim(const Frame& f, std::vector<RoofMeshVertex>& output, float depth, int outA, int outB,
                         const std::vector<ABH>& points, const PointHidden& hidden) {
    constexpr float Step = 0.05f;
    const auto [ox, oy] = f.Outward(outA, outB);
    float along = 0.0f;
    for (std::size_t i = 0; i + 1 < points.size(); i++) {
        const auto p = points[i], q = points[i + 1];
        const float length = std::sqrt((q.A - p.A) * (q.A - p.A) + (q.B - p.B) * (q.B - p.B) + (q.H - p.H) * (q.H - p.H));
        const auto [px, py] = f.World(p.A, p.B);
        const auto [qx, qy] = f.World(q.A, q.B);
        const auto At = [&](float t) {
            return XHY{px + (qx - px) * t, p.H + (q.H - p.H) * t, py + (qy - py) * t};
        };
        if (!hidden) {
            AddStrip(output, static_cast<float>(ox), static_cast<float>(oy), At(0), At(1), along, along + length, depth);
        } else {
            const int steps = std::max(1, RoofMath::ToInt32(std::ceil(length / Step)));
            std::optional<float> runStart;
            for (int k = 0; k <= steps; k++) {
                const float t = static_cast<float>(k) / steps;
                const auto point = At(RoofMath::Min(1.0f, (k + 0.5f) / steps));
                const bool visible = k < steps && !hidden(point.X, point.Y, point.H);
                if (visible && !runStart) runStart = t;
                if (!visible && runStart) {
                    const float start = *runStart;
                    AddStrip(output, static_cast<float>(ox), static_cast<float>(oy), At(start), At(t),
                             along + start * length, along + t * length, depth);
                    runStart.reset();
                }
            }
        }
        along += length;
    }
}

std::vector<RoofMeshVertex> RoofShapeMesh::Above(const std::vector<RoofMeshVertex>& triangles,
                                                 std::span<const RoofMeshVertex> cover, bool clipCoplanar) {
    constexpr float Lift = 1e-3f;
    const float lift = clipCoplanar ? -Lift : Lift;
    if (cover.empty()) return triangles;
    Vertices output;
    output.reserve(triangles.size());
    const auto x = [](const RoofMeshVertex& v) { return v.X; };
    const auto y = [](const RoofMeshVertex& v) { return v.Y; };
    for (std::size_t i = 0; i + 2 < triangles.size(); i += 3) {
        const Vertices corners = {triangles[i], triangles[i + 1], triangles[i + 2]};
        const auto own = Plane(corners[0], corners[1], corners[2]);
        if (!own) {
            Append(output, corners);
            continue;
        }
        const float minX = RoofMath::LinqMin(corners, x), maxX = RoofMath::LinqMax(corners, x);
        const float minY = RoofMath::LinqMin(corners, y), maxY = RoofMath::LinqMax(corners, y);
        std::vector<Vertices> pieces = {corners};
        for (std::size_t j = 0; j + 2 < cover.size() && !pieces.empty(); j += 3) {
            const auto a = cover[j], b = cover[j + 1], c = cover[j + 2];
            if (RoofMath::Max(a.X, RoofMath::Max(b.X, c.X)) <= minX ||
                RoofMath::Min(a.X, RoofMath::Min(b.X, c.X)) >= maxX ||
                RoofMath::Max(a.Y, RoofMath::Max(b.Y, c.Y)) <= minY ||
                RoofMath::Min(a.Y, RoofMath::Min(b.Y, c.Y)) >= maxY)
                continue;
            const auto other = Plane(a, b, c);
            if (!other) continue;
            const int orientation = RoofMath::Sign((b.X - a.X) * (c.Y - a.Y) - (b.Y - a.Y) * (c.X - a.X));
            const auto EdgeOf = [orientation](const RoofMeshVertex& p, const RoofMeshVertex& q) {
                return PlaneEquation{-(q.Y - p.Y) * orientation, (q.X - p.X) * orientation,
                                     ((q.Y - p.Y) * p.X - (q.X - p.X) * p.Y) * orientation};
            };
            const std::array<PlaneEquation, 4> region = {
                EdgeOf(a, b), EdgeOf(b, c), EdgeOf(c, a),
                PlaneEquation{other->A - own->A, other->B - own->B, other->C - own->C - lift},
            };
            std::vector<Vertices> next;
            for (const auto& piece : pieces) {
                Vertices rest = piece;
                for (const auto& [fa, fb, fc] : region) {
                    auto outside = ClipLinear(rest, -fa, -fb, -fc);
                    if (Area(outside) > 1e-6f) next.push_back(std::move(outside));
                    rest = ClipLinear(rest, fa, fb, fc);
                    if (rest.size() < 3) break;
                }
            }
            pieces = std::move(next);
        }
        for (const auto& piece : pieces) Fan(output, piece);
    }
    return output;
}

std::optional<float> RoofShapeMesh::HeightAt(std::span<const RoofMeshVertex> triangles, float x, float y) {
    std::optional<float> best;
    for (std::size_t i = 0; i + 2 < triangles.size(); i += 3) {
        const auto a = triangles[i], b = triangles[i + 1], c = triangles[i + 2];
        const float denom = (b.Y - c.Y) * (a.X - c.X) + (c.X - b.X) * (a.Y - c.Y);
        if (std::abs(denom) < 1e-8f) continue;
        const float wa = ((b.Y - c.Y) * (x - c.X) + (c.X - b.X) * (y - c.Y)) / denom;
        const float wb = ((c.Y - a.Y) * (x - c.X) + (a.X - c.X) * (y - c.Y)) / denom;
        const float wc = 1.0f - wa - wb;
        if (wa < -1e-4f || wb < -1e-4f || wc < -1e-4f) continue;
        const float height = wa * a.Height + wb * b.Height + wc * c.Height;
        best = best ? RoofMath::Max(*best, height) : height;
    }
    return best;
}

std::optional<RoofShapeMesh::PlaneEquation> RoofShapeMesh::Plane(const RoofMeshVertex& p, const RoofMeshVertex& q,
                                                                 const RoofMeshVertex& r) {
    const float det = (q.X - p.X) * (r.Y - p.Y) - (r.X - p.X) * (q.Y - p.Y);
    if (std::abs(det) < 1e-8f) return std::nullopt;
    const float a = ((q.Height - p.Height) * (r.Y - p.Y) - (r.Height - p.Height) * (q.Y - p.Y)) / det;
    const float b = ((q.X - p.X) * (r.Height - p.Height) - (r.X - p.X) * (q.Height - p.Height)) / det;
    return PlaneEquation{a, b, p.Height - a * p.X - b * p.Y};
}

float RoofShapeMesh::Area(const std::vector<RoofMeshVertex>& polygon) {
    float area = 0.0f;
    for (std::size_t i = 0; i < polygon.size(); i++) {
        const auto p = polygon[i], q = polygon[(i + 1) % polygon.size()];
        area += p.X * q.Y - q.X * p.Y;
    }
    return std::abs(area) / 2;
}

std::vector<RoofMeshVertex> RoofShapeMesh::Hipped(const std::vector<RoofMeshVertex>& triangles, const RoofCut& cut,
                                                  float pitch, const std::optional<DrawnRoof>& gableClip) {
    Vertices output;
    output.reserve(triangles.size());
    const auto Emit = [&output](const Vertices& piece) {
        for (std::size_t k = 1; k + 1 < piece.size(); k++) {
            const auto p = piece[0], q = piece[k], r = piece[k + 1];
            if (std::abs((q.X - p.X) * (r.Y - p.Y) - (q.Y - p.Y) * (r.X - p.X)) < 1e-6f) continue;
            output.push_back(p);
            output.push_back(q);
            output.push_back(r);
        }
    };
    const auto EmitLowered = [&](const Vertices& piece) {
        if (piece.size() < 3) return;
        Vertices lowered = piece;
        for (auto& v : lowered) {
            const float x = v.X, y = v.Y;
            v.Height = pitch * (Eave + cut.Inward(x, y));
            v.U = (cut.A * y - cut.B * x) * 2.0f;
            v.V = 1.0f - (cut.Inward(x, y) + Eave) * 2.0f;
        }
        Emit(lowered);
    };
    for (std::size_t i = 0; i + 2 < triangles.size(); i += 3) {
        const auto inside = ClipLinear({triangles[i], triangles[i + 1], triangles[i + 2]}, cut.A, cut.B, cut.C + Eave);
        if (inside.size() < 3) continue;
        const float a = pitch * cut.A, b = pitch * cut.B, c = pitch * (cut.C + Eave);
        auto kept = ClipSpace(inside, a, b, c, -1);
        if (gableClip && kept.size() >= 3) {
            const auto& g = *gableClip;
            const bool alongX = g.Facing == 0;
            kept = ClipAxis(kept, alongX, (alongX ? g.X : g.Y) - Rake, true);
            if (kept.size() >= 3) kept = ClipAxis(kept, alongX, (alongX ? g.Right() : g.Bottom()) + Rake, false);
        }
        Emit(kept);
        const auto above = ClipSpace(inside, -a, -b, -c, 1);
        if (above.size() < 3) continue;
        if (!gableClip) {
            EmitLowered(above);
            continue;
        }
        const auto& gc = *gableClip;
        const bool alongAxisX = gc.Facing == 0;
        const int low = alongAxisX ? gc.X : gc.Y;
        const int high = alongAxisX ? gc.Right() : gc.Bottom();
        auto body = ClipAxis(above, alongAxisX, low - Rake, true);
        if (body.size() >= 3) body = ClipAxis(body, alongAxisX, high + Rake, false);
        EmitLowered(body);
        const auto eaveBand = ClipLinear(above, -cut.A, -cut.B, -cut.C);
        for (const auto& [end, beyond] : {std::pair<int, bool>{low, false}, std::pair<int, bool>{high, true}}) {
            if (eaveBand.size() < 3) break;
            const Point corner = alongAxisX ? Point{static_cast<float>(end), -(cut.A * end + cut.C) / cut.B}
                                            : Point{-(cut.B * end + cut.C) / cut.A, static_cast<float>(end)};
            const float alongX = -cut.B, alongY = cut.A;
            const float side = ((gc.X + gc.Right()) / 2.0f - corner.X) * alongX +
                                           ((gc.Y + gc.Bottom()) / 2.0f - corner.Y) * alongY >=
                                       0
                                   ? 1.0f
                                   : -1.0f;
            auto mitre = ClipAxis(eaveBand, alongAxisX, beyond ? end + Rake : end - Rake, beyond);
            if (mitre.size() >= 3)
                mitre = ClipLinear(mitre, side * alongX, side * alongY,
                                   -side * (alongX * corner.X + alongY * corner.Y));
            EmitLowered(mitre);
        }
    }
    return output;
}

std::vector<RoofMeshVertex> RoofShapeMesh::CutWall(const std::vector<RoofMeshVertex>& triangles, const RoofCut& cut,
                                                   float pitch) {
    Vertices output;
    output.reserve(triangles.size());
    for (std::size_t i = 0; i + 2 < triangles.size(); i += 3) {
        auto piece = ClipLinear({triangles[i], triangles[i + 1], triangles[i + 2]}, cut.A, cut.B, cut.C + 1e-3f);
        piece = ClipSpace(piece, pitch * cut.A, pitch * cut.B, pitch * (cut.C + Eave), -1);
        if (piece.size() < 3) continue;
        Fan(output, piece);
    }
    return output;
}

std::vector<RoofMeshVertex> RoofShapeMesh::ClipSpace(const std::vector<RoofMeshVertex>& polygon, float a, float b,
                                                     float c, float h) {
    Vertices result;
    result.reserve(polygon.size() + 2);
    const auto Side = [=](const RoofMeshVertex& v) { return a * v.X + b * v.Y + c + h * v.Height; };
    for (std::size_t i = 0; i < polygon.size(); i++) {
        const auto p = polygon[i], q = polygon[(i + 1) % polygon.size()];
        const float sp = Side(p), sq = Side(q);
        if (sp >= 0) result.push_back(p);
        if ((sp >= 0) == (sq >= 0)) continue;
        const float t = sp / (sp - sq);
        result.push_back(RoofMeshVertex{p.X + (q.X - p.X) * t, p.Height + (q.Height - p.Height) * t,
                                        p.Y + (q.Y - p.Y) * t, p.U + (q.U - p.U) * t, p.V + (q.V - p.V) * t});
    }
    return result;
}

std::vector<RoofMeshVertex> RoofShapeMesh::ClipLinear(const std::vector<RoofMeshVertex>& polygon, float a, float b,
                                                      float c) {
    Vertices result;
    result.reserve(polygon.size() + 2);
    const auto Side = [=](const RoofMeshVertex& v) { return a * v.X + b * v.Y + c; };
    for (std::size_t i = 0; i < polygon.size(); i++) {
        const auto p = polygon[i], q = polygon[(i + 1) % polygon.size()];
        const float sp = Side(p), sq = Side(q);
        if (sp >= 0) result.push_back(p);
        if ((sp >= 0) == (sq >= 0)) continue;
        const float t = sp / (sp - sq);
        result.push_back(RoofMeshVertex{p.X + (q.X - p.X) * t, p.Height + (q.Height - p.Height) * t,
                                        p.Y + (q.Y - p.Y) * t, p.U + (q.U - p.U) * t, p.V + (q.V - p.V) * t});
    }
    return result;
}

std::vector<RoofMeshVertex> RoofShapeMesh::PerimeterTrim(const DrawnRoof& roof,
                                                         std::span<const RoofMeshVertex> triangles,
                                                         const std::vector<RoofCut>& cuts, float depth,
                                                         const PointHidden& hidden) {
    if (depth <= 0) return {};
    constexpr float Tol = 2e-3f;
    constexpr float Step = 0.05f;
    float minX, maxX, minY, maxY;
    const int x = roof.X, y = roof.Y, right = roof.Right(), bottom = roof.Bottom();
    const auto bounds = [&](float a, float b, float c, float d) {
        minX = a;
        maxX = b;
        minY = c;
        maxY = d;
    };
    if (roof.Shape == RoofShape::Hip) bounds(x - Eave, right + Eave, y - Eave, bottom + Eave);
    else if (roof.Shape == RoofShape::Gable && roof.Facing == 0) bounds(x - Rake, right + Rake, y - Eave, bottom + Eave);
    else if (roof.Shape == RoofShape::Gable) bounds(x - Eave, right + Eave, y - Rake, bottom + Rake);
    else if (roof.Shape == RoofShape::Shed && roof.Facing == 0) bounds(x - Rake, right + Rake, y - Eave, bottom + Rake);
    else if (roof.Shape == RoofShape::Shed && roof.Facing == 1) bounds(x - Rake, right + Eave, y - Rake, bottom + Rake);
    else if (roof.Shape == RoofShape::Shed && roof.Facing == 2) bounds(x - Rake, right + Rake, y - Rake, bottom + Eave);
    else bounds(x - Eave, right + Rake, y - Rake, bottom + Rake);
    const auto OutwardForEdge = [&](const RoofMeshVertex& p, const RoofMeshVertex& q) -> std::optional<Outward> {
        if (std::abs(p.X - minX) < Tol && std::abs(q.X - minX) < Tol) return Outward{-1.0f, 0.0f};
        if (std::abs(p.X - maxX) < Tol && std::abs(q.X - maxX) < Tol) return Outward{1.0f, 0.0f};
        if (std::abs(p.Y - minY) < Tol && std::abs(q.Y - minY) < Tol) return Outward{0.0f, -1.0f};
        if (std::abs(p.Y - maxY) < Tol && std::abs(q.Y - maxY) < Tol) return Outward{0.0f, 1.0f};
        for (const auto& cut : cuts)
            if (std::abs(cut.Inward(p.X, p.Y) + Eave) < Tol && std::abs(cut.Inward(q.X, q.Y) + Eave) < Tol)
                return Outward{-cut.A, -cut.B};
        return std::nullopt;
    };
    std::set<EdgeKeyPair> emitted;
    Vertices output;
    for (std::size_t i = 0; i + 2 < triangles.size(); i += 3)
        for (std::size_t e = 0; e < 3; e++) {
            const auto p = triangles[i + e], q = triangles[i + (e + 1) % 3];
            const float dx = q.X - p.X, dy = q.Y - p.Y, dh = q.Height - p.Height;
            const float length = std::sqrt(dx * dx + dy * dy + dh * dh);
            if (length < 1e-4f) continue;
            const auto outward = OutwardForEdge(p, q);
            if (!outward) continue;
            const auto ka = Key(p), kb = Key(q);
            if (ka == kb || !emitted.insert(ka < kb ? EdgeKeyPair{ka, kb} : EdgeKeyPair{kb, ka}).second) continue;
            const bool forward = std::abs(dx) >= std::abs(dy) ? p.X <= q.X : p.Y <= q.Y;
            const auto first = forward ? p : q, second = forward ? q : p;
            const float start = std::abs(dx) >= std::abs(dy) ? first.X + first.Y : first.Y + first.X;
            if (!hidden) {
                AddStrip(output, outward->Ox, outward->Oy, {first.X, first.Height, first.Y},
                         {second.X, second.Height, second.Y}, start, start + length, depth);
                continue;
            }
            const int steps = std::max(1, RoofMath::ToInt32(std::ceil(length / Step)));
            std::optional<float> runStart;
            for (int k = 0; k <= steps; k++) {
                const float t = static_cast<float>(k) / steps;
                const float tm = RoofMath::Min(1.0f, (k + 0.5f) / steps);
                const float mx = first.X + (second.X - first.X) * tm;
                const float my = first.Y + (second.Y - first.Y) * tm;
                const float mh = first.Height + (second.Height - first.Height) * tm;
                const bool visible = k < steps && !hidden(mx, my, mh);
                if (visible && !runStart) runStart = t;
                if (!visible && runStart) {
                    const float rs = *runStart;
                    const XHY from{first.X + (second.X - first.X) * rs, first.Height + (second.Height - first.Height) * rs,
                                   first.Y + (second.Y - first.Y) * rs};
                    const XHY to{first.X + (second.X - first.X) * t, first.Height + (second.Height - first.Height) * t,
                                 first.Y + (second.Y - first.Y) * t};
                    AddStrip(output, outward->Ox, outward->Oy, from, to, start + rs * length, start + t * length, depth);
                    runStart.reset();
                }
            }
        }
    return output;
}

std::vector<RoofMeshVertex> RoofShapeMesh::EaveTrim(std::span<const RoofMeshVertex> triangles, float depth,
                                                    const PointHidden& hidden) {
    if (depth <= 0) return {};
    std::map<EdgeKeyPair, int> uses;
    for (std::size_t i = 0; i + 2 < triangles.size(); i += 3) {
        const auto t0 = triangles[i], t1 = triangles[i + 1], t2 = triangles[i + 2];
        if (std::abs((t1.X - t0.X) * (t2.Y - t0.Y) - (t1.Y - t0.Y) * (t2.X - t0.X)) < 1e-6f) continue;
        for (std::size_t e = 0; e < 3; e++) {
            const auto a = Key(triangles[i + e]), b = Key(triangles[i + (e + 1) % 3]);
            if (a == b) continue;
            uses[a < b ? EdgeKeyPair{a, b} : EdgeKeyPair{b, a}]++;
        }
    }
    Vertices output;
    for (std::size_t i = 0; i + 2 < triangles.size(); i += 3)
        for (std::size_t e = 0; e < 3; e++) {
            const auto p = triangles[i + e], q = triangles[i + (e + 1) % 3], r = triangles[i + (e + 2) % 3];
            const auto a = Key(p), b = Key(q);
            if (a == b) continue;
            const auto used = uses.find(a < b ? EdgeKeyPair{a, b} : EdgeKeyPair{b, a});
            if (used == uses.end() || used->second != 1) continue;
            if (std::abs(p.Height - q.Height) > 1e-3f || r.Height < p.Height - 1e-3f) continue;
            const float dx = q.X - p.X, dy = q.Y - p.Y;
            float ox = dy, oy = -dx;
            if (ox * (r.X - p.X) + oy * (r.Y - p.Y) > 0) {
                ox = -ox;
                oy = -oy;
            }
            const float start = std::abs(dx) >= std::abs(dy) ? RoofMath::Min(p.X, q.X) + p.Y
                                                             : RoofMath::Min(p.Y, q.Y) + p.X;
            const float length = std::sqrt(dx * dx + dy * dy);
            const bool forward = std::abs(dx) >= std::abs(dy) ? p.X <= q.X : p.Y <= q.Y;
            const auto first = forward ? p : q, second = forward ? q : p;
            if (!hidden) {
                AddStrip(output, ox, oy, {first.X, first.Height, first.Y}, {second.X, second.Height, second.Y}, start,
                         start + length, depth);
                continue;
            }
            const int steps = std::max(1, RoofMath::ToInt32(std::ceil(length / 0.05f)));
            std::optional<float> runStart;
            for (int k = 0; k <= steps; k++) {
                const float t = static_cast<float>(k) / steps;
                const float tm = RoofMath::Min(1.0f, (k + 0.5f) / steps);
                const bool visible = k < steps && !hidden(first.X + (second.X - first.X) * tm,
                                                          first.Y + (second.Y - first.Y) * tm, first.Height);
                if (visible && !runStart) runStart = t;
                if (!visible && runStart) {
                    const float rs = *runStart;
                    const XHY from{first.X + (second.X - first.X) * rs, first.Height,
                                   first.Y + (second.Y - first.Y) * rs};
                    const XHY to{first.X + (second.X - first.X) * t, first.Height,
                                 first.Y + (second.Y - first.Y) * t};
                    AddStrip(output, ox, oy, from, to, start + rs * length, start + t * length, depth);
                    runStart.reset();
                }
            }
        }
    return output;
}

void RoofShapeMesh::AddStrip(std::vector<RoofMeshVertex>& output, float ox, float oy, XHY from, XHY to, float u0,
                             float u1, float depth) {
    for (const auto& [top, bottom] :
         {std::pair<float, float>{0.0f, TrimShingleShare}, std::pair<float, float>{TrimShingleShare, 1.0f}}) {
        const RoofMeshVertex quad[4] = {
            {from.X, from.H - depth * top, from.Y, u0, top},
            {to.X, to.H - depth * top, to.Y, u1, top},
            {to.X, to.H - depth * bottom, to.Y, u1, bottom},
            {from.X, from.H - depth * bottom, from.Y, u0, bottom},
        };
        AddFacing(output, ox, oy, quad[0], quad[1], quad[2]);
        AddFacing(output, ox, oy, quad[0], quad[2], quad[3]);
    }
}

void RoofShapeMesh::AddFacing(std::vector<RoofMeshVertex>& output, float ox, float oy, const RoofMeshVertex& v0,
                              const RoofMeshVertex& v1, const RoofMeshVertex& v2) {
    const XHY e1{v1.X - v0.X, v1.Height - v0.Height, v1.Y - v0.Y};
    const XHY e2{v2.X - v0.X, v2.Height - v0.Height, v2.Y - v0.Y};
    const float nx = e1.H * e2.Y - e1.Y * e2.H;
    const float nz = e1.X * e2.H - e1.H * e2.X;
    const float ny = e1.Y * e2.X - e1.X * e2.Y;
    if (nx * nx + ny * ny + nz * nz < 1e-10f) return;
    output.push_back(v0);
    if (nx * ox + nz * oy > 0) {
        output.push_back(v1);
        output.push_back(v2);
    } else {
        output.push_back(v2);
        output.push_back(v1);
    }
}

void RoofShapeMesh::Gable(const Frame& f, float pitch, std::vector<RoofMeshVertex>& surface,
                          std::vector<RoofWallFace>& walls, std::vector<Edge>& edges, float rise, float rake) {
    const float eave = rise > 0 ? Rake : Eave;
    const float a0 = f.A0 - rake, a1 = f.A1 + rake, b0 = f.B0 - eave, b1 = f.B1 + eave;
    const float ta0 = f.A0 - Rake, ta1 = f.A1 + Rake;
    const float mid = (f.B0 + f.B1) * 0.5f;
    const float ridge = rise + pitch * (mid - b0);
    edges.push_back({0, -1, {{ta0, b0, rise}, {ta1, b0, rise}}});
    edges.push_back({0, 1, {{ta0, b1, rise}, {ta1, b1, rise}}});
    edges.push_back({-1, 0, {{ta0, b0, rise}, {ta0, mid, ridge}, {ta0, b1, rise}}});
    edges.push_back({1, 0, {{ta1, b0, rise}, {ta1, mid, ridge}, {ta1, b1, rise}}});
    Slope(f, surface, {a0, b0, rise}, {a1, b0, rise}, {a1, mid, ridge}, {a0, mid, ridge}, b0, 1);
    Slope(f, surface, {a1, b1, rise}, {a0, b1, rise}, {a0, mid, ridge}, {a1, mid, ridge}, b1, -1);
    const float pad = rise > 0 ? 0.0f : 5.5f / 32.0f;
    const float shoulder = rise + pitch * (eave - pad);
    const BH outline[] = {{f.B0 - pad, 0}, {f.B1 + pad, 0}, {f.B1 + pad, shoulder}, {mid, ridge}, {f.B0 - pad, shoulder}};
    walls.push_back(Wall(f, f.A0, -1, outline));
    walls.push_back(Wall(f, f.A1, 1, outline));
    if (rise <= 0) return;
    walls.push_back(SideWall(f, f.B0, -1, f.A0, f.A1, rise + pitch * eave));
    walls.push_back(SideWall(f, f.B1, 1, f.A0, f.A1, rise + pitch * eave));
}

RoofWallFace RoofShapeMesh::SideWall(const Frame& f, float b, int outwardB, float from, float to, float height,
                                     float pad) {
    const auto [ox, oy] = f.Outward(0, outwardB);
    const BH outline[] = {{from - pad, 0.0f}, {to + pad, 0.0f}, {to + pad, height}, {from - pad, height}};
    Corner corners[4];
    for (std::size_t i = 0; i < 4; i++) corners[i] = Corner{f.World(outline[i].B, b), outline[i].H, outline[i].B};
    Vertices vertices;
    AddTriangle(vertices, ox, oy, {corners[0], corners[1], corners[2]});
    AddTriangle(vertices, ox, oy, {corners[0], corners[2], corners[3]});
    return RoofWallFace{std::move(vertices), ox, oy, Line(f.World(from, b), ox, oy), RoofMath::ToInt32(from),
                        RoofMath::ToInt32(to)};
}

void RoofShapeMesh::Hip(const Frame& f, float pitch, std::vector<RoofMeshVertex>& surface, std::vector<Edge>& edges) {
    const float a0 = f.A0 - Eave, a1 = f.A1 + Eave, b0 = f.B0 - Eave, b1 = f.B1 + Eave;
    edges.push_back({0, -1, {{a0, b0, 0}, {a1, b0, 0}}});
    edges.push_back({0, 1, {{a0, b1, 0}, {a1, b1, 0}}});
    edges.push_back({-1, 0, {{a0, b0, 0}, {a0, b1, 0}}});
    edges.push_back({1, 0, {{a1, b0, 0}, {a1, b1, 0}}});
    const float half = (b1 - b0) * 0.5f;
    const float mid = (b0 + b1) * 0.5f;
    const float ridge = pitch * half;
    const float r0 = a0 + half, r1 = a1 - half;
    Slope(f, surface, {a0, b0, 0}, {a1, b0, 0}, {r1, mid, ridge}, {r0, mid, ridge}, b0, 1);
    Slope(f, surface, {a1, b1, 0}, {a0, b1, 0}, {r0, mid, ridge}, {r1, mid, ridge}, b1, -1);
    EndSlope(f, surface, a0, 1, {a0, b1, 0}, {a0, b0, 0}, {r0, mid, ridge});
    EndSlope(f, surface, a1, -1, {a1, b0, 0}, {a1, b1, 0}, {r1, mid, ridge});
}

void RoofShapeMesh::Shed(const Frame& f, float pitch, std::vector<RoofMeshVertex>& surface,
                         std::vector<RoofWallFace>& walls, std::vector<Edge>& edges) {
    const float a0 = f.A0 - Rake, a1 = f.A1 + Rake, b0 = f.B0 - Eave, top = f.B1 + Rake;
    const auto Height = [=](float b) { return pitch * (b - b0); };
    edges.push_back({0, -1, {{a0, b0, 0}, {a1, b0, 0}}});
    edges.push_back({0, 1, {{a0, top, Height(top)}, {a1, top, Height(top)}}});
    edges.push_back({-1, 0, {{a0, b0, 0}, {a0, top, Height(top)}}});
    edges.push_back({1, 0, {{a1, b0, 0}, {a1, top, Height(top)}}});
    Slope(f, surface, {a0, b0, 0}, {a1, b0, 0}, {a1, top, Height(top)}, {a0, top, Height(top)}, b0, 1);
    constexpr float pad = 5.5f / 32.0f;
    const BH side[] = {{f.B0 - pad, 0}, {f.B1 + pad, 0}, {f.B1 + pad, Height(f.B1 + pad)}, {f.B0 - pad, Height(f.B0 - pad)}};
    walls.push_back(Wall(f, f.A0, -1, side));
    walls.push_back(Wall(f, f.A1, 1, side));
    walls.push_back(SideWall(f, f.B1, 1, f.A0, f.A1, Height(f.B1), pad));
}

void RoofShapeMesh::Slope(const Frame& f, std::vector<RoofMeshVertex>& output, ABH p0, ABH p1, ABH p2, ABH p3,
                          float eave, int inward) {
    const auto Vertex = [&](const ABH& p) {
        const auto [x, y] = f.World(p.A, p.B);
        return RoofMeshVertex{x, p.H, y, p.A * 2.0f, 1.0f - (p.B - eave) * inward * 2.0f};
    };
    AddUpward(output, Vertex(p0), Vertex(p1), Vertex(p2));
    AddUpward(output, Vertex(p0), Vertex(p2), Vertex(p3));
}

void RoofShapeMesh::EndSlope(const Frame& f, std::vector<RoofMeshVertex>& output, float eave, int inward, ABH p0,
                             ABH p1, ABH apex) {
    const auto Vertex = [&](const ABH& p) {
        const auto [x, y] = f.World(p.A, p.B);
        return RoofMeshVertex{x, p.H, y, p.B * 2.0f, 1.0f - (p.A - eave) * inward * 2.0f};
    };
    AddUpward(output, Vertex(p0), Vertex(p1), Vertex(apex));
}

void RoofShapeMesh::AddUpward(std::vector<RoofMeshVertex>& output, const RoofMeshVertex& v0, const RoofMeshVertex& v1,
                              const RoofMeshVertex& v2) {
    const float normalY = (v1.Y - v0.Y) * (v2.X - v0.X) - (v1.X - v0.X) * (v2.Y - v0.Y);
    if (std::abs(normalY) < 1e-6f) return;
    output.push_back(v0);
    if (normalY > 0) {
        output.push_back(v1);
        output.push_back(v2);
    } else {
        output.push_back(v2);
        output.push_back(v1);
    }
}

RoofWallFace RoofShapeMesh::Wall(const Frame& f, float a, int outwardA, std::span<const BH> outline) {
    const auto [ox, oy] = f.Outward(outwardA, 0);
    std::vector<Corner> points;
    for (const auto& point : outline) points.push_back(Corner{f.World(a, point.B), point.H, point.B});
    Vertices vertices;
    for (std::size_t i = 1; i + 1 < points.size(); i++)
        AddTriangle(vertices, ox, oy, {points[0], points[i], points[i + 1]});
    const int line = Line(f.World(a, f.B0), ox, oy);
    return RoofWallFace{std::move(vertices), ox, oy, line, RoofMath::ToInt32(f.B0), RoofMath::ToInt32(f.B1)};
}

int RoofShapeMesh::Line(Point point, int ox, int) {
    return RoofMath::ToInt32(std::nearbyint(ox != 0 ? point.X : point.Y));
}

void RoofShapeMesh::AddTriangle(std::vector<RoofMeshVertex>& output, int ox, int oy, const Corner (&corners)[3]) {
    RoofMeshVertex v[3];
    for (std::size_t i = 0; i < 3; i++)
        v[i] = RoofMeshVertex{corners[i].At.X, corners[i].Height, corners[i].At.Y, corners[i].Along, corners[i].Height};
    const XHY e1{v[1].X - v[0].X, v[1].Height - v[0].Height, v[1].Y - v[0].Y};
    const XHY e2{v[2].X - v[0].X, v[2].Height - v[0].Height, v[2].Y - v[0].Y};
    const float nx = e1.H * e2.Y - e1.Y * e2.H;
    const float ny = e1.Y * e2.X - e1.X * e2.Y;
    const float nz = e1.X * e2.H - e1.H * e2.X;
    if (nx * nx + ny * ny + nz * nz < 1e-10f) return;
    output.push_back(v[0]);
    if (nx * ox + nz * oy > 0) {
        output.push_back(v[1]);
        output.push_back(v[2]);
    } else {
        output.push_back(v[2]);
        output.push_back(v[1]);
    }
}

RoofShapeGeometry RoofShapeMesh::Without(const RoofShapeGeometry& geometry, const TileHidden& hidden,
                                         const TileHidden& wallsHidden, const FaceHidden& faceWallsHidden) {
    auto surface = Clip(geometry.Surface, hidden);
    std::vector<RoofWallFace> walls = geometry.Walls;
    for (auto& face : walls)
        face.Vertices = ClipWallFace(face, wallsHidden ? wallsHidden : hidden, faceWallsHidden);
    auto trim = Clip(geometry.Trim, hidden);
    return RoofShapeGeometry{std::move(surface), std::move(walls), std::move(trim)};
}

std::vector<RoofMeshVertex> RoofShapeMesh::ExposedCutTrim(std::span<const RoofMeshVertex> surface,
                                                          const TileHidden& hidden, const TileHidden& solidWall,
                                                          float depth, const PointHidden& trimHidden) {
    if (depth <= 0) return {};
    constexpr float Eps = 1e-3f;
    Vertices output;
    for (std::size_t i = 0; i + 2 < surface.size(); i += 3) {
        const auto t0 = surface[i], t1 = surface[i + 1], t2 = surface[i + 2];
        const int tx = RoofMath::ToInt32(std::floor((t0.X + t1.X + t2.X) / 3.0f));
        const int ty = RoofMath::ToInt32(std::floor((t0.Y + t1.Y + t2.Y) / 3.0f));
        for (std::size_t e = 0; e < 3; e++) {
            const auto p = surface[i + e], q = surface[i + (e + 1) % 3];
            const float dx = q.X - p.X, dy = q.Y - p.Y, dh = q.Height - p.Height;
            const float length = std::sqrt(dx * dx + dy * dy + dh * dh);
            if (length < 1e-4f) continue;
            std::optional<Outward> outward;
            if (std::abs(p.X - tx) < Eps && std::abs(q.X - tx) < Eps && hidden(tx - 1, ty) && !solidWall(tx - 1, ty))
                outward = Outward{-1.0f, 0.0f};
            else if (std::abs(p.X - (tx + 1)) < Eps && std::abs(q.X - (tx + 1)) < Eps && hidden(tx + 1, ty) &&
                     !solidWall(tx + 1, ty))
                outward = Outward{1.0f, 0.0f};
            else if (std::abs(p.Y - ty) < Eps && std::abs(q.Y - ty) < Eps && hidden(tx, ty - 1) && !solidWall(tx, ty - 1))
                outward = Outward{0.0f, -1.0f};
            else if (std::abs(p.Y - (ty + 1)) < Eps && std::abs(q.Y - (ty + 1)) < Eps && hidden(tx, ty + 1) &&
                     !solidWall(tx, ty + 1))
                outward = Outward{0.0f, 1.0f};
            if (!outward) continue;
            const bool forward = std::abs(dx) >= std::abs(dy) ? p.X <= q.X : p.Y <= q.Y;
            const auto first = forward ? p : q, second = forward ? q : p;
            const float start = std::abs(dx) >= std::abs(dy) ? first.X + first.Y : first.Y + first.X;
            if (!trimHidden) {
                AddStrip(output, outward->Ox, outward->Oy, {first.X, first.Height, first.Y},
                         {second.X, second.Height, second.Y}, start, start + length, depth);
                continue;
            }
            const int steps = std::max(1, RoofMath::ToInt32(std::ceil(length / 0.05f)));
            std::optional<float> runStart;
            for (int k = 0; k <= steps; k++) {
                const float t = static_cast<float>(k) / steps;
                const float tm = RoofMath::Min(1.0f, (k + 0.5f) / steps);
                const float mx = first.X + (second.X - first.X) * tm;
                const float my = first.Y + (second.Y - first.Y) * tm;
                const float mh = first.Height + (second.Height - first.Height) * tm;
                const bool visible = k < steps && !trimHidden(mx, my, mh);
                if (visible && !runStart) runStart = t;
                if (!visible && runStart) {
                    const float rs = *runStart;
                    const XHY from{first.X + (second.X - first.X) * rs, first.Height + (second.Height - first.Height) * rs,
                                   first.Y + (second.Y - first.Y) * rs};
                    const XHY to{first.X + (second.X - first.X) * t, first.Height + (second.Height - first.Height) * t,
                                 first.Y + (second.Y - first.Y) * t};
                    AddStrip(output, outward->Ox, outward->Oy, from, to, start + rs * length, start + t * length, depth);
                    runStart.reset();
                }
            }
        }
    }
    return output;
}

std::vector<RoofMeshVertex> RoofShapeMesh::CutCaps(std::span<const RoofMeshVertex> surface, const TileHidden& open) {
    constexpr float Eps = 1e-3f;
    Vertices output;
    for (std::size_t i = 0; i + 2 < surface.size(); i += 3) {
        const auto t0 = surface[i], t1 = surface[i + 1], t2 = surface[i + 2];
        const int tx = RoofMath::ToInt32(std::floor((t0.X + t1.X + t2.X) / 3.0f));
        const int ty = RoofMath::ToInt32(std::floor((t0.Y + t1.Y + t2.Y) / 3.0f));
        for (std::size_t e = 0; e < 3; e++) {
            const auto p = surface[i + e], q = surface[i + (e + 1) % 3];
            if (p.Height < Eps && q.Height < Eps) continue;
            std::optional<Outward> outward;
            if (std::abs(p.X - tx) < Eps && std::abs(q.X - tx) < Eps && open(tx - 1, ty)) outward = Outward{-1.0f, 0.0f};
            else if (std::abs(p.X - (tx + 1)) < Eps && std::abs(q.X - (tx + 1)) < Eps && open(tx + 1, ty))
                outward = Outward{1.0f, 0.0f};
            else if (std::abs(p.Y - ty) < Eps && std::abs(q.Y - ty) < Eps && open(tx, ty - 1))
                outward = Outward{0.0f, -1.0f};
            else if (std::abs(p.Y - (ty + 1)) < Eps && std::abs(q.Y - (ty + 1)) < Eps && open(tx, ty + 1))
                outward = Outward{0.0f, 1.0f};
            if (!outward) continue;
            const auto At = [](const RoofMeshVertex& v, float height) {
                return RoofMeshVertex{v.X, height, v.Y, v.X + v.Y, 1.0f};
            };
            AddFacing(output, outward->Ox, outward->Oy, At(p, p.Height), At(q, q.Height), At(q, 0.0f));
            AddFacing(output, outward->Ox, outward->Oy, At(p, p.Height), At(q, 0.0f), At(p, 0.0f));
        }
    }
    return output;
}

std::vector<RoofMeshVertex> RoofShapeMesh::ClipWallFace(const RoofWallFace& face, const TileHidden& hidden,
                                                        const FaceHidden& faceHidden) {
    if (face.Vertices.empty()) return face.Vertices;
    if (face.To <= face.From) return {};
    if (face.OutwardX != 0) {
        const int insideX = face.OutwardX > 0 ? face.Line - 1 : face.Line;
        return Clip(face.Vertices, [&](int, int ty) {
            return hidden(insideX, std::clamp(ty, face.From, face.To - 1)) ||
                   (faceHidden && faceHidden(face, insideX, ty));
        });
    }
    if (face.OutwardY != 0) {
        const int insideY = face.OutwardY > 0 ? face.Line - 1 : face.Line;
        return Clip(face.Vertices, [&](int tx, int) {
            return hidden(std::clamp(tx, face.From, face.To - 1), insideY) ||
                   (faceHidden && faceHidden(face, tx, insideY));
        });
    }
    return Clip(face.Vertices, hidden);
}

std::vector<RoofMeshVertex> RoofShapeMesh::Clip(const std::vector<RoofMeshVertex>& triangles,
                                                const TileHidden& hidden) {
    constexpr float Eps = 1e-4f;
    Vertices output;
    output.reserve(triangles.size());
    const auto x = [](const RoofMeshVertex& v) { return v.X; };
    const auto y = [](const RoofMeshVertex& v) { return v.Y; };
    for (std::size_t i = 0; i + 2 < triangles.size(); i += 3) {
        const Vertices corners = {triangles[i], triangles[i + 1], triangles[i + 2]};
        const float minX = RoofMath::LinqMin(corners, x), maxX = RoofMath::LinqMax(corners, x);
        const float minY = RoofMath::LinqMin(corners, y), maxY = RoofMath::LinqMax(corners, y);
        const bool flatX = maxX - minX < Eps;
        const bool flatY = maxY - minY < Eps;
        const auto Inner = [=](float low) { return RoofMath::ToInt32(std::floor(low + Eps)); };
        const auto InnerEnd = [=](float high) { return RoofMath::ToInt32(std::ceil(high - Eps)) - 1; };
        const int x0 = flatX ? RoofMath::ToInt32(std::floor(minX - Eps)) : Inner(minX);
        const int x1 = flatX ? RoofMath::ToInt32(std::floor(maxX + Eps)) : InnerEnd(maxX);
        const int y0 = flatY ? RoofMath::ToInt32(std::floor(minY - Eps)) : Inner(minY);
        const int y1 = flatY ? RoofMath::ToInt32(std::floor(maxY + Eps)) : InnerEnd(maxY);
        bool anyHidden = false;
        for (int ty = y0; ty <= y1 && !anyHidden; ty++)
            for (int tx = x0; tx <= x1 && !anyHidden; tx++) anyHidden = hidden(tx, ty);
        if (!anyHidden) {
            Append(output, corners);
            continue;
        }
        for (int ty = flatY ? 0 : y0; ty <= (flatY ? 0 : y1); ty++)
            for (int tx = flatX ? 0 : x0; tx <= (flatX ? 0 : x1); tx++) {
                if (flatX   ? hidden(x0, ty) || hidden(x1, ty)
                    : flatY ? hidden(tx, y0) || hidden(tx, y1)
                            : hidden(tx, ty))
                    continue;
                Vertices piece = corners;
                if (!flatX) {
                    piece = ClipAxis(piece, true, static_cast<float>(tx), true);
                    piece = ClipAxis(piece, true, static_cast<float>(tx + 1), false);
                }
                if (!flatY) {
                    piece = ClipAxis(piece, false, static_cast<float>(ty), true);
                    piece = ClipAxis(piece, false, static_cast<float>(ty + 1), false);
                }
                Fan(output, piece);
            }
    }
    return output;
}

std::vector<RoofMeshVertex> RoofShapeMesh::ClipAxis(std::span<const RoofMeshVertex> polygon, bool alongX, float limit,
                                                    bool keepAbove) {
    Vertices result;
    result.reserve(polygon.size() + 2);
    const auto Side = [=](const RoofMeshVertex& v) {
        return keepAbove ? (alongX ? v.X : v.Y) - limit : limit - (alongX ? v.X : v.Y);
    };
    for (std::size_t i = 0; i < polygon.size(); i++) {
        const auto p = polygon[i], q = polygon[(i + 1) % polygon.size()];
        const float sp = Side(p), sq = Side(q);
        if (sp >= 0) result.push_back(p);
        if ((sp >= 0) == (sq >= 0)) continue;
        const float t = sp / (sp - sq);
        result.push_back(RoofMeshVertex{p.X + (q.X - p.X) * t, p.Height + (q.Height - p.Height) * t,
                                        p.Y + (q.Y - p.Y) * t, p.U + (q.U - p.U) * t, p.V + (q.V - p.V) * t});
    }
    return result;
}

}  // namespace SimsEngine::World
