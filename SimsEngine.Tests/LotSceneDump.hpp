#pragma once

// Every field of a LotScene as text, to compare two ways of making one.
#include <deque>
#include <sstream>

#include "SimsSDL/Core/LotScene.hpp"

namespace SimsSDL::Tests {

struct SceneDump {
    std::ostringstream out;

    template <class T>
    void Put(const T& v) {
        out << +v << ' ';
    }
    void Put(const std::string& v) { out << '"' << v << "\" "; }
    void Put(bool v) { out << (v ? "true " : "false "); }
    template <class T>
    void Put(const std::optional<T>& v) {
        if (v) Put(*v);
        else out << "- ";
    }
    template <class T>
    void Put(const std::vector<T>& v) {
        out << '[' << v.size() << ": ";
        for (const auto& item : v) Put(static_cast<const T&>(item));
        out << "] ";
    }
    template <class T>
    void Put(const std::deque<T>& v) {
        out << '[' << v.size() << ": ";
        for (const auto& item : v) Put(static_cast<const T&>(item));
        out << "] ";
    }
    template <class T>
    void Put(const ::Base::CornerList<T>& v) {
        out << v.size() << ':';
        for (const auto& item : v) Put(item);
    }
    template <class T>
    void Put(const Base::ChunkedVector<T>& v) {
        out << '[' << v.size() << ": ";
        for (const auto& item : v) Put(static_cast<const T&>(item));
        out << "] ";
    }
    void Put(const std::vector<bool>& v) {
        out << '[' << v.size() << ": ";
        for (const bool item : v) Put(item);
        out << "] ";
    }
    template <class... T>
    void All(const T&... values) {
        out << '{';
        (Put(values), ...);
        out << "}\n";
    }
    void Put(const LotScene::Texture& t) { All(t.File, t.Width, t.Height, t.Encoding); }
    void Put(const LotScene::ZoomImage& z) { All(z.Texture, z.X, z.Y, z.Width, z.Height, z.DepthTexture); }
    void Put(const LotScene::WallSide& w) { All(w.Cut, w.X, w.Y, w.Level, w.Direction, w.Edge, w.Side); }
    void Put(const LotScene::WallDepth& d) { All(d.X, d.Y, d.Level, d.Configuration); }
    void Put(const LotScene::WallJunction& j) { All(j.X, j.Y, j.Level, j.Flags, j.Frame, j.Down, j.Roofed); }
    void Put(const LotScene::Sprite& s) {
        All(s.Texture, s.X, s.Y, s.Width, s.Height, s.Flip, s.ObjectID, s.Shadow, s.ShadowBrightness, s.FloorShadow,
            s.FloorShadowNear, s.FloorShadowFar, s.Layer, s.Depth, s.DepthTexture, s.DepthNear, s.DepthFar, s.Wall, s.Junction,
            s.ArchitectureDepth, s.Room, s.Level, s.Near, s.Far, s.HideAtFarZoom, s.DynamicShadow);
    }
    void Put(const LotScene::MeshVertex& v) { All(v.X, v.Y, v.Z, v.U, v.V, v.NX, v.NY, v.NZ); }
    void Put(const LotScene::WaterSurface& w) { All(w.Adjacency, w.Sprite, w.Corners); }
    void Put(const LotScene::FloorSurface& f) { All(f.X, f.Y, f.Pattern, f.Half, f.Water, f.Level); }
    void Put(const LotScene::RoofSurface& r) { All(r.Part, r.Style, r.Pitch, r.File); }
    void Put(const LotScene::Mesh& m) {
        All(m.Room, m.Shadow, m.ShadowBrightness, m.FloorShadow, m.FloorShadowNear, m.FloorShadowFar, m.Roof, m.Floor, m.Level,
            m.Layer, m.Unlit, m.Texture, m.ObjectID, m.Depth, m.Vertices, m.NearTexture, m.FarTexture, m.Tint, m.Indicator,
            m.Raised, m.FoundationSide, m.FoundationTop);
    }
    void Put(const LotScene::TerrainVertex& v) { All(v.X, v.Y, v.R, v.G, v.B, v.DR, v.DG, v.DB, v.Grass); }
    void Put(const LotScene::SoundSource& s) { All(s.ObjectID, s.Level, s.X, s.Y, s.Z); }
    void Put(const LotScene::SceneryType& t) { All(t.Guid, t.Name); }
    void Put(const LotScene::OverheadMapData& m) { All(m.Width, m.Height, m.SamplesPerTile, m.Pixels); }
    void Put(const LotScene::CensorRect& r) { All(r.X, r.Y, r.Width, r.Height, r.Depth); }
    void Put(const SceneLighting::RGB& c) { All(c.R, c.G, c.B); }
    void Put(const SceneLighting::Room& r) { All(r.Id, r.Outside, r.Ambient, r.Daylight, r.R, r.G, r.B); }
    void Put(const SceneLighting::Light& l) { All(l.X, l.Y, l.Toward, l.Strength, l.Level, l.Fire); }
    void Put(const SceneLighting::Window& w) { All(w.X, w.Y, w.Level, w.Side); }
    void Put(const SceneLighting& l) { All(l.Outside, l.Rooms, l.Minutes, l.Phase, l.Lights, l.Windows, l.Backdrop); }
    void Put(const OverheadFeedbackDescriptor& d) {
        All(d.ObjectID, d.Kind, d.Text, d.BackgroundRgb, d.ForegroundRgb, d.Delta, d.X, d.Y, d.Level, d.StackIndex, d.RemainingTicks);
    }
    void Put(const SkillMeterDescriptor& d) { All(d.ObjectID, d.SpriteId, d.ProgressTenths, d.X, d.Y, d.Level); }

    std::string Of(const LotScene& s) {
        out.precision(9);
        All(s.OverheadMap, s.VoxelMap, s.CensorRects, s.OverheadFeedback, s.SkillMeters, s.NonInteractiveObjectIds, s.SchemaVersion);
        All(s.Lighting, s.WallMode, s.CameraOrientation, s.House, s.Width, s.Height, s.LotWidth, s.LotHeight, s.FloorDiagonals);
        All(s.FloorRooms, s.FloorLifts, s.RoofsVisible, s.RoofStories, s.ViewLevel, s.OriginX, s.OriginY, s.SoundSources, s.Stories);
        All(s.PlacementVertices, s.OverhangLift, s.Textures);
        All(s.Sprites);
        All(s.TerrainVertices, s.TerrainEditable, s.Scenery, s.SceneryTypes, s.TerrainHeights);
        All(s.Meshes);
        All(s.Limitations, s.LotThumbnail, s.ThumbnailFootprintMinX, s.ThumbnailFootprintMaxX, s.ThumbnailFootprintMaxY);
        return out.str();
    }
};

inline std::string Dump(const LotScene& scene) { return SceneDump{}.Of(scene); }

}  // namespace SimsSDL::Tests
