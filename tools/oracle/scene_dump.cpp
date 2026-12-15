// The C++ half of SceneDump.cs: the same generator (xorshift, same call order) feeds the C++ record writers.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include <optional>
#include <set>
#include "SimsSimulation/InMemorySessionAssets.hpp"
#include "SimsSimulation/SceneExporter.hpp"

using SimsSimulation::SceneExporter;
using SimsSimulation::SceneLighting;
using Vertex = SceneExporter::Vertex;

namespace {

std::uint64_t State = 0x9E3779B97F4A7C15ULL;

std::uint32_t Next() {
    State ^= State << 13;
    State ^= State >> 7;
    State ^= State << 17;
    return static_cast<std::uint32_t>(State >> 16);
}
int I(int range) { return static_cast<int>(Next() % static_cast<std::uint32_t>(range)); }
bool B() { return (Next() & 1) == 1; }
float F() {
    const int kind = I(4);
    const int value = static_cast<int>(Next() % 200001) - 100000;
    switch (kind) {
        case 0: return static_cast<float>(value) / 64.0f;
        case 1: return static_cast<float>(value) / 1000.0f;
        case 2: return static_cast<float>(value) * 1e-7f;
        default: return static_cast<float>(value);
    }
}
std::string S() {
    static const char* const values[] = {"a", "tex_01.png", "Q\"uote", "line\nbreak", "\xC3\xA9<>&'", ""};
    return values[I(6)];
}
std::optional<int> MaybeInt() {
    if (!B()) return std::nullopt;
    return I(1000) - 100;
}
std::optional<float> MaybeFloat() {
    if (!B()) return std::nullopt;
    return F();
}
std::optional<bool> MaybeBool() {
    if (!B()) return std::nullopt;
    return B();
}
std::vector<float> Floats() {
    std::vector<float> values;
    const int count = I(5);
    for (int i = 0; i < count; i++) values.push_back(F());
    return values;
}
template <typename T, typename Make>
std::optional<T> Maybe(Make make) {
    if (!B()) return std::nullopt;
    return make();
}

Vertex V() {
    Vertex v;
    v.X = F(); v.Y = F(); v.Z = F(); v.U = F(); v.V = F(); v.Nx = F(); v.Ny = F(); v.Nz = F();
    return v;
}
SceneExporter::ZoomImage Zoom() {
    SceneExporter::ZoomImage z;
    z.Texture = I(500); z.X = F(); z.Y = F(); z.Width = F(); z.Height = F(); z.DepthTexture = MaybeInt();
    return z;
}
SceneExporter::WallSide Wall() {
    SceneExporter::WallSide w;
    w.X = I(64); w.Y = I(64); w.Level = I(5); w.Direction = I(4); w.Cut = I(3); w.Edge = MaybeInt(); w.Side = MaybeInt();
    return w;
}
SceneExporter::WallJunction Junction() {
    SceneExporter::WallJunction j;
    j.X = I(64); j.Y = I(64); j.Level = I(5); j.Flags = I(256); j.Frame = I(50); j.Down = B(); j.Roofed = B();
    return j;
}
SceneExporter::WallDepth Depth() {
    SceneExporter::WallDepth d;
    d.X = I(64); d.Y = I(64); d.Level = I(5); d.Configuration = I(30);
    return d;
}
SceneExporter::RoofSurface Roof() {
    SceneExporter::RoofSurface r;
    r.Part = S(); r.Style = Next(); r.Pitch = F(); r.File = S();
    return r;
}

void Print(const Base::Json& json) { std::printf("%s\n", json.ToString().c_str()); }

std::string Bits(float value) {
    std::uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    char text[16];
    std::snprintf(text, sizeof text, "%08x", bits);
    return text;
}

std::string Pair(std::pair<int, int> value) { return "(" + std::to_string(value.first) + ", " + std::to_string(value.second) + ")"; }

}  // namespace

