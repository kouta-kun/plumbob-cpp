#include "Base/FloatClass.hpp"
#include "Base/GsImage.hpp"
#include "Base/PaletteImage.hpp"
#include "SimsSDL/Core/LotScene.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>

#include "Base/Base64.hpp"
#include "Base/File.hpp"
#include "Base/Json.hpp"
#include "Base/Path.hpp"
#include "SimsEngine/World/RoomMap.hpp"
#include "SimsSimulation/BitmapCodec.hpp"
#include "SimsSimulation/InMemorySessionAssets.hpp"
#include "SimsSimulation/SceneExporter.hpp"

namespace SimsSDL {

namespace {

using Base::Json;
using Assets = SimsSimulation::InMemorySessionAssets;

constexpr long long TextureMemoryLimit = 512LL * 1024 * 1024;

// The reading half of what System.Text.Json does with the C# records: names are case-sensitive, unknown members
// are ignored, a required member must be there and every value must fit its type.
[[noreturn]] void Bad(std::string_view what) { throw ContentError("Invalid lot scene JSON: " + std::string(what)); }

const Json* Optional(const Json& object, std::string_view name) {
    const auto* value = object.Find(name);
    return value && !value->IsNull() ? value : nullptr;
}

const Json& Required(const Json& object, std::string_view name) {
    if (const auto* value = Optional(object, name)) return *value;
    Bad(name);
}

void Get(const Json& json, int& out) {
    const auto value = json.TryInt32();
    if (!value) Bad("expected an integer");
    out = *value;
}
void Get(const Json& json, std::int16_t& out) {
    const auto value = json.TryInt16();
    if (!value) Bad("expected a short");
    out = *value;
}
void Get(const Json& json, std::uint16_t& out) {
    const auto value = json.TryUInt16();
    if (!value) Bad("expected an unsigned short");
    out = *value;
}
void Get(const Json& json, std::uint32_t& out) {
    const auto value = json.TryUInt32();
    if (!value) Bad("expected an unsigned integer");
    out = *value;
}
void Get(const Json& json, std::uint8_t& out) {
    const auto value = json.TryByte();
    if (!value) Bad("expected a byte");
    out = *value;
}
void Get(const Json& json, float& out) {
    const auto value = json.TrySingle();
    if (!value) Bad("expected a number");
    out = *value;
}
void Get(const Json& json, bool& out) {
    if (!json.IsBool()) Bad("expected a boolean");
    out = json.GetBoolean();
}
void Get(const Json& json, std::string& out) {
    if (!json.IsString()) Bad("expected a string");
    out = json.GetString();
}

void Get(const Json& json, LotScene::Texture& out);
void Get(const Json& json, LotScene::Sprite& out);
void Get(const Json& json, LotScene::Mesh& out);
void Get(const Json& json, LotScene::MeshVertex& out);
void Get(const Json& json, LotScene::TerrainVertex& out);
void Get(const Json& json, LotScene::ZoomImage& out);
void Get(const Json& json, LotScene::WallSide& out);
void Get(const Json& json, LotScene::WallDepth& out);
void Get(const Json& json, LotScene::WallJunction& out);
void Get(const Json& json, LotScene::WaterSurface& out);
void Get(const Json& json, LotScene::FloorSurface& out);
void Get(const Json& json, LotScene::RoofSurface& out);
void Get(const Json& json, LotScene::SoundSource& out);
void Get(const Json& json, LotScene::SceneryType& out);
void Get(const Json& json, LotScene::OverheadMapData& out);
void Get(const Json& json, LotScene::CensorRect& out);
void Get(const Json& json, SceneLighting& out);
void Get(const Json& json, SceneLighting::RGB& out);
void Get(const Json& json, SceneLighting::Room& out);
void Get(const Json& json, SceneLighting::Light& out);
void Get(const Json& json, SceneLighting::Window& out);
void Get(const Json& json, OverheadFeedbackDescriptor& out);
void Get(const Json& json, SkillMeterDescriptor& out);
template <class T>
void Get(const Json& json, std::vector<T>& out);
template <class T>
void Get(const Json& json, std::deque<T>& out);
template <class T>
void Get(const Json& json, ::Base::CornerList<T>& out);
template <class T>
void Get(const Json& json, Base::ChunkedVector<T>& out);

template <class T>
void Get(const Json& json, std::vector<T>& out) {
    if (!json.IsArray()) Bad("expected an array");
    out.clear();
    out.reserve(json.Items().size());
    for (const auto& item : json.Items()) {
        T value{};
        Get(item, value);
        out.push_back(std::move(value));
    }
}

template <class T>
void Get(const Json& json, std::deque<T>& out) {
    if (!json.IsArray()) Bad("expected an array");
    out.clear();
    for (const auto& item : json.Items()) {
        T value{};
        Get(item, value);
        out.push_back(std::move(value));
    }
}

template <class T>
void Get(const Json& json, ::Base::CornerList<T>& out) {
    if (!json.IsArray()) Bad("expected an array");
    out.clear();
    for (const auto& item : json.Items()) {
        T value{};
        Get(item, value);
        out.push_back(value);
    }
}

template <class T>
void Get(const Json& json, Base::ChunkedVector<T>& out) {
    if (!json.IsArray()) Bad("expected an array");
    out.clear();
    for (const auto& item : json.Items()) {
        T value{};
        Get(item, value);
        out.push_back(std::move(value));
    }
}

template <class T>
void Get(const Json& json, std::optional<T>& out) {
    if (json.IsNull()) {
        out.reset();
        return;
    }
    T value{};
    Get(json, value);
    out = std::move(value);
}

template <class T>
void Req(const Json& object, std::string_view name, T& out) {
    Get(Required(object, name), out);
}

template <class T>
void Opt(const Json& object, std::string_view name, T& out) {
    if (const auto* value = object.Find(name)) Get(*value, out);
}

void Get(const Json& json, LotScene::Texture& out) {
    Req(json, "file", out.File);
    Req(json, "width", out.Width);
    Req(json, "height", out.Height);
    Opt(json, "encoding", out.Encoding);
}

void Get(const Json& json, LotScene::ZoomImage& out) {
    Req(json, "texture", out.Texture);
    Req(json, "x", out.X);
    Req(json, "y", out.Y);
    Req(json, "width", out.Width);
    Req(json, "height", out.Height);
    Opt(json, "depthTexture", out.DepthTexture);
}

void Get(const Json& json, LotScene::WallSide& out) {
    Opt(json, "cut", out.Cut);
    Req(json, "x", out.X);
    Req(json, "y", out.Y);
    Req(json, "level", out.Level);
    Req(json, "direction", out.Direction);
    Opt(json, "edge", out.Edge);
    Opt(json, "side", out.Side);
}

void Get(const Json& json, LotScene::WallDepth& out) {
    Req(json, "x", out.X);
    Req(json, "y", out.Y);
    Req(json, "level", out.Level);
    Req(json, "configuration", out.Configuration);
}

void Get(const Json& json, LotScene::WallJunction& out) {
    Req(json, "x", out.X);
    Req(json, "y", out.Y);
    Req(json, "level", out.Level);
    Req(json, "flags", out.Flags);
    Req(json, "frame", out.Frame);
    Req(json, "down", out.Down);
    Opt(json, "roofed", out.Roofed);
}

void Get(const Json& json, LotScene::Sprite& out) {
    Req(json, "texture", out.Texture);
    Req(json, "x", out.X);
    Req(json, "y", out.Y);
    Req(json, "width", out.Width);
    Req(json, "height", out.Height);
    Req(json, "flip", out.Flip);
    Opt(json, "objectID", out.ObjectID);
    Opt(json, "shadow", out.Shadow);
    Opt(json, "shadowBrightness", out.ShadowBrightness);
    Opt(json, "floorShadow", out.FloorShadow);
    Opt(json, "floorShadowNear", out.FloorShadowNear);
    Opt(json, "floorShadowFar", out.FloorShadowFar);
    Opt(json, "layer", out.Layer);
    Opt(json, "depth", out.Depth);
    Opt(json, "depthTexture", out.DepthTexture);
    Opt(json, "depthNear", out.DepthNear);
    Opt(json, "depthFar", out.DepthFar);
    Opt(json, "wall", out.Wall);
    Opt(json, "junction", out.Junction);
    Opt(json, "architectureDepth", out.ArchitectureDepth);
    Opt(json, "room", out.Room);
    Opt(json, "level", out.Level);
    Opt(json, "near", out.Near);
    Opt(json, "far", out.Far);
    Opt(json, "hideAtFarZoom", out.HideAtFarZoom);
    Opt(json, "dynamicShadow", out.DynamicShadow);
}

void Get(const Json& json, LotScene::MeshVertex& out) {
    Req(json, "x", out.X);
    Req(json, "y", out.Y);
    Req(json, "z", out.Z);
    Req(json, "u", out.U);
    Req(json, "v", out.V);
    Req(json, "nx", out.NX);
    Req(json, "ny", out.NY);
    Req(json, "nz", out.NZ);
}

void Get(const Json& json, LotScene::WaterSurface& out) {
    Req(json, "adjacency", out.Adjacency);
    Req(json, "sprite", out.Sprite);
    Req(json, "corners", out.Corners);
}

void Get(const Json& json, LotScene::FloorSurface& out) {
    Req(json, "x", out.X);
    Req(json, "y", out.Y);
    Req(json, "pattern", out.Pattern);
    Req(json, "half", out.Half);
    Opt(json, "water", out.Water);
    Opt(json, "level", out.Level);
}

void Get(const Json& json, LotScene::RoofSurface& out) {
    Opt(json, "part", out.Part);
    Req(json, "style", out.Style);
    Req(json, "pitch", out.Pitch);
    Req(json, "file", out.File);
}

void Get(const Json& json, LotScene::Mesh& out) {
    Opt(json, "room", out.Room);
    Opt(json, "shadow", out.Shadow);
    Opt(json, "shadowBrightness", out.ShadowBrightness);
    Opt(json, "floorShadow", out.FloorShadow);
    Opt(json, "floorShadowNear", out.FloorShadowNear);
    Opt(json, "floorShadowFar", out.FloorShadowFar);
    Opt(json, "roof", out.Roof);
    Opt(json, "floor", out.Floor);
    Opt(json, "level", out.Level);
    Opt(json, "layer", out.Layer);
    Opt(json, "unlit", out.Unlit);
    Req(json, "texture", out.Texture);
    Req(json, "objectID", out.ObjectID);
    Req(json, "depth", out.Depth);
    Req(json, "vertices", out.Vertices);
    Opt(json, "nearTexture", out.NearTexture);
    Opt(json, "farTexture", out.FarTexture);
    Opt(json, "tint", out.Tint);
    Opt(json, "indicator", out.Indicator);
    Opt(json, "raised", out.Raised);
    Opt(json, "foundationSide", out.FoundationSide);
    Opt(json, "foundationTop", out.FoundationTop);
}

void Get(const Json& json, LotScene::TerrainVertex& out) {
    Req(json, "x", out.X);
    Req(json, "y", out.Y);
    Req(json, "r", out.R);
    Req(json, "g", out.G);
    Req(json, "b", out.B);
    Opt(json, "dr", out.DR);
    Opt(json, "dg", out.DG);
    Opt(json, "db", out.DB);
    Opt(json, "grass", out.Grass);
}

void Get(const Json& json, LotScene::SoundSource& out) {
    Req(json, "objectID", out.ObjectID);
    Req(json, "level", out.Level);
    Req(json, "x", out.X);
    Req(json, "y", out.Y);
    Req(json, "z", out.Z);
}

void Get(const Json& json, LotScene::SceneryType& out) {
    Req(json, "guid", out.Guid);
    Req(json, "name", out.Name);
}

void Get(const Json& json, LotScene::OverheadMapData& out) {
    Req(json, "width", out.Width);
    Req(json, "height", out.Height);
    Req(json, "samplesPerTile", out.SamplesPerTile);
    std::string pixels;
    Req(json, "pixels", pixels);
    out.Pixels = Base::FromBase64(pixels);
}

void Get(const Json& json, LotScene::CensorRect& out) {
    Req(json, "x", out.X);
    Req(json, "y", out.Y);
    Req(json, "width", out.Width);
    Req(json, "height", out.Height);
    Req(json, "depth", out.Depth);
}

void Get(const Json& json, SceneLighting::RGB& out) {
    Req(json, "r", out.R);
    Req(json, "g", out.G);
    Req(json, "b", out.B);
}

void Get(const Json& json, SceneLighting::Room& out) {
    Req(json, "id", out.Id);
    Req(json, "outside", out.Outside);
    Req(json, "ambient", out.Ambient);
    Req(json, "daylight", out.Daylight);
    Req(json, "r", out.R);
    Req(json, "g", out.G);
    Req(json, "b", out.B);
}

void Get(const Json& json, SceneLighting::Light& out) {
    Req(json, "x", out.X);
    Req(json, "y", out.Y);
    Req(json, "toward", out.Toward);
    Req(json, "strength", out.Strength);
    Req(json, "level", out.Level);
    Opt(json, "fire", out.Fire);
}

void Get(const Json& json, SceneLighting::Window& out) {
    Req(json, "x", out.X);
    Req(json, "y", out.Y);
    Req(json, "level", out.Level);
    Opt(json, "side", out.Side);
}

void Get(const Json& json, SceneLighting& out) {
    Req(json, "outside", out.Outside);
    Req(json, "rooms", out.Rooms);
    Opt(json, "minutes", out.Minutes);
    Opt(json, "phase", out.Phase);
    Opt(json, "lights", out.Lights);
    Opt(json, "windows", out.Windows);
    Opt(json, "backdrop", out.Backdrop);
}

void Get(const Json& json, OverheadFeedbackDescriptor& out) {
    Opt(json, "objectID", out.ObjectID);
    Opt(json, "kind", out.Kind);
    Opt(json, "text", out.Text);
    Opt(json, "backgroundRgb", out.BackgroundRgb);
    Opt(json, "foregroundRgb", out.ForegroundRgb);
    Opt(json, "delta", out.Delta);
    Opt(json, "x", out.X);
    Opt(json, "y", out.Y);
    Opt(json, "level", out.Level);
    Opt(json, "stackIndex", out.StackIndex);
    Opt(json, "remainingTicks", out.RemainingTicks);
}

void Get(const Json& json, SkillMeterDescriptor& out) {
    Opt(json, "objectID", out.ObjectID);
    Opt(json, "spriteId", out.SpriteId);
    Opt(json, "progressTenths", out.ProgressTenths);
    Opt(json, "x", out.X);
    Opt(json, "y", out.Y);
    Opt(json, "level", out.Level);
}

void ValidateTextureFile(const std::string& path) {
    if (path.empty()) throw ContentError("Invalid resource path");
    std::size_t start = 0;
    for (std::size_t i = 0; i <= path.size(); i++) {
        if (i < path.size() && path[i] != '/' && path[i] != '\\') {
            if (path[i] == ':' || path[i] == '\0') throw ContentError("Invalid resource path: " + path);
            continue;
        }
        const auto segment = std::string_view(path).substr(start, i - start);
        if (segment.empty() || segment == "." || segment == "..") throw ContentError("Invalid resource path: " + path);
        start = i + 1;
    }
}

void ValidateTextureMetadata(const std::vector<LotScene::Texture>& textures) {
    long long budget = TextureMemoryLimit;
    for (const auto& texture : textures) {
        if (texture.Width <= 0 || texture.Height <= 0 || texture.Width > 4096 || texture.Height > 4096)
            throw ContentError("Invalid lot texture dimensions");
        ValidateTextureFile(texture.File);
        budget -= texture.ByteSize();
        if (budget < 0) throw ContentError("Lot texture memory limit exceeded");
    }
}

std::string ParentDirectory(const std::string& path) {
    const auto parent = Base::Path::GetDirectoryName(Base::GetFullPath(path));
    if (!parent) throw ContentError("Lot scene path has no parent directory");
    return *parent;
}

template <class T>
bool Finite(T value) {
    return Base::IsFinite(value);
}

// LotScene.FromExported: the exporter's structs straight to the client's, with no JSON between them. The exporter keeps
// its copy (cutaways and animation frames start from it); this builds only the client's.
using Exporter = SimsSimulation::SceneExporter;

template <class Out, class List, class Convert>
std::vector<Out> Each(const List& source, Convert convert, std::size_t room = 0) {
    std::vector<Out> result;
    result.reserve(source.size() + room);
    for (const auto& item : source) result.push_back(convert(item));
    return result;
}
template <class In, class Convert>
auto Maybe(const std::optional<In>& source, Convert convert) -> std::optional<decltype(convert(*source))> {
    if (!source) return std::nullopt;
    return convert(*source);
}

std::optional<LotScene::ZoomImage> ToZoomImage(const std::optional<Exporter::ZoomImage>& source) {
    return Maybe(source, [](const Exporter::ZoomImage& z) {
        return LotScene::ZoomImage{z.Texture, z.X, z.Y, z.Width, z.Height, z.DepthTexture};
    });
}

LotScene::Sprite ToSprite(const Exporter::SceneSprite& s) {
    LotScene::Sprite out;
    out.Texture = s.Texture;
    out.X = s.X;
    out.Y = s.Y;
    out.Width = static_cast<float>(s.Width);
    out.Height = static_cast<float>(s.Height);
    out.Flip = s.Flip;
    if (s.ObjectID != 0) out.ObjectID = s.ObjectID;
    out.Depth = s.Depth;
    out.Layer = s.Layer;
    out.DepthTexture = s.DepthTexture;
    out.DepthNear = s.DepthNear;
    out.DepthFar = s.DepthFar;
    out.Wall = Maybe(s.Wall, [](const Exporter::WallSide& w) {
        return LotScene::WallSide{w.Cut, w.X, w.Y, w.Level, w.Direction, w.Edge, w.Side};
    });
    out.Level = s.Level;
    out.Room = s.Room;
    out.Junction = Maybe(s.Junction, [](const Exporter::WallJunction& j) {
        return LotScene::WallJunction{j.X, j.Y, j.Level, j.Flags, j.Frame, j.Down, j.Roofed};
    });
    out.ArchitectureDepth = Maybe(s.ArchitectureDepth, [](const Exporter::WallDepth& d) {
        return LotScene::WallDepth{d.X, d.Y, d.Level, d.Configuration};
    });
    out.Near = ToZoomImage(s.Near);
    out.Far = ToZoomImage(s.Far);
    out.HideAtFarZoom = s.HideAtFarZoom;
    out.DynamicShadow = s.DynamicShadow;
    out.Shadow = s.Shadow;
    out.ShadowBrightness = s.ShadowBrightness;
    out.FloorShadow = ToZoomImage(s.FloorShadow);
    out.FloorShadowNear = ToZoomImage(s.FloorShadowNear);
    out.FloorShadowFar = ToZoomImage(s.FloorShadowFar);
    return out;
}

LotScene::Mesh ToMesh(const Exporter::Mesh& m) {
    LotScene::Mesh out;
    out.Texture = m.Texture;
    out.ObjectID = m.ObjectID;
    out.Depth = m.Depth;
    out.Vertices = Each<LotScene::MeshVertex>(m.Vertices, [](const Exporter::Vertex& v) {
        return LotScene::MeshVertex{v.X, v.Y, v.Z, v.U, v.V, v.Nx, v.Ny, v.Nz};
    });
    out.Level = m.Level;
    out.Room = m.Room;
    out.Unlit = m.Unlit;
    out.Floor = Maybe(m.Floor, [](const Exporter::FloorSurface& floor) {
        return LotScene::FloorSurface{floor.X, floor.Y, floor.Pattern, floor.Half,
                                      Maybe(floor.Water,
                                            [](const Exporter::WaterSurface& water) {
                                                return LotScene::WaterSurface{water.Adjacency, water.Sprite, water.Corners};
                                            }),
                                      floor.Level};
    });
    out.NearTexture = m.NearTexture;
    out.FarTexture = m.FarTexture;
    out.Raised = m.Raised;
    out.FoundationSide = m.FoundationSide;
    out.FoundationTop = m.FoundationTop;
    out.Layer = m.Layer;
    out.Roof = Maybe(m.Roof, [](const Exporter::RoofSurface& roof) {
        return LotScene::RoofSurface{roof.Part, roof.Style, roof.Pitch, roof.File};
    });
    out.Shadow = m.Shadow;
    out.ShadowBrightness = m.ShadowBrightness;
    out.FloorShadow = ToZoomImage(m.FloorShadow);
    out.FloorShadowNear = ToZoomImage(m.FloorShadowNear);
    out.FloorShadowFar = ToZoomImage(m.FloorShadowFar);
    out.Tint = m.Tint;
    out.Indicator = m.Indicator;
    return out;
}

LotScene::TerrainVertex ToTerrainVertex(const Exporter::TerrainVertex& v, float y) {
    const auto Byte = [](int value) { return static_cast<std::uint8_t>(value); };
    return LotScene::TerrainVertex{v.X,        y,          Byte(v.R),  Byte(v.G),  Byte(v.B),
                                   Byte(v.Dr), Byte(v.Dg), Byte(v.Db), Byte(v.Grass)};
}

SceneLighting ToLighting(const SimsSimulation::SceneLighting::State& state) {
    using Source = SimsSimulation::SceneLighting;
    const auto ToRgb = [](const Source::RGB& c) { return SceneLighting::RGB{c.R, c.G, c.B}; };
    SceneLighting out;
    out.Outside = ToRgb(state.Outside);
    out.Rooms = Each<SceneLighting::Room>(state.Rooms, [](const Source::Room& r) {
        return SceneLighting::Room{r.Id, r.Outside, r.Ambient, r.Daylight, r.R, r.G, r.B};
    });
    out.Minutes = state.Minutes;
    out.Phase = state.Phase;
    if (state.Lights)
        out.Lights = Each<SceneLighting::Light>(*state.Lights, [](const Source::Light& l) {
            return SceneLighting::Light{l.X, l.Y, l.Toward, l.Strength, l.Level, l.Fire};
        });
    if (state.Windows)
        out.Windows = Each<SceneLighting::Window>(*state.Windows, [](const Source::Window& w) {
            return SceneLighting::Window{w.X, w.Y, w.Level, w.Side};
        });
    out.Backdrop = ToRgb(state.Backdrop);
    return out;
}

LotScene::OverheadMapData ToMap(const Exporter::OverheadMapRecord& map) {
    return LotScene::OverheadMapData{map.Width, map.Height, map.SamplesPerTile, map.Pixels};
}

LotScene FromExported(const Exporter::ExportedLotScene& payload) {
    LotScene s;
    s.SchemaVersion = 1;
    s.House = payload.House;
    s.Width = payload.Width;
    s.Height = payload.Height;
    s.LotWidth = payload.LotSize;
    s.LotHeight = payload.LotSize;
    s.FloorDiagonals = Each<std::uint8_t>(payload.FloorDiagonals, [](int d) { return static_cast<std::uint8_t>(d); });
    s.FloorRooms = payload.FloorRooms;
    s.FloorLifts = payload.FloorLifts;
    s.TerrainHeights = payload.TerrainHeights;
    s.CameraOrientation = payload.CameraOrientation;
    s.OriginX = payload.OriginX;
    s.OriginY = payload.OriginY;
    s.WallMode = payload.WallMode;
    s.RoofsVisible = payload.RoofsVisible;
    s.ViewLevel = payload.ViewLevel;
    s.Stories = payload.Stories;
    if (payload.Lighting) s.Lighting = ToLighting(*payload.Lighting);
    s.Textures = Each<LotScene::Texture>(payload.Textures, [](const Exporter::Texture& t) {
        return LotScene::Texture{t.File, t.StoredWidth(), t.StoredHeight(), t.Native ? "gsi" : t.Encoding};
    }, 128);
    for (const auto& sprite : payload.Sprites) s.Sprites.push_back(ToSprite(sprite));
    s.SoundSources = Each<LotScene::SoundSource>(payload.SoundSources, [](const Exporter::SoundSourceRecord& r) {
        return LotScene::SoundSource{r.ObjectID, r.Level, r.X, r.Y, r.Z};
    });

    const std::size_t terrainCount = payload.Terrain.size();
    if (!payload.LotThumbnail) {
        auto& placement = s.PlacementVertices.emplace(payload.LotSize);
        for (std::size_t i = 0; i < terrainCount; i++) {
            const auto& vertex = payload.Terrain[i];
            const float overhang = payload.OverhangLift && i / 6 < payload.OverhangLift->size() ? (*payload.OverhangLift)[i / 6] : 0.f;
            placement.push_back(ToTerrainVertex(vertex, vertex.Y - payload.PlacementLift - overhang));
        }
    }
    if (payload.LotThumbnail) {  // no placement vertices: the ground is stored as drawn
        auto& terrain = s.TerrainVertices.emplace(payload.LotSize);
        for (const auto& vertex : payload.Terrain) terrain.push_back(ToTerrainVertex(vertex, vertex.Y));
    } else {
        s.PlacementLift = payload.PlacementLift;
        if (payload.OverhangLift) s.PlacementOverhang = *payload.OverhangLift;
    }

    s.Meshes.emplace();
    for (const auto& mesh : payload.Meshes) s.Meshes->push_back(ToMesh(mesh));
    s.CensorRects = Each<LotScene::CensorRect>(payload.CensorRects, [](const Exporter::CensorRect& r) {
        return LotScene::CensorRect{r.X, r.Y, r.Width, r.Height, r.Depth};
    });
    if (payload.OverheadFeedback && !payload.OverheadFeedback->empty())
        s.OverheadFeedback = Each<OverheadFeedbackDescriptor>(
            *payload.OverheadFeedback, [](const Exporter::OverheadFeedbackRecord& r) {
                return OverheadFeedbackDescriptor{r.ObjectID, r.Kind, r.Text, r.BackgroundRgb, r.ForegroundRgb, r.Delta,
                                                  r.X,        r.Y,    r.Level, r.StackIndex,   r.RemainingTicks};
            });
    if (payload.SkillMeters && !payload.SkillMeters->empty())
        s.SkillMeters = Each<SkillMeterDescriptor>(*payload.SkillMeters, [](const Exporter::SkillMeterRecord& r) {
            return SkillMeterDescriptor{r.ObjectID, r.SpriteId, r.ProgressTenths, r.X, r.Y, r.Level};
        });
    s.Limitations = payload.Limitations;
    s.OverheadMap = Maybe(payload.OverheadMap, ToMap);
    s.VoxelMap = Maybe(payload.VoxelMap, ToMap);
    s.Scenery = Maybe(payload.Scenery, [](const std::vector<std::vector<Exporter::SceneSprite>>& groups) {
        return Each<std::vector<LotScene::Sprite>>(groups, [](const std::vector<Exporter::SceneSprite>& group) {
            return Each<LotScene::Sprite>(group, ToSprite);
        });
    });
    s.SceneryTypes = Maybe(payload.SceneryTypes, [](const std::vector<Exporter::SceneryType>& types) {
        return Each<LotScene::SceneryType>(types, [](const Exporter::SceneryType& t) {
            return LotScene::SceneryType{t.Guid, t.Name};
        });
    });
    s.NonInteractiveObjectIds = payload.NonInteractiveObjectIds;
    s.LotThumbnail = payload.LotThumbnail;
    s.ThumbnailFootprintMinX = payload.ThumbnailFootprintMinX;
    s.ThumbnailFootprintMaxX = payload.ThumbnailFootprintMaxX;
    s.ThumbnailFootprintMaxY = payload.ThumbnailFootprintMaxY;
    s.RoofStories = payload.RoofStories;
    return s;
}

}  // namespace

void LotScene::WaterSurface::Validate(std::uint16_t pattern) const {
    if (Adjacency < 0 || Adjacency > 255 || pattern < 65534) throw ContentError("Invalid water surface topology");
    const int variant = ((Adjacency & 1) != 0 ? 1 : 0) | ((Adjacency & 64) != 0 ? 2 : 0) |
                        ((Adjacency & 16) != 0 ? 4 : 0) | ((Adjacency & 4) != 0 ? 8 : 0);
    constexpr std::array<int, 4> pairs{65, 80, 20, 5};
    constexpr std::array<int, 4> diagonal{128, 32, 8, 2};
    std::vector<std::uint16_t> expected;
    if (pattern == 65535)
        for (int i = 0; i < 4; i++)
            if ((Adjacency & pairs[static_cast<std::size_t>(i)]) == pairs[static_cast<std::size_t>(i)] &&
                (Adjacency & diagonal[static_cast<std::size_t>(i)]) == 0)
                expected.push_back(static_cast<std::uint16_t>(0x434 + i));
    const auto expectedSprite = static_cast<std::uint16_t>((pattern == 65535 ? 0x410 : 0x800) + variant);
    if (Sprite != expectedSprite || Corners != expected)
        throw ContentError("Water surface sprites do not match adjacent tiles");
}

LotScene::TerrainVertex LotScene::TerrainAt(std::size_t index) const {
    if (TerrainVertices) return (*TerrainVertices)[index];
    // The outer ring of tiles is flattened to one point and colour per tile.
    const auto& placement = *PlacementVertices;
    const std::size_t size = LotWidth ? static_cast<std::size_t>(*LotWidth) : 0, tile = index / 6;
    const bool edge = size > 0 && placement.size() == size * size * 6 &&
                      (tile % size == 0 || tile % size == size - 1 || tile / size == 0 || tile / size == size - 1);
    TerrainVertex vertex = placement[edge ? tile * 6 : index];
    vertex.Y += *PlacementLift + (tile < PlacementOverhang.size() ? PlacementOverhang[tile] : 0.f);
    return vertex;
}

void LotScene::RestoreTerrain() {
    if (TerrainVertices || !HasTerrain()) return;
    TerrainList terrain(LotWidth.value_or(0));
    for (std::size_t i = 0; i < TerrainCount(); i++) terrain.push_back(TerrainAt(i));
    TerrainVertices = std::move(terrain);
}

std::optional<int> LotScene::FloorRoom(int x, int y, int half) const {
    if (!FloorRooms) return std::nullopt;
    const auto room = static_cast<std::uint16_t>(FloorRooms->at(FloorSlot(x, y, half)));
    if (room != SimsEngine::World::RoomMap::NoRoom && (room & 0x3ff) != 0) return room;
    return std::nullopt;
}

bool LotScene::TakesFloor(int x, int y, int half) const {
    return FloorRooms &&
           (FloorRooms->at(FloorSlot(x, y, half)) & SimsSimulation::SceneExporter::BlockedFloorRoom) == 0;
}

LotScene LotScene::FromJson(std::string_view utf8Json) { return FromElement(Json::Parse(utf8Json)); }

LotScene LotScene::FromElement(const Json& json) {
    if (!json.IsObject()) throw ContentError("Lot scene JSON decoded to null");
    LotScene s;
    Opt(json, "overheadMap", s.OverheadMap);
    Opt(json, "voxelMap", s.VoxelMap);
    Opt(json, "censorRects", s.CensorRects);
    Opt(json, "overheadFeedback", s.OverheadFeedback);
    Opt(json, "skillMeters", s.SkillMeters);
    Opt(json, "nonInteractiveObjectIds", s.NonInteractiveObjectIds);
    Req(json, "schemaVersion", s.SchemaVersion);
    Opt(json, "lighting", s.Lighting);
    Opt(json, "wallMode", s.WallMode);
    Opt(json, "cameraOrientation", s.CameraOrientation);
    Req(json, "house", s.House);
    Req(json, "width", s.Width);
    Req(json, "height", s.Height);
    Opt(json, "lotWidth", s.LotWidth);
    Opt(json, "lotHeight", s.LotHeight);
    // A byte list is a plain array here, not base64: the C# property is IReadOnlyList<byte>.
    Opt(json, "floorDiagonals", s.FloorDiagonals);
    Opt(json, "floorRooms", s.FloorRooms);
    Opt(json, "floorLifts", s.FloorLifts);
    Opt(json, "roofsVisible", s.RoofsVisible);
    Opt(json, "roofStories", s.RoofStories);
    Opt(json, "viewLevel", s.ViewLevel);
    Opt(json, "originX", s.OriginX);
    Opt(json, "originY", s.OriginY);
    Opt(json, "soundSources", s.SoundSources);
    Opt(json, "stories", s.Stories);
    Opt(json, "placementVertices", s.PlacementVertices);
    Req(json, "textures", s.Textures);
    Req(json, "sprites", s.Sprites);
    Opt(json, "terrainVertices", s.TerrainVertices);
    if (const auto* editable = Optional(json, "terrainEditable")) {
        if (!editable->IsArray()) Bad("terrainEditable");
        std::vector<bool> flags;
        for (const auto& item : editable->Items()) {
            bool flag = false;
            Get(item, flag);
            flags.push_back(flag);
        }
        s.TerrainEditable = std::move(flags);
    }
    Opt(json, "scenery", s.Scenery);
    Opt(json, "sceneryTypes", s.SceneryTypes);
    Opt(json, "terrainHeights", s.TerrainHeights);
    Opt(json, "meshes", s.Meshes);
    Req(json, "limitations", s.Limitations);
    Opt(json, "lotThumbnail", s.LotThumbnail);
    Opt(json, "thumbnailFootprintMinX", s.ThumbnailFootprintMinX);
    Opt(json, "thumbnailFootprintMaxX", s.ThumbnailFootprintMaxX);
    Opt(json, "thumbnailFootprintMaxY", s.ThumbnailFootprintMaxY);
    return s;
}

std::pair<LotScene, std::string> LotScene::LoadMetadataWithRoot(const std::string& path) {
    if (const auto exported = Assets::TryGetPayload<Exporter::ExportedLotScene>(path)) {
        auto scene = FromExported(*exported);
        scene.Validate();
        ValidateTextureMetadata(scene.Textures);
        return {std::move(scene), Assets::Canonicalize(ParentDirectory(path))};
    }
    Base::Bytes bytes;
    std::string root;
    if (const auto stored = Assets::TryReadBytes(path)) {
        if (stored->size() > 64 * 1024 * 1024) throw ContentError("Lot scene file exceeds 64 MiB");
        bytes = *stored;
        root = Assets::Canonicalize(ParentDirectory(path));
    } else {
        std::error_code error;
        const auto size = std::filesystem::file_size(path, error);
        if (error) throw Base::FileNotFoundException("Lot scene file not found: " + path);
        if (size > 64 * 1024 * 1024) throw ContentError("Lot scene file exceeds 64 MiB");
        bytes = Base::ReadAllBytes(path);
        root = ResolveRealPath(ParentDirectory(path));
    }
    auto scene = FromJson(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    scene.Validate();
    ValidateTextureMetadata(scene.Textures);
    return {std::move(scene), std::move(root)};
}

std::pair<LotScene, std::vector<Base::Bytes>> LotScene::Load(const std::string& path) {
    auto [scene, root] = LoadMetadataWithRoot(path);
    auto pixels = ReadPixelsFromResolvedRoot(scene.Textures, root);
    return {std::move(scene), std::move(pixels)};
}

std::vector<Base::Bytes> LotScene::ReadPixels(const std::vector<Texture>& textures, const std::string& rootDirectory) {
    std::error_code ignored;
    return ReadPixelsFromResolvedRoot(textures, std::filesystem::is_directory(rootDirectory, ignored)
                                                    ? ResolveRealPath(rootDirectory)
                                                    : Assets::Canonicalize(rootDirectory));
}

std::vector<Base::Bytes> LotScene::ReadPixelsFromResolvedRoot(const std::vector<Texture>& textures,
                                                              const std::string& resolvedRoot,
                                                              std::vector<Base::Bytes>* palettes) {
    const auto prefix = resolvedRoot.ends_with('/') ? resolvedRoot : resolvedRoot + '/';
    long long budget = TextureMemoryLimit;
    std::vector<Base::Bytes> result;
    result.reserve(textures.size());
    for (const auto& texture : textures) {
        if (texture.Width <= 0 || texture.Height <= 0 || texture.Width > 4096 || texture.Height > 4096)
            throw ContentError("Invalid lot texture dimensions");
        ValidateTextureFile(texture.File);
        budget -= texture.ByteSize();
        if (budget < 0) throw ContentError("Lot texture memory limit exceeded");

        auto relative = texture.File;
        std::replace(relative.begin(), relative.end(), '\\', '/');
        const auto combined = Base::Path::Combine(resolvedRoot, relative);
        auto stored = Assets::TryReadBytes(combined);
        const auto file = stored ? Assets::Canonicalize(combined) : ResolveRealPath(combined);
        if (!file.starts_with(prefix)) throw ContentError("Lot texture escapes scene directory");
        auto data = stored ? std::move(*stored) : Base::ReadAllBytes(file);
        if (palettes) {
            palettes->emplace_back();
            if (texture.Encoding == "bmp") {
                if (auto indexed = SimsSimulation::BitmapCodec::ReadIndexed(data)) {
                    if (indexed->Width != texture.Width || indexed->Height != texture.Height)
                        throw ContentError("BMP dimensions differ from scene metadata");
                    palettes->back() = std::move(indexed->Palette);
                    result.push_back(std::move(indexed->Indices));
                    continue;
                }
            }
        }
        result.push_back(DecodeTextureBytes(texture, std::move(data)));
    }
    return result;
}

std::shared_ptr<const Base::Bytes> LotScene::NativeTexture(const Texture& texture, const std::string& resolvedRoot) {
    if (texture.Encoding != "gsi") return nullptr;
    ValidateTextureFile(texture.File);
    auto relative = texture.File;
    std::replace(relative.begin(), relative.end(), '\\', '/');
    const auto prefix = resolvedRoot.ends_with('/') ? resolvedRoot : resolvedRoot + '/';
    const auto combined = Base::Path::Combine(resolvedRoot, relative);
    auto stored = Assets::TryReadBytes(combined);
    const auto file = stored ? Assets::Canonicalize(combined) : ResolveRealPath(combined);
    if (!file.starts_with(prefix)) throw ContentError("Lot texture escapes scene directory");
    if (!stored) stored = std::make_shared<const Base::Bytes>(Base::ReadAllBytes(file));
    const auto view = Base::GsImage::Read(*stored);
    const auto wall = view ? std::nullopt : Base::GsImage::ReadComposite(*stored);
    if (view ? view->Width != texture.Width || view->Height != texture.Height
             : !wall || wall->Width != texture.Width || wall->Height != texture.Height)
        throw ContentError("Truncated lot texture: " + texture.File);
    return stored;
}

Base::Bytes LotScene::DecodeTextureBytes(const Texture& texture, Base::Bytes data) {
    const auto encoding = texture.Encoding.value_or("rgba");
    if (encoding == "rgba" || encoding == "depth8") {
        if (static_cast<long long>(data.size()) != texture.ByteSize())
            throw ContentError("Truncated lot texture: " + texture.File);
        return data;
    }
    if (encoding == "pal8") {
        auto pixels = Base::PaletteImage::Unpack(data.data(), data.size(),
                                                 static_cast<std::size_t>(texture.Width) * static_cast<std::size_t>(texture.Height));
        if (!pixels) throw ContentError("Truncated lot texture: " + texture.File);
        return std::move(*pixels);
    }
    if (encoding == "gsi") {
        const auto view = Base::GsImage::Read(data);
        const auto wall = view ? std::nullopt : Base::GsImage::ReadComposite(data);
        if (view ? view->Width != texture.Width || view->Height != texture.Height
                 : !wall || wall->Width != texture.Width || wall->Height != texture.Height)
            throw ContentError("Truncated lot texture: " + texture.File);
#ifdef _EE
        return data;  // uploaded as it is
#else
        return view ? Base::GsImage::ToRgba(*view, 0, view->Width) : Base::GsImage::CompositeToRgba(*wall);
#endif
    }
    if (encoding == "bmp") {
        auto image = SimsSimulation::BitmapCodec::Read(data);
        if (image.Width != texture.Width || image.Height != texture.Height)
            throw ContentError("BMP dimensions differ from scene metadata");
        return std::move(image.Rgba);
    }
    // The scene exporter writes neither; the decoders come with the UI art.
    if (encoding == "png" || encoding == "tga")
        throw ContentError("Lot texture encoding not ported yet: " + encoding);
    throw ContentError("Unsupported lot texture encoding");
}

void LotScene::ValidateWallSurface() const {
    if (!LotWidth || !LotHeight || *LotWidth < 1 || *LotWidth > 128 || *LotHeight < 1 || *LotHeight > 128 ||
        TerrainVertices || Meshes || Sprites.empty() ||
        !std::all_of(Sprites.begin(), Sprites.end(), [](const Sprite& s) {
            return s.ArchitectureDepth && s.ObjectID.value_or(0) == 0 && s.Layer == 1;
        }))
        throw ContentError("Invalid wallpaper surface preview");
    Validate(ValidatedState{}, true);
}

void LotScene::Validate(const ValidatedState& validated, bool wallSurface, bool allowSpriteOverhang) const {
    const auto textureCount = static_cast<int>(Textures.size());
    const auto validTexture = [&](int index) { return index >= 0 && index < textureCount; };
    const auto at = [&](int index) -> const Texture& { return Textures[static_cast<std::size_t>(index)]; };
    const auto finiteBox = [](const auto& s) {
        return Finite(s.X) && Finite(s.Y) && Finite(s.Width) && Finite(s.Height);
    };
    const auto validateZoomImageBounds = [&](const std::optional<ZoomImage>& zoomed) {
        if (!zoomed) return;
        if (!validTexture(zoomed->Texture) || !finiteBox(*zoomed) || zoomed->Width <= 0 || zoomed->Height <= 0 ||
            (zoomed->DepthTexture && !validTexture(*zoomed->DepthTexture)))
            throw ContentError("Invalid scenery sprite");
    };
    const auto validateSpriteZoomImage = [&](const std::optional<ZoomImage>& zoomed, bool hasSpriteDepthTexture) {
        if (!zoomed) return;
        if (!validTexture(zoomed->Texture) || at(zoomed->Texture).IsDepth() || !finiteBox(*zoomed) ||
            std::fabs(zoomed->X) > 1024 || std::fabs(zoomed->Y) > 1024 || zoomed->Width <= 0 || zoomed->Height <= 0 ||
            zoomed->Width > 2048 || zoomed->Height > 2048 || zoomed->DepthTexture.has_value() != hasSpriteDepthTexture)
            throw ContentError("Invalid zoomed sprite");
        if (zoomed->DepthTexture) {
            const int depth = *zoomed->DepthTexture;
            const auto& color = at(zoomed->Texture);
            if (!validTexture(depth) || !at(depth).IsDepth() || at(depth).Width != color.Width ||
                at(depth).Height != color.Height)
                throw ContentError("Invalid zoomed sprite depth texture");
        }
    };
    const auto validateZoomFloorTexture = [&](bool hasFloor, std::optional<int> index) {
        if (index && (!hasFloor || !validTexture(*index) || at(*index).IsDepth()))
            throw ContentError("Invalid zoomed floor texture");
    };

    if (Scenery && !validated.Architecture) {
        if (Scenery->size() > 16 || std::any_of(Scenery->begin(), Scenery->end(), [](const auto& group) {
                return group.empty() || group.size() > 64;
            }))
            throw ContentError("Invalid scenery prototypes");
        if (SceneryTypes && SceneryTypes->size() != Scenery->size())
            throw ContentError("Invalid scenery prototype types");
        for (const auto& group : *Scenery) {
            for (const auto& sprite : group) {
                if (!validTexture(sprite.Texture) || !finiteBox(sprite) || sprite.Width <= 0 || sprite.Height <= 0 ||
                    (sprite.DepthTexture && !validTexture(*sprite.DepthTexture)) ||
                    (sprite.DepthNear && !Finite(*sprite.DepthNear)) || (sprite.DepthFar && !Finite(*sprite.DepthFar)))
                    throw ContentError("Invalid scenery sprite");
                validateZoomImageBounds(sprite.Near);
                validateZoomImageBounds(sprite.Far);
            }
        }
    }

    if (CameraOrientation && (*CameraOrientation < 0 || *CameraOrientation > 3))
        throw ContentError("Invalid lot camera orientation");
    if (WallMode && *WallMode != "up" && *WallMode != "down" && *WallMode != "cutaway")
        throw ContentError("Invalid wall mode");

    if (OverheadMap) {
        const auto& map = *OverheadMap;
        if ((map.SamplesPerTile != 4 && map.SamplesPerTile != 8) || !LotWidth || !LotHeight ||
            map.Width != *LotWidth * map.SamplesPerTile ||
            (map.Height != *LotHeight * map.SamplesPerTile && map.Height != *LotHeight * map.SamplesPerTile * 2) ||
            map.Width <= 0 || map.Height <= 0 || map.Width > 2048 || map.Height > 4096 ||
            static_cast<long long>(map.Pixels.size()) != 4LL * map.Width * map.Height)
            throw ContentError("Invalid overhead architecture map");
    }
    if (VoxelMap) {
        const auto& map = *VoxelMap;
        if (map.Width <= 0 || map.Height <= 0 || map.Width > 4096 || map.Height > 16384 ||
            static_cast<long long>(map.Pixels.size()) != 4LL * map.Width * map.Height)
            throw ContentError("Invalid orthogonal depth shadow map");
    }

    std::optional<int> roomLimit;
    if (Lighting) {
        Lighting->Validate();
        roomLimit = static_cast<int>(Lighting->Rooms.size());
    }
    const auto validateRoom = [&](std::optional<int> room) {
        if (!room) return;
        if (*room < 0 || *room > 65535) throw ContentError("Invalid material room ID");
        if (roomLimit && *room >= *roomLimit && *room != 255 && *room != SceneLighting::PoolAttachmentRoom &&
            *room != 65535)
            throw ContentError("Sprite or mesh references a room outside the lighting table");
    };
    for (const auto& sprite : Sprites) validateRoom(sprite.Room);
    if (Meshes)
        for (const auto& mesh : *Meshes) validateRoom(mesh.Room);

    if (SelectedLevel() < 1 || SelectedLevel() > MaxSupportedStories ||
        (Stories && (*Stories < 1 || *Stories > MaxSupportedStories)) ||
        (!ViewingBasement() && SelectedLevel() > Stories.value_or(MaxSupportedStories)))
        throw ContentError("Invalid selected story");

    if (SoundSources)
        for (const auto& source : *SoundSources)
            if (source.Level < 1 || source.Level > MaxSupportedStories || !Finite(source.X) || !Finite(source.Y) ||
                !Finite(source.Z))
                throw ContentError("Invalid sound source");

    if (CensorRects)
        for (const auto& censor : *CensorRects)
            if (!finiteBox(censor) || !Finite(censor.Depth) || censor.Width <= 0 || censor.Height <= 0 ||
                censor.Width > 4096 || censor.Height > 4096 || censor.Depth < 0 || censor.Depth > 1)
                throw ContentError("Invalid censor rect");

    if (SoundSources || OriginX || OriginY)
        if (!OriginX || !OriginY || !Finite(*OriginX) || !Finite(*OriginY)) throw ContentError("Invalid scene origin");

    const auto insideScene = [&](float x, float y) {
        return Finite(x) && Finite(y) && x >= 0 && y >= 0 && x <= Width + 1 && y <= Height + 1;
    };
    const long long lotTiles = LotWidth && LotHeight ? static_cast<long long>(*LotWidth) * *LotHeight : -1;

    if (PlacementVertices && !validated.Architecture) {
        if (lotTiles < 0 || static_cast<long long>(PlacementVertices->size()) != lotTiles * 6)
            throw ContentError("Invalid construction grid");
        for (const auto& vertex : *PlacementVertices)
            if (!insideScene(vertex.X, vertex.Y)) throw ContentError("Invalid construction vertex bounds");
    }

    if (!wallSurface && (LotWidth || LotHeight)) {
        const auto count = HasTerrain() ? static_cast<long long>(TerrainCount()) : -1;
        const bool validCount = lotTiles >= 0 && count >= 0 &&
                                (LotThumbnail ? count <= lotTiles * 6 && count % 6 == 0 : count == lotTiles * 6);
        if (!LotWidth || !LotHeight || *LotWidth < 1 || *LotWidth > 128 || *LotHeight < 1 || *LotHeight > 128 ||
            !validCount)
            throw ContentError("Invalid lot terrain grid");
    }

    if (FloorDiagonals && !validated.Architecture)
        if (lotTiles < 0 || static_cast<long long>(FloorDiagonals->size()) != lotTiles ||
            !std::all_of(FloorDiagonals->begin(), FloorDiagonals->end(),
                         [](std::uint8_t d) { return d == 0 || d == 16 || d == 32; }))
            throw ContentError("Invalid diagonal floor grid");

    if (!validated.Architecture) {
        const long long slots = static_cast<long long>(LotWidth.value_or(0)) * LotHeight.value_or(0) * 2;
        if ((FloorRooms && static_cast<long long>(FloorRooms->size()) != slots) ||
            (FloorLifts && (static_cast<long long>(FloorLifts->size()) != slots ||
                            !std::all_of(FloorLifts->begin(), FloorLifts->end(), [](float v) { return Finite(v); }))))
            throw ContentError("Invalid floor room grid");
    }

    long long textureBytes = 0;
    for (int index = 0; index < textureCount; index++) {
        const auto& texture = at(index);
        if (index < validated.Textures) {
            textureBytes += texture.ByteSize();
            continue;
        }
        const auto encoding = texture.Encoding.value_or("rgba");
        if (texture.Width <= 0 || texture.Height <= 0 || texture.Width > 4096 || texture.Height > 4096 ||
            (encoding != "rgba" && encoding != "bmp" && encoding != "tga" && encoding != "png" && encoding != "depth8" &&
             encoding != "pal8" && encoding != "gsi"))
            throw ContentError("Invalid lot texture metadata");
        ResourceKey(texture.File);
        textureBytes += texture.ByteSize();
        if (textureBytes > TextureMemoryLimit) throw ContentError("Lot texture memory limit exceeded");
    }

    if (SchemaVersion != 1 || !Finite(Width) || !Finite(Height) || Width <= 0 || Height <= 0 || Width > 65536 ||
        Height > 65536 || textureCount > 10000 || Sprites.size() > 100000)
        throw ContentError("Invalid lot scene size or version");

    const int maxStories = Stories.value_or(MaxSupportedStories);
    const auto hiddenStory = [&](int level) {
        return level < 1 || (level > maxStories && !IsBasement(level)) ||
               (ViewLevel && Elevation(level) > Elevation(SelectedLevel()));
    };
    for (std::size_t i = static_cast<std::size_t>(validated.Sprites); i < Sprites.size(); i++) {
        const auto& sprite = Sprites[i];
        const int spriteLevel = sprite.Level.value_or(1);
        const bool hasObject = sprite.ObjectID.value_or(0) != 0;
        if (hiddenStory(spriteLevel)) throw ContentError("Sprite exceeds visible story");

        const bool withinBounds =
            allowSpriteOverhang || sprite.ObjectID.value_or(0) > 0
                ? sprite.X >= -8192 && sprite.Y >= -8192 && sprite.X + sprite.Width <= Width + 8192 &&
                      sprite.Y + sprite.Height <= Height + 8192
                : sprite.X >= 0 && sprite.Y >= 0 && sprite.X + sprite.Width <= Width + 1 &&
                      sprite.Y + sprite.Height <= Height + 1;
        if (!validTexture(sprite.Texture) || !finiteBox(sprite) || sprite.Width <= 0 || sprite.Height <= 0 ||
            !withinBounds)
            throw ContentError("Invalid lot sprite bounds");

        const auto onLot = [&](int x, int y) {
            return LotWidth && LotHeight && x >= 0 && x < *LotWidth && y >= 0 && y < *LotHeight;
        };
        if (sprite.Wall) {
            const auto& wall = *sprite.Wall;
            if (wall.Cut.value_or(0) < 0 || wall.Cut.value_or(0) > 3) throw ContentError("Invalid wall cut shape");
            if (!onLot(wall.X, wall.Y) || wall.Level < 1 || wall.Level != spriteLevel || wall.Direction < 0 ||
                wall.Direction > 3 || hasObject || sprite.Layer != 1)
                throw ContentError("Invalid wall picking metadata");
        }
        if (sprite.ArchitectureDepth) {
            const auto& architecture = *sprite.ArchitectureDepth;
            if (!onLot(architecture.X, architecture.Y) || architecture.Level != spriteLevel ||
                architecture.Configuration < 4 || architecture.Configuration > 7 || sprite.Junction || hasObject ||
                sprite.Layer != 1 || !sprite.DepthTexture ||
                (sprite.Wall && (sprite.Wall->X != architecture.X || sprite.Wall->Y != architecture.Y)))
                throw ContentError("Invalid wall depth metadata");
        }
        if (sprite.Junction) {
            const auto& junction = *sprite.Junction;
            if (!onLot(junction.X, junction.Y) || junction.Level != spriteLevel || junction.Flags < 1 ||
                junction.Flags > 255 || junction.Frame < 0 || junction.Frame > 45 || sprite.Wall || hasObject ||
                sprite.Layer != 1 || !sprite.DepthTexture)
                throw ContentError("Invalid wall junction metadata");
        }
        if (sprite.Depth && !Finite(*sprite.Depth)) throw ContentError("Invalid sprite draw depth");

        const auto& color = at(sprite.Texture);
        if (color.IsDepth()) throw ContentError("Sprite color references a depth texture");
        if (sprite.DepthTexture) {
            const int depth = *sprite.DepthTexture;
            if (!validTexture(depth) || !sprite.DepthNear || !sprite.DepthFar || !Finite(*sprite.DepthNear) ||
                !Finite(*sprite.DepthFar) || *sprite.DepthNear < 0 || *sprite.DepthFar > 1 ||
                *sprite.DepthNear > *sprite.DepthFar || !at(depth).IsDepth() || at(depth).Width != color.Width ||
                at(depth).Height != color.Height)
                throw ContentError("Invalid sprite depth texture or interval");
        } else if (sprite.DepthNear || sprite.DepthFar) {
            throw ContentError("Sprite depth interval has no texture");
        }
        validateSpriteZoomImage(sprite.Near, sprite.DepthTexture.has_value());
        validateSpriteZoomImage(sprite.Far, sprite.DepthTexture.has_value());
    }

    if (TerrainVertices && !validated.Architecture) {
        if (TerrainVertices->size() > 300000 || TerrainVertices->size() % 3 != 0)
            throw ContentError("Invalid terrain triangle count");
        for (const auto& vertex : *TerrainVertices)
            if (!insideScene(vertex.X, vertex.Y)) throw ContentError("Invalid terrain vertex bounds");
    }
    if (TerrainHeights && (lotTiles < 0 || static_cast<long long>(TerrainHeights->size()) != lotTiles))
        throw ContentError("Invalid terrain height grid");

    if (!Meshes) return;
    long long meshVertexCount = 0;
    for (std::size_t index = 0; index < Meshes->size(); index++) {
        const auto& mesh = (*Meshes)[index];
        if (static_cast<int>(index) < validated.Meshes) {
            meshVertexCount += static_cast<long long>(mesh.Vertices.size());
            continue;
        }
        const int meshLevel = mesh.Level.value_or(1);
        if (hiddenStory(meshLevel)) throw ContentError("Mesh exceeds visible story");
        if ((mesh.Layer && (*mesh.Layer < 0 || *mesh.Layer > 2)) ||
            (mesh.Unlit == true && !(mesh.Layer == 0 && mesh.ObjectID == 0)))
            throw ContentError("Invalid static mesh material or layer");
        if ((mesh.Layer == 2) != mesh.Roof.has_value()) throw ContentError("Roof layer has no material");
        if (mesh.Roof) {
            const auto& roof = *mesh.Roof;
            const auto part = roof.Part.value_or("surface");
            if (mesh.ObjectID != 0 || mesh.Floor || mesh.Unlit != false ||
                (part != "surface" && part != "edge" && part != "gable") || !Finite(roof.Pitch) || roof.Pitch < 0 ||
                roof.Pitch > 2 || roof.File.size() > 1024)
                throw ContentError("Invalid roof material");
        }
        if (mesh.Floor) {
            const auto& floor = *mesh.Floor;
            if (floor.Pattern >= 65534) {
                if (!floor.Water) throw ContentError("Water surface has no topology");
                floor.Water->Validate(floor.Pattern);
            } else if (floor.Water) {
                throw ContentError("Ordinary floor contains water metadata");
            }
            if (floor.Level.value_or(1) != meshLevel || !LotWidth || !LotHeight || floor.X < 0 || floor.X >= *LotWidth ||
                floor.Y < 0 || floor.Y >= *LotHeight || floor.Pattern == 0 || floor.Half < 0 || floor.Half > 4 ||
                mesh.Unlit != true || mesh.Vertices.size() != (floor.Half == 0 ? 6u : 3u))
                throw ContentError("Invalid floor surface metadata");
        }
        meshVertexCount += static_cast<long long>(mesh.Vertices.size());
        if (meshVertexCount > 1'000'000 || mesh.Vertices.empty() || mesh.Vertices.size() % 3 != 0 ||
            !validTexture(mesh.Texture) || !Finite(mesh.Depth) || at(mesh.Texture).IsDepth())
            throw ContentError("Invalid avatar mesh size or texture");
        validateZoomFloorTexture(mesh.Floor || mesh.Raised == true, mesh.NearTexture);
        validateZoomFloorTexture(mesh.Floor || mesh.Raised == true, mesh.FarTexture);
        if (mesh.Tint && (mesh.Tint->size() != 4 || std::any_of(mesh.Tint->begin(), mesh.Tint->end(), [](float c) {
                              return !Finite(c) || c < 0.0f || c > 1.0f;
                          })))
            throw ContentError("Invalid mesh material tint");

        const float uvLimit = mesh.Roof ? 4096.0f : 16.0f;
        for (const auto& v : mesh.Vertices) {
            const bool xyValid = mesh.ObjectID > 0 ? v.X >= -4096 && v.Y >= -4096 && v.X <= Width + 4096 &&
                                                         v.Y <= Height + 4096
                                                   : v.X >= 0 && v.Y >= 0 && v.X <= Width + 1 && v.Y <= Height + 1;
            if (!Finite(v.X) || !Finite(v.Y) || !Finite(v.Z) || !Finite(v.U) || !Finite(v.V) || !Finite(v.NX) ||
                !Finite(v.NY) || !Finite(v.NZ) || !xyValid || v.Z < 0 || v.Z > 1 || std::fabs(v.U) > uvLimit ||
                std::fabs(v.V) > uvLimit || std::fabs(v.NX) > 1.01f || std::fabs(v.NY) > 1.01f ||
                std::fabs(v.NZ) > 1.01f)
                throw ContentError("Invalid avatar mesh vertex (obj=" + std::to_string(mesh.ObjectID) + ")");
        }
    }
}

std::string LotScene::ResourceKey(const std::string& path) {
    if (path.empty()) throw ContentError("Invalid resource path");
    std::string key = path;
    std::replace(key.begin(), key.end(), '\\', '/');
    std::size_t start = 0;
    for (std::size_t i = 0; i <= key.size(); i++) {
        if (i < key.size() && key[i] != '/') continue;
        const auto part = std::string_view(key).substr(start, i - start);
        if (part.empty() || part == "." || part == ".." || part.find(':') != std::string_view::npos ||
            part.find('\0') != std::string_view::npos)
            throw ContentError("Invalid resource path: " + path);
        start = i + 1;
    }
    // Resource names are ASCII.
    for (auto& c : key)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    return key;
}

std::string LotScene::ResolveRealPath(const std::string& path) {
#ifdef _EE
    auto result = Base::GetFullPath(path);  // device paths have no links, and std::filesystem would misread them
#else
    std::error_code error;
    const auto resolved = std::filesystem::weakly_canonical(Base::GetFullPath(path), error);
    auto result = error ? Base::GetFullPath(path) : resolved.string();
#endif
    while (result.size() > 1 && result.ends_with('/')) result.pop_back();
    return result;
}

}  // namespace SimsSDL