void DumpScene() {
    for (int i = 0; i < 300; i++) {
        Print(V().ToJson());
        {
            SceneExporter::Texture t;
            t.File = S(); t.Width = I(512); t.Height = I(512); t.Encoding = S();
            Print(t.ToJson());
        }
        Print(Wall().ToJson());
        Print(Depth().ToJson());
        Print(Junction().ToJson());
        Print(Zoom().ToJson());
        {
            SceneExporter::RoofSurface r = Roof();
            Print(r.ToJson());
        }
        {
            SceneExporter::TerrainVertex t;
            t.X = F(); t.Y = F(); t.R = I(256); t.G = I(256); t.B = I(256);
            t.Dr = I(40) - 20; t.Dg = I(40) - 20; t.Db = I(40) - 20; t.Grass = I(5);
            Print(t.ToJson());
        }
        {
            SceneExporter::CensorRect c;
            c.X = F(); c.Y = F(); c.Width = F(); c.Height = F(); c.Depth = F();
            Print(c.ToJson());
        }
        {
            SceneExporter::SoundSourceRecord r;
            r.ObjectID = static_cast<std::int16_t>(I(65536) - 32768); r.Level = I(5); r.X = F(); r.Y = F(); r.Z = F();
            Print(r.ToJson());
        }
        {
            SceneExporter::SkillMeterRecord r;
            r.ObjectID = static_cast<std::int16_t>(I(65536) - 32768); r.SpriteId = I(9000); r.ProgressTenths = I(1000);
            r.X = F(); r.Y = F(); r.Level = I(5);
            Print(r.ToJson());
        }
        {
            SceneExporter::OverheadFeedbackRecord r;
            r.ObjectID = static_cast<std::int16_t>(I(65536) - 32768); r.Kind = S(); r.Text = S();
            r.BackgroundRgb = Next(); r.ForegroundRgb = Next(); r.Delta = I(200) - 100; r.X = F(); r.Y = F();
            r.Level = I(5); r.StackIndex = I(4); r.RemainingTicks = I(300);
            Print(r.ToJson());
        }
        {
            SceneExporter::SceneryType r;
            r.Guid = Next(); r.Name = S();
            Print(r.ToJson());
        }
        {
            std::vector<std::uint8_t> pixels(static_cast<std::size_t>(I(9)));
            for (auto& p : pixels) p = static_cast<std::uint8_t>(Next());
            SceneExporter::OverheadMapRecord r;
            r.Width = I(100); r.Height = I(100); r.SamplesPerTile = I(5); r.Pixels = pixels;
            Print(r.ToJson());
        }
        {
            const auto water = Maybe<SceneExporter::WaterSurface>([] {
                SceneExporter::WaterSurface w;
                w.Adjacency = I(16);
                w.Sprite = static_cast<std::uint16_t>(I(65536));
                for (int k = 0; k < 4; k++) w.Corners.push_back(static_cast<std::uint16_t>(I(300)));
                return w;
            });
            const auto floor = Maybe<SceneExporter::FloorSurface>([&] {
                SceneExporter::FloorSurface f;
                f.X = I(64); f.Y = I(64); f.Pattern = static_cast<std::uint16_t>(I(300)); f.Half = I(3); f.Level = I(5);
                f.Water = water;
                return f;
            });
            SceneExporter::Mesh m;
            m.Texture = I(300);
            m.ObjectID = I(1000) - 5;
            m.Depth = F();
            const int vertexCount = I(4);
            for (int k = 0; k < vertexCount; k++) m.Vertices.push_back(V());
            m.Level = I(5);
            m.Room = MaybeInt();
            m.Unlit = B();
            m.Floor = floor;
            m.NearTexture = MaybeInt();
            m.FarTexture = MaybeInt();
            m.Layer = MaybeInt();
            m.Roof = Maybe<SceneExporter::RoofSurface>(Roof);
            m.Shadow = MaybeInt();
            m.ShadowBrightness = MaybeInt();
            m.FloorShadow = Maybe<SceneExporter::ZoomImage>(Zoom);
            m.FloorShadowNear = Maybe<SceneExporter::ZoomImage>(Zoom);
            m.FloorShadowFar = Maybe<SceneExporter::ZoomImage>(Zoom);
            if (B()) m.Tint = Floats();
            m.Indicator = MaybeBool();
            m.Raised = MaybeBool();
            if (B()) { const int a = I(9); const int b = I(9); m.FoundationSide = std::vector<int>{a, b}; }
            if (B()) m.FoundationTop = std::vector<int>{I(9)};
            Print(m.ToJson());
        }
        {
            SceneExporter::SceneSprite s;
            s.Texture = I(400); s.X = F(); s.Y = F(); s.Width = I(300); s.Height = I(300); s.Flip = B();
            s.ObjectID = static_cast<std::int16_t>(I(65536) - 32768); s.Depth = F(); s.Layer = I(40);
            s.DepthTexture = MaybeInt();
            s.DepthNear = MaybeFloat();
            s.DepthFar = MaybeFloat();
            s.Wall = Maybe<SceneExporter::WallSide>(Wall);
            s.Level = I(5);
            s.Room = MaybeInt();
            s.Junction = Maybe<SceneExporter::WallJunction>(Junction);
            s.ArchitectureDepth = Maybe<SceneExporter::WallDepth>(Depth);
            s.Near = Maybe<SceneExporter::ZoomImage>(Zoom);
            s.Far = Maybe<SceneExporter::ZoomImage>(Zoom);
            s.Shadow = MaybeInt();
            s.ShadowBrightness = MaybeInt();
            s.FloorShadow = Maybe<SceneExporter::ZoomImage>(Zoom);
            s.FloorShadowNear = Maybe<SceneExporter::ZoomImage>(Zoom);
            s.FloorShadowFar = Maybe<SceneExporter::ZoomImage>(Zoom);
            s.HideAtFarZoom = MaybeBool();
            s.DynamicShadow = MaybeBool();
            Print(s.ToJson());
        }
        {
            SceneLighting::State state;
            if (B()) {
                SceneLighting::Light light;
                light.X = F(); light.Y = F(); light.Toward = F(); light.Strength = I(100); light.Level = I(5); light.Fire = B();
                state.Lights = std::vector<SceneLighting::Light>{light};
            }
            if (B()) {
                SceneLighting::Window window;
                window.X = I(64); window.Y = I(64); window.Level = I(5); window.Side = I(5) - 1;
                state.Windows = std::vector<SceneLighting::Window>{window};
            }
            state.Outside = {static_cast<std::uint8_t>(I(256)), static_cast<std::uint8_t>(I(256)), static_cast<std::uint8_t>(I(256))};
            SceneLighting::Room room;
            room.Id = I(300); room.Outside = B(); room.Ambient = I(255); room.Daylight = I(255);
            room.R = static_cast<std::uint8_t>(I(256)); room.G = static_cast<std::uint8_t>(I(256)); room.B = static_cast<std::uint8_t>(I(256));
            state.Rooms = {room};
            state.Backdrop = {static_cast<std::uint8_t>(I(256)), static_cast<std::uint8_t>(I(256)), static_cast<std::uint8_t>(I(256))};
            state.Minutes = I(1440);
            state.Phase = I(4);
            Print(SceneLighting::ToJson(state));
        }
    }
    for (int mask = 0; mask < 300; mask++) {
        const auto values = SceneExporter::ShadowLookupValues(mask);
        std::printf("shadow %d %s %d,%d,%d,%d %d\n", mask, SceneExporter::ShadowMaskIsValid(mask) ? "True" : "False", values[0],
                    values[1], values[2], values[3], SceneExporter::RotateShadowId(mask, mask % 7 - 2));
    }
    for (int type = 0; type < 9; type++)
        for (int k = 0; k <= 16; k++)
            std::printf("lookup %d %d %s\n", type, k, Bits(SceneExporter::ShadowLookup(type, static_cast<float>(k) / 16.0f)).c_str());
    for (int k = 0; k < 400; k++) {
        const int types[4] = {I(8), I(8), I(8), I(8)};
        const float u = std::fmod(F(), 1.0f);
        const float v = std::fmod(F(), 1.0f);
        std::printf("shade %s\n", Bits(SceneExporter::EvaluateFloorShadowShade(types, u, v)).c_str());
    }
    for (int style = 0; style < 300; style += 7)
        for (int zoom = 0; zoom < 3; zoom++)
            std::printf("wall %d %d %d %d %d %s %d\n", style, zoom, SceneExporter::WallMaskId(static_cast<std::uint16_t>(style), false, zoom),
                        SceneExporter::WallMaskId(static_cast<std::uint16_t>(style), true, zoom),
                        SceneExporter::NormalizedWallStyle(static_cast<std::uint16_t>(style)),
                        SceneExporter::IsSolidWallStyle(style) ? "True" : "False",
                        SceneExporter::WallPatternId(static_cast<std::uint16_t>(style), zoom));
    for (int diag = 0; diag < 2; diag++)
        for (int camera = -2; camera < 6; camera++)
            std::printf("diag %d %d %s\n", diag, camera, Pair(SceneExporter::DiagonalFacingSlotAndSide(diag == 0 ? 0x10 : 0x20, camera)).c_str());
    for (int k = 0; k < 200; k++) {
        const float a = F(), b = F(), c = F();
        const int w = I(200), h = I(200);
        const int scale = B() ? 2 : 1;
        const auto slot = SceneExporter::RuntimeSlotSpeechImagePosition(a, b, c, w, h, scale);
        const float d = F(), e = F(), f = F();
        const int height = I(200);
        const auto left = static_cast<std::int16_t>(I(100));
        const auto top = static_cast<std::int16_t>(I(100));
        const int scale2 = B() ? 2 : 1;
        const auto sprite = SceneExporter::RuntimeSlotSpritePosition(d, e, f, height, left, top, scale2);
        std::printf("slot %s %s\n", Pair(slot).c_str(), Pair(sprite).c_str());
    }
    for (const int zoom : {-1, 0, 1, 2, 3, 4}) std::printf("story %d %d\n", zoom, SceneExporter::CutawayStoryPixels(zoom));
    for (int k = 0; k < 40; k++) {
        const int lotSize = 8 + I(40);
        std::vector<int> junctions(SceneExporter::Size * SceneExporter::Size);
        std::optional<std::vector<bool>> cut;
        if (B()) {
            cut = std::vector<bool>();
            for (int n = 0; n < lotSize * lotSize; n++) cut->push_back(B());
        }
        for (int step = 0; step < 60; step++) {
            const int x = I(lotSize), y = I(lotSize);
            const auto segments = static_cast<std::uint8_t>(I(64));
            const auto s0 = static_cast<std::uint8_t>(I(16));
            const auto s1 = static_cast<std::uint8_t>(I(16));
            std::optional<std::uint8_t> diagonal;
            if (B()) diagonal = static_cast<std::uint8_t>(I(16));
            SceneExporter::PopulateTileJunctionFlags(junctions, lotSize, x, y, segments, s0, s1, diagonal, SceneExporter::Size,
                                                     cut ? &*cut : nullptr);
        }
        std::uint64_t hash = 14695981039346656037ULL;
        for (const int j : junctions) hash = (hash ^ static_cast<std::uint32_t>(j)) * 1099511628211ULL;
        std::printf("junction %d %016llx\n", lotSize, static_cast<unsigned long long>(hash));
    }
    for (int k = 0; k < 40; k++) {
        const int orientation = I(4);
        const int w = 20 + I(30);
        const int h = 20 + I(30);
        const SimsSimulation::LotCamera camera(orientation, w, h);
        const int sx = I(20), sy = I(20);
        const auto tiles = SceneExporter::CutawayRectangle(camera, sx, sy, 20 + I(30));
        std::string line = "cutaway";
        for (const auto& tile : tiles) line += " " + std::to_string(tile.first) + "," + std::to_string(tile.second);
        std::printf("%s\n", line.c_str());
    }
    // Records that Build produces; every member is written, nulls as null.
    const auto Spr = [] {
        SceneExporter::SceneSprite s;
        s.Texture = I(400);
        s.X = F();
        s.Y = F();
        s.Width = I(300);
        s.Height = I(300);
        s.Flip = B();
        s.ObjectID = static_cast<std::int16_t>(I(65536) - 32768);
        s.Depth = F();
        s.Layer = I(40);
        return s;
    };
    const auto Msh = [] {
        SceneExporter::Mesh m;
        m.Texture = I(300);
        m.ObjectID = I(1000) - 5;
        m.Depth = F();
        const int n = I(3);
        for (int i = 0; i < n; i++) m.Vertices.push_back(V());
        m.Level = I(5);
        return m;
    };
    const auto Tex = [] {
        SceneExporter::Texture t;
        t.File = S();
        t.Width = I(512);
        t.Height = I(512);
        t.Encoding = S();
        return t;
    };
    const auto Ovr = [] {
        SceneExporter::OverheadMapRecord r;
        const int n = I(6);  // the C# builds the pixels before it reads the sizes
        for (int p = 0; p < n; p++) r.Pixels.push_back(static_cast<std::uint8_t>(Next()));
        r.Width = I(100);
        r.Height = I(100);
        r.SamplesPerTile = I(5);
        return r;
    };
    const auto Feedback = [] {
        std::optional<std::vector<SceneExporter::OverheadFeedbackRecord>> result;
        if (B()) {
            SceneExporter::OverheadFeedbackRecord r;
            r.ObjectID = static_cast<std::int16_t>(I(65536) - 32768);
            r.Kind = S();
            r.Text = S();
            r.BackgroundRgb = Next();
            r.ForegroundRgb = Next();
            r.Delta = I(200) - 100;
            r.X = F();
            r.Y = F();
            r.Level = I(5);
            r.StackIndex = I(4);
            r.RemainingTicks = I(300);
            result = std::vector{r};
        }
        return result;
    };
    const auto Meters = [] {
        std::optional<std::vector<SceneExporter::SkillMeterRecord>> result;
        if (B()) {
            SceneExporter::SkillMeterRecord r;
            r.ObjectID = static_cast<std::int16_t>(I(65536) - 32768);
            r.SpriteId = I(9000);
            r.ProgressTenths = I(1000);
            r.X = F();
            r.Y = F();
            r.Level = I(5);
            result = std::vector{r};
        }
        return result;
    };
    const auto Light = [] {
        std::optional<SimsSimulation::SceneLighting::State> result;
        if (B()) {
            SimsSimulation::SceneLighting::State st;
            st.Outside = {static_cast<std::uint8_t>(I(256)), static_cast<std::uint8_t>(I(256)), static_cast<std::uint8_t>(I(256))};
            SimsSimulation::SceneLighting::Room room;
            room.Id = I(300);
            room.Outside = B();
            room.Ambient = I(255);
            room.Daylight = I(255);
            room.R = static_cast<std::uint8_t>(I(256));
            room.G = static_cast<std::uint8_t>(I(256));
            room.B = static_cast<std::uint8_t>(I(256));
            st.Rooms.push_back(room);
            st.Backdrop = {static_cast<std::uint8_t>(I(256)), static_cast<std::uint8_t>(I(256)), static_cast<std::uint8_t>(I(256))};
            st.Minutes = I(1440);
            st.Phase = I(4);
            result = st;
        }
        return result;
    };
    const auto Floats = [] {
        std::vector<float> v;
        const int n = I(5);
        for (int i = 0; i < n; i++) v.push_back(F());
        return v;
    };
    const auto Sprites = [&](int range) {
        std::vector<SceneExporter::SceneSprite> v;
        const int n = I(range);
        for (int i = 0; i < n; i++) v.push_back(Spr());
        return v;
    };
    const auto Textures = [&] {
        std::vector<SceneExporter::Texture> v;
        const int n = I(3);
        for (int i = 0; i < n; i++) v.push_back(Tex());
        return v;
    };
    const auto Censors = [] {
        std::vector<SceneExporter::CensorRect> v;
        const int n = I(2);
        for (int i = 0; i < n; i++) v.push_back({F(), F(), F(), F(), F()});
        return v;
    };
    for (int k = 0; k < 60; k++) {
        SceneExporter::ExportedLotScene scene;
        std::optional<SceneExporter::CutawaySceneDelta> delta;
        if (B()) {
            SceneExporter::CutawaySceneDelta d;
            d.BaseRevision = I(1000);
            d.TextureStart = I(50);
            d.StaticStart = I(50);
            d.RemoveCount = I(5);
            d.Textures = Textures();
            d.Sprites = Sprites(3);
            delta = d;
        }
        scene.House = static_cast<std::int16_t>(I(100));
        scene.Width = F();
        scene.Height = F();
        scene.LotSize = I(64);
        {
            const int a = I(3), b = I(4);
            scene.FloorDiagonals = {a, b};
        }
        {
            const auto a = static_cast<std::int16_t>(I(300));
            const auto b = static_cast<std::int16_t>(I(300));
            scene.TerrainHeights = {a, b};
        }
        scene.CameraOrientation = I(4);
        scene.OriginX = F();
        scene.OriginY = F();
        scene.WallMode = S();
        scene.RoofsVisible = B();
        scene.ViewLevel = I(5);
        scene.Stories = I(4);
        scene.Lighting = Light();
        scene.Textures = Textures();
        scene.Sprites = Sprites(3);
        {
            const int n = I(2);
            for (int i = 0; i < n; i++) {
                SceneExporter::SoundSourceRecord r;
                r.ObjectID = static_cast<std::int16_t>(I(300));
                r.Level = I(5);
                r.X = F();
                r.Y = F();
                r.Z = F();
                scene.SoundSources.push_back(r);
            }
        }
        {
            const int n = I(2);
            for (int i = 0; i < n; i++) {
                SceneExporter::TerrainVertex t;
                t.X = F();
                t.Y = F();
                t.R = I(256);
                t.G = I(256);
                t.B = I(256);
                t.Dr = I(40) - 20;
                t.Dg = I(40) - 20;
                t.Db = I(40) - 20;
                t.Grass = I(5);
                scene.Terrain.push_back(t);
            }
        }
        scene.PlacementLift = F();
        {
            const int n = I(2);
            for (int i = 0; i < n; i++) scene.Meshes.push_back(Msh());
        }
        scene.CensorRects = Censors();
        {
            const std::string a = S(), b = S();
            scene.Limitations = {a, b};
        }
        scene.MissingResources = {S()};
        if (B()) scene.OverheadMap = Ovr();
        scene.OverheadFeedback = Feedback();
        scene.SkillMeters = Meters();
        if (B()) scene.VoxelMap = Ovr();
        if (B()) {
            std::vector<std::vector<SceneExporter::SceneSprite>> groups;
            groups.push_back(Sprites(3));
            groups.emplace_back();
            scene.Scenery = std::move(groups);
        }
        if (B()) {
            const int a = I(9), b = I(9);
            scene.NonInteractiveObjectIds = std::vector<int>{a, b};
        }
        if (B()) {
            const std::uint32_t guid = Next();
            scene.SceneryTypes = std::vector<SceneExporter::SceneryType>{{guid, S()}};
        }
        scene.LotThumbnail = B();
        if (B()) scene.ThumbnailFootprintMinX = F();
        if (B()) scene.ThumbnailFootprintMaxX = F();
        if (B()) scene.ThumbnailFootprintMaxY = F();
        if (B()) {
            const auto a = static_cast<std::uint8_t>(I(256));
            const auto b = static_cast<std::uint8_t>(I(256));
            const auto c = static_cast<std::uint8_t>(I(256));
            scene.RoofStories = std::vector<std::uint8_t>{a, b, c};
        }
        if (B()) scene.OverhangLift = Floats();
        if (B()) {
            const int a = I(9), b = I(9);
            scene.FloorRooms = std::vector<int>{a, b};
        }
        if (B()) scene.FloorLifts = Floats();
        scene.Delta = delta;
        Print(scene.ToJson());

        SceneExporter::DirectAnimationFrame frame;
        frame.BaseRevision = I(1000);
        frame.Sequence = I(1000);
        frame.Updates = I(1000);
        frame.TextureStart = I(50);
        frame.Lighting = Light();
        frame.Textures = Textures();
        frame.Sprites = Sprites(3);
        {
            const int n = I(3);
            for (int i = 0; i < n; i++) {
                SceneExporter::DirectAnimationMesh m;
                m.Texture = I(300);
                m.ObjectID = I(300);
                m.Depth = F();
                m.Level = I(5);
                m.Room = MaybeInt();
                if (B()) m.FloorShadow = Zoom();
                if (B()) m.FloorShadowNear = Zoom();
                if (B()) m.FloorShadowFar = Zoom();
                const int vertices = I(3);
                for (int j = 0; j < vertices; j++) m.Vertices.push_back(V());
                m.ShiftX = F();
                m.ShiftY = F();
                if (B()) m.Tint = Floats();
                if (B()) m.Indicator = B();
                frame.Meshes.push_back(std::move(m));
            }
        }
        frame.CensorRects = Censors();
        frame.OverheadFeedback = Feedback();
        frame.SkillMeters = Meters();
        if (B()) frame.VoxelMap = Ovr();
        frame.VoxelMapUpdated = B();
        if (B()) {
            const int a = I(9), b = I(9);
            frame.NonInteractiveObjectIds = std::vector<int>{a, b};
        }
        Print(frame.ToJson());
    }
    // PlacementGhost / WallPaintGhost over generated scene files.
    SimsSimulation::InMemorySessionAssets::EnableRoot("/oracle-mem");
    const auto Zoom2 = [](const std::string& name) -> std::string {
        if (!B()) return "";
        std::string text = ",\"" + name + "\":{\"texture\":" + std::to_string(I(12)) + ",\"x\":1.5,\"y\":2,\"width\":3,\"height\":4";
        if (B()) text += ",\"depthTexture\":" + std::to_string(I(12));
        return text + "}";
    };
    const auto SceneText = [&](bool vertices) {
        std::string sb = "{\"cameraOrientation\":" + std::to_string(I(4));
        if (B()) {
            const int a = 20 + I(40), b = 20 + I(40), c = 1 + I(3), d = 1 + I(3);
            sb += ",\"lotWidth\":" + std::to_string(a) + ",\"lotHeight\":" + std::to_string(b) + ",\"viewLevel\":" + std::to_string(c) +
                  ",\"stories\":" + std::to_string(d);
        }
        if (vertices) sb += ",\"terrainVertices\":[{\"x\":1.5,\"y\":2.5}]";
        sb += ",\"textures\":[";
        for (int t = 0; t < 12; t++)
            sb += std::string(t > 0 ? "," : "") + "{\"file\":\"t" + std::to_string(t) + ".rgba\",\"width\":8,\"height\":" + std::to_string(8 + t) +
                  ",\"encoding\":\"rgba\"}";
        sb += "],\"sprites\":[";
        const int count = 4 + I(6);
        for (int s = 0; s < count; s++) {
            sb += s > 0 ? "," : "";
            sb += "{\"texture\":" + std::to_string(I(12));
            sb += ",\"x\":" + std::to_string(I(200) - 100);
            if (B()) sb += ".25";
            sb += ",\"y\":" + std::to_string(I(200) - 100);
            sb += ",\"width\":" + std::to_string(1 + I(50));
            sb += ",\"height\":" + std::to_string(1 + I(50));
            sb += ",\"objectID\":" + std::to_string(I(4));
            sb += ",\"depth\":" + std::to_string(I(100)) + ".5";
            if (B()) sb += ",\"depthTexture\":" + std::to_string(I(12));
            sb += Zoom2("near");
            sb += Zoom2("far");
            if (I(3) == 0) {
                const int x = I(3), y = I(3), level = 1 + I(2), direction = I(4);
                sb += ",\"wall\":{\"x\":" + std::to_string(x) + ",\"y\":" + std::to_string(y) + ",\"level\":" + std::to_string(level) +
                      ",\"direction\":" + std::to_string(direction) + "}";
            }
            sb += "}";
        }
        return sb + "]}";
    };
    const auto Store = [](const std::string& path, const std::string& text) {
        SimsSimulation::InMemorySessionAssets::StoreFile(path, std::vector<std::uint8_t>(text.begin(), text.end()));
    };
    const auto Run = [](const std::function<std::optional<Base::Json>()>& action) -> std::string {
        try {
            const auto result = action();
            return result ? result->ToString() : "null";
        } catch (const std::exception&) {
            return "throws";
        }
    };
    Store("/oracle-mem/ref.json", "{\"terrainVertices\":[{\"x\":4,\"y\":6.25}]}");
    for (int k = 0; k < 120; k++) {
        Store("/oracle-mem/scene.json", SceneText(B()));
        std::optional<std::string> reference;
        if (B()) reference = "/oracle-mem/ref.json";
        std::set<std::int16_t> ids;
        ids.insert(static_cast<std::int16_t>(I(4)));
        ids.insert(static_cast<std::int16_t>(I(4)));
        std::printf("placement %s\n", Run([&] { return SceneExporter::PlacementGhost("/oracle-mem/scene.json", ids, reference); }).c_str());
        std::set<std::tuple<int, int, int, int>> changed;
        for (int c = 0; c < 3; c++) {
            const int x = I(3), y = I(3), level = 1 + I(2), direction = I(4);
            changed.emplace(x, y, level, direction);
        }
        std::printf("wallpaint %s\n", Run([&] { return SceneExporter::WallPaintGhost("/oracle-mem/scene.json", changed, reference); }).c_str());
    }
    std::string hex;
    for (const auto b : SceneExporter::JunctionFrames()) {
        char text[4];
        std::snprintf(text, sizeof text, "%02X", b);
        hex += text;
    }
    std::printf("frames %s\n", hex.c_str());
}
