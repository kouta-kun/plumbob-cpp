#include "SimsSimulation/SceneExporter.hpp"

#include <algorithm>
#include <cmath>

#include "SimsEngine/Formats/ObjectDefinition.hpp"
#include "SimsSimulation/EntityTransform.hpp"

namespace SimsSimulation {

using Base::Json;
using namespace SimsEngine;

namespace {

// Members that carry [JsonIgnore(WhenWritingNull)] are added only when they hold a value.
template <typename T>
void AddIf(Json& object, const char* name, const std::optional<T>& value) {
    if (!value) return;
    if constexpr (std::is_same_v<T, bool> || std::is_same_v<T, int> || std::is_same_v<T, float>)
        object.Set(name, Json(*value));
    else if constexpr (std::is_same_v<T, std::vector<float>> || std::is_same_v<T, std::vector<int>>) {
        auto array = Json::Array();
        for (const auto item : *value) array.Add(Json(item));
        object.Set(name, std::move(array));
    } else
        object.Set(name, value->ToJson());
}

template <typename T>
Json OrNull(const std::optional<T>& value) {
    return value ? value->ToJson() : Json();
}

Json OrNull(const std::optional<int>& value) { return value ? Json(*value) : Json(); }

}  // namespace

Json SceneExporter::Vertex::ToJson() const {
    return Json::Object({{"x", X}, {"y", Y}, {"z", Z}, {"u", U}, {"v", V}, {"nx", Nx}, {"ny", Ny}, {"nz", Nz}});
}
Json SceneExporter::Texture::ToJson() const {
    return Json::Object({{"file", File}, {"width", StoredWidth()}, {"height", StoredHeight()}, {"encoding", Encoding}});
}
Json SceneExporter::WallSide::ToJson() const {
    return Json::Object({{"x", X}, {"y", Y}, {"level", Level}, {"direction", Direction}, {"cut", Cut},
                         {"edge", OrNull(Edge)}, {"side", OrNull(Side)}});
}
Json SceneExporter::WallDepth::ToJson() const {
    return Json::Object({{"x", X}, {"y", Y}, {"level", Level}, {"configuration", Configuration}});
}
Json SceneExporter::WallJunction::ToJson() const {
    auto json = Json::Object({{"x", X}, {"y", Y}, {"level", Level}, {"flags", Flags}, {"frame", Frame}, {"down", Down}});
    if (Roofed) json.Set("roofed", true);  // WhenWritingDefault
    return json;
}
Json SceneExporter::WaterSurface::ToJson() const {
    auto corners = Json::Array();
    for (const auto corner : Corners) corners.Add(Json(static_cast<int>(corner)));
    return Json::Object({{"adjacency", Adjacency}, {"sprite", static_cast<int>(Sprite)}, {"corners", std::move(corners)}});
}
Json SceneExporter::FloorSurface::ToJson() const {
    return Json::Object({{"x", X}, {"y", Y}, {"pattern", static_cast<int>(Pattern)}, {"half", Half}, {"level", Level},
                         {"water", OrNull(Water)}});
}
Json SceneExporter::ZoomImage::ToJson() const {
    auto json = Json::Object({{"texture", Texture}, {"x", X}, {"y", Y}, {"width", Width}, {"height", Height}});
    AddIf(json, "depthTexture", DepthTexture);
    return json;
}
Json SceneExporter::RoofSurface::ToJson() const {
    return Json::Object({{"part", Part}, {"style", Style}, {"pitch", Pitch}, {"file", File}});
}
Json SceneExporter::Mesh::ToJson() const {
    auto vertices = Json::Array();
    for (const auto& vertex : Vertices) vertices.Add(vertex.ToJson());
    auto json = Json::Object({{"texture", Texture}, {"objectID", ObjectID}, {"depth", Depth}, {"vertices", std::move(vertices)},
                              {"level", Level}});
    AddIf(json, "room", Room);
    json.Set("unlit", Unlit);
    AddIf(json, "floor", Floor);
    AddIf(json, "nearTexture", NearTexture);
    AddIf(json, "farTexture", FarTexture);
    AddIf(json, "layer", Layer);
    AddIf(json, "roof", Roof);
    AddIf(json, "shadow", Shadow);
    AddIf(json, "shadowBrightness", ShadowBrightness);
    AddIf(json, "floorShadow", FloorShadow);
    AddIf(json, "floorShadowNear", FloorShadowNear);
    AddIf(json, "floorShadowFar", FloorShadowFar);
    AddIf(json, "tint", Tint);
    AddIf(json, "indicator", Indicator);
    AddIf(json, "raised", Raised);
    AddIf(json, "foundationSide", FoundationSide);
    AddIf(json, "foundationTop", FoundationTop);
    return json;
}
Json SceneExporter::TerrainVertex::ToJson() const {
    return Json::Object({{"x", X}, {"y", Y}, {"r", R}, {"g", G}, {"b", B}, {"dr", Dr}, {"dg", Dg}, {"db", Db}, {"grass", Grass}});
}
Json SceneExporter::CensorRect::ToJson() const {
    return Json::Object({{"x", X}, {"y", Y}, {"width", Width}, {"height", Height}, {"depth", Depth}});
}
Json SceneExporter::SceneSprite::ToJson() const {
    auto json = Json::Object({{"texture", Texture}, {"x", X}, {"y", Y}, {"width", Width}, {"height", Height}, {"flip", Flip},
                              {"objectID", static_cast<int>(ObjectID)}, {"depth", Depth}, {"layer", Layer}});
    AddIf(json, "depthTexture", DepthTexture);
    AddIf(json, "depthNear", DepthNear);
    AddIf(json, "depthFar", DepthFar);
    AddIf(json, "wall", Wall);
    json.Set("level", Level);
    AddIf(json, "room", Room);
    AddIf(json, "junction", Junction);
    AddIf(json, "architectureDepth", ArchitectureDepth);
    AddIf(json, "near", Near);
    AddIf(json, "far", Far);
    AddIf(json, "shadow", Shadow);
    AddIf(json, "shadowBrightness", ShadowBrightness);
    AddIf(json, "floorShadow", FloorShadow);
    AddIf(json, "floorShadowNear", FloorShadowNear);
    AddIf(json, "floorShadowFar", FloorShadowFar);
    AddIf(json, "hideAtFarZoom", HideAtFarZoom);
    AddIf(json, "dynamicShadow", DynamicShadow);
    return json;
}
Json SceneExporter::SoundSourceRecord::ToJson() const {
    return Json::Object({{"objectID", static_cast<int>(ObjectID)}, {"level", Level}, {"x", X}, {"y", Y}, {"z", Z}});
}
Json SceneExporter::OverheadMapRecord::ToJson() const {
    return Json::Object({{"width", Width}, {"height", Height}, {"samplesPerTile", SamplesPerTile},
                         {"pixels", Json::RawString(Base::ToBase64(Pixels))}});
}
Json SceneExporter::OverheadFeedbackRecord::ToJson() const {
    return Json::Object({{"objectID", static_cast<int>(ObjectID)}, {"kind", Kind}, {"text", Text},
                         {"backgroundRgb", BackgroundRgb}, {"foregroundRgb", ForegroundRgb}, {"delta", Delta}, {"x", X},
                         {"y", Y}, {"level", Level}, {"stackIndex", StackIndex}, {"remainingTicks", RemainingTicks}});
}
Json SceneExporter::SkillMeterRecord::ToJson() const {
    return Json::Object({{"objectID", static_cast<int>(ObjectID)}, {"spriteId", SpriteId}, {"progressTenths", ProgressTenths},
                         {"x", X}, {"y", Y}, {"level", Level}});
}
Json SceneExporter::SceneryType::ToJson() const { return Json::Object({{"guid", Guid}, {"name", Name}}); }

const std::array<std::array<float, 5>, 21>& SceneExporter::WallDepthConfig() {
    // [width, height, baseDepth, dx, dy] ramps for wall/floor/junction z-buffers across zoom levels.
    static const std::array<std::array<float, 5>, 21> table = {{
        {64, 271, 74, 1, 0.5f}, {64, 271, 136, -1, 0.5f}, {128, 240, 89.5f, 0, 0.5f}, {16, 232, 50, 0, 0.5f},
        {32, 135, 74, 2, 1.0f}, {32, 135, 135, -2, 1.0f}, {64, 120, 89.5f, 0, 1.0f}, {8, 116, 50, 0, 1.0f},
        {16, 67, 74, 4, 2.0f}, {16, 67, 135, -4, 2.0f}, {32, 60, 89.5f, 0, 2.0f}, {4, 58, 50, 0, 2.0f},
        {128, 64, 255, 0, -FlatDepthIncrement}, {64, 32, 255, 0, -FlatDepthIncrement * 2}, {32, 16, 255, 0, -FlatDepthIncrement * 4},
        {128, 64, 153, 0, FlatDepthIncrement}, {64, 32, 153, 0, FlatDepthIncrement * 2}, {32, 16, 153, 0, FlatDepthIncrement * 4},
        {128, 64, 235, 0, -FlatDepthIncrement}, {64, 32, 235, 0, -FlatDepthIncrement * 2}, {32, 16, 235, 0, -FlatDepthIncrement * 4},
    }};
    return table;
}

const std::array<std::array<int, 4>, 4>& SceneExporter::WallRectangles() {
    static const std::array<std::array<int, 4>, 4> table = {{{2, 39, 32, 136}, {34, 39, 32, 136}, {2, 55, 64, 120}, {30, 73, 8, 116}}};
    return table;
}
const std::array<std::array<int, 4>, 4>& SceneExporter::NearWallRectangles() {
    static const std::array<std::array<int, 4>, 4> table = {{{4, 77, 64, 271}, {68, 77, 64, 271}, {4, 109, 128, 240}, {60, 145, 16, 232}}};
    return table;
}
const std::array<std::array<int, 4>, 4>& SceneExporter::FarWallRectangles() {
    static const std::array<std::array<int, 4>, 4> table = {{{1, 20, 16, 68}, {17, 20, 16, 68}, {1, 28, 32, 60}, {15, 37, 4, 58}}};
    return table;
}

std::span<const std::uint8_t> SceneExporter::JunctionFrames() {
    // Maps an 8-bit camera-rotated wall junction mask to a 1-based SPR# frame index; 0 or 255 means no junction.
    static const std::uint8_t table[256] = {
        0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
        16, 255, 255, 255, 17, 255, 255, 255, 18, 255, 255, 255, 19, 255, 255, 255,
        20, 21, 255, 255, 255, 255, 255, 255, 22, 23, 255, 255, 255, 255, 255, 255,
        24, 255, 255, 255, 255, 255, 255, 255, 25, 255, 255, 255, 255, 255, 255, 255,
        26, 27, 28, 29, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
        30, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
        31, 32, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
        33, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
        34, 255, 35, 255, 36, 255, 37, 255, 255, 255, 255, 255, 255, 255, 255, 255,
        38, 255, 255, 255, 39, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
        40, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
        41, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
        42, 255, 43, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
        44, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
        45, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
        46, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255};
    return table;
}

const Formats::DrawGroupImage* SceneExporter::SelectedImage(const Formats::DrawGroup& group, int direction,
                                                            int cameraOrientation, int zoom) {
    const std::uint32_t rotatedDirection = static_cast<std::uint32_t>(FacingFlag(direction)) << (cameraOrientation * 2);
    const std::uint32_t wanted = (rotatedDirection & 0xff) | (rotatedDirection >> 8);
    for (const auto& image : group.Images())
        if (static_cast<std::uint32_t>(image.Direction) == wanted && image.Zoom == zoom) return &image;
    return nullptr;
}

std::uint16_t SceneExporter::WallMaskId(std::uint16_t wallStyle, bool down, int zoom) {
    const std::uint16_t style = (wallStyle >= 1 && wallStyle <= 21) || wallStyle == ScaffoldWallStyle ? wallStyle : 1;
    const int origin = zoom == 0 ? 2 : zoom == 2 ? 1026 : 514;
    return static_cast<std::uint16_t>(origin + (style - 1) * 2 + (down ? 1 : 0));
}

// Styles 2, 12, 13, and 14 are walls.iff opening cutouts; all other stored styles fall back to 1.
std::uint16_t SceneExporter::NormalizedWallStyle(std::uint16_t style) {
    return style == 1 || style == 2 || style == 12 || style == 13 || style == 14 || style == ScaffoldWallStyle ? style
                                                                                                           : std::uint16_t{1};
}

bool SceneExporter::IsSolidWallStyle(int style) {
    return !(style == 2 || style == 12 || style == 13 || style == 14 || style == ScaffoldWallStyle);
}

std::pair<int, int> SceneExporter::DiagonalFacingSlotAndSide(int sourceDiag, int cameraOrientation) {
    const int orientation = ((cameraOrientation % 4) + 4) % 4;
    const bool useSlot6 = sourceDiag == 0x10 ? (orientation == 1 || orientation == 2) : (orientation == 2 || orientation == 3);
    return {useSlot6 ? 6 : 7, useSlot6 ? (sourceDiag == 0x10 ? 2 : 1) : (sourceDiag == 0x10 ? 4 : 3)};
}

bool SceneExporter::ShouldEmitWallJunction(int wallLevel, int viewLevel, const std::string& wallMode) {
    return EntityTransform::Below(wallLevel, viewLevel) || wallMode == "up";
}

SceneExporter::WallStyleArt SceneExporter::ResolveWallStyle(std::uint16_t style, const std::optional<WallStyleArt>& objectStyle) {
    return style == 1 && objectStyle ? *objectStyle : WallStyleArt::Base(style);
}

std::uint16_t SceneExporter::ResolveWallMaskId(const WallStyleArt& styleArt, bool down, int zoom) {
    if (styleArt.File)
        return static_cast<std::uint16_t>(styleArt.SpriteBase + (down ? 3 : 0) + (zoom == 0 ? 0 : zoom == 2 ? 2 : 1));
    return WallMaskId(styleArt.BaseStyle, down, zoom);
}

void SceneExporter::PopulateTileJunctionFlags(std::vector<int>& junctions, int lotSize, int x, int y, std::uint8_t segments,
                                              std::uint8_t styleSide0, std::uint8_t styleSide1,
                                              std::optional<std::uint8_t> diagonalStyle, int stride,
                                              const std::vector<bool>* cutawayMask) {
    if (segments == 0) return;
    const int diagStyle = diagonalStyle ? *diagonalStyle : styleSide1;
    const int s = stride > 0 ? stride : (static_cast<int>(junctions.size()) >= lotSize * lotSize ? lotSize : Size);
    const auto cutawayEdge = [&](int otherX, int otherY) {
        return cutawayMask && x >= 0 && y >= 0 && x < lotSize && y < lotSize && otherX >= 0 && otherY >= 0 && otherX < lotSize &&
               otherY < lotSize && (*cutawayMask)[static_cast<std::size_t>(y * lotSize + x)] &&
               (*cutawayMask)[static_cast<std::size_t>(otherY * lotSize + otherX)];
    };
    const auto thick = [&](int bit, std::uint8_t rawStyle, int otherX, int otherY) {
        if ((segments & bit) == 0) return false;
        if (cutawayEdge(otherX, otherY)) return false;
        return IsSolidWallStyle(rawStyle);
    };
    const auto at = [&](int row, int column) -> int& { return junctions[static_cast<std::size_t>(row * s + column)]; };
    if (thick(1, styleSide0, x - 1, y)) {
        at(y, x) |= 4;
        if (y + 1 < lotSize) at(y + 1, x) |= 1;
    }
    if (thick(2, styleSide1, x, y - 1)) {
        at(y, x) |= 8;
        if (x + 1 < lotSize) at(y, x + 1) |= 2;
    }
    const bool diagThick = IsSolidWallStyle(diagStyle) && (!cutawayMask || !(*cutawayMask)[static_cast<std::size_t>(y * lotSize + x)]);
    if ((segments & 0x30) == 0x20 && diagThick) {
        // walls.iff junction masks map bits 0x10..0x80 to diagonal arms (0x40 downward, 0x10 upward).
        at(y, x) |= 64;
        if (x + 1 < lotSize && y + 1 < lotSize) at(y + 1, x + 1) |= 16;
    } else if ((segments & 0x30) == 0x10 && diagThick) {
        if (x + 1 < lotSize) at(y, x + 1) |= 32;
        if (y + 1 < lotSize) at(y + 1, x) |= 128;
    }
}

std::uint16_t SceneExporter::WallPatternId(std::uint16_t pattern, int zoom) {
    return static_cast<std::uint16_t>((zoom == 0 ? 1536 : zoom == 2 ? 2048 : 1792) + pattern);
}

std::pair<int, int> SceneExporter::RuntimeSlotSpeechImagePosition(float renderX, float renderY, float slotZ, int width,
                                                                  int height, int scale) {
    const float slotX = renderX - static_cast<float>(8 << scale) / 2.0f;
    const float slotY = renderY + static_cast<float>(4 << scale) - slotZ * static_cast<float>(1 << (scale + 1));
    const int imageOffsetX = scale == 2 ? 0x20 / 2 : 0x20;
    const int imageOffsetY = scale == 2 ? -36 / 2 : -36;
    return {static_cast<int>(slotX + static_cast<float>(imageOffsetX) - static_cast<float>(width) / 2.0f),
            static_cast<int>(slotY + static_cast<float>(imageOffsetY) - static_cast<float>(height) / 2.0f)};
}

std::pair<int, int> SceneExporter::RuntimeSlotSpritePosition(float renderX, float renderY, float slotZ, int height,
                                                             std::int16_t boundsLeft, std::int16_t boundsTop, int scale) {
    return {static_cast<int>(renderX - static_cast<float>(8 << scale) / 2.0f + static_cast<float>(boundsLeft)),
            static_cast<int>(renderY + static_cast<float>(4 << scale) - slotZ * static_cast<float>(1 << (scale + 1)) -
                             static_cast<float>(height) + static_cast<float>(boundsTop))};
}

// Sims 1 keys speech BMPs in RGB565 from the top-left pixel; person portraits restrict corner-keying to magenta or white.
void SceneExporter::KeySpeechBitmapTransparency(int width, int height, std::vector<std::uint8_t>& rgba, bool isPerson) {
    if (width <= 0 || height <= 0 || rgba.size() < 4) return;
    const int keyR = rgba[0] >> 3;
    const int keyG = rgba[1] >> 2;
    const int keyB = rgba[2] >> 3;
    const bool useCornerKey = !isPerson || (keyR == 31 && keyB == 31 && (keyG == 0 || keyG == 63));
    for (std::size_t at = 0; at + 3 < rgba.size(); at += 4) {
        const int r5 = rgba[at] >> 3;
        const int g6 = rgba[at + 1] >> 2;
        const int b5 = rgba[at + 2] >> 3;
        const bool isKey = (useCornerKey && r5 == keyR && g6 == keyG && b5 == keyB) || (r5 == 31 && g6 == 0 && b5 == 31) ||
                           (isPerson && r5 == 31 && g6 == 63 && b5 == 31);
        if (isKey) rgba[at] = rgba[at + 1] = rgba[at + 2] = rgba[at + 3] = 0;
    }
}

std::optional<int> SceneExporter::ShadowId(const Content::ObjectEntry& entry, const PartMap& parts) {
    const auto& definition = entry.Definition;
    const std::uint16_t shadow = definition[Formats::ObjdField::Shadow];
    if (shadow == 0xffff) return std::nullopt;
    const std::uint16_t masterId = definition[Formats::ObjdField::MasterId];
    if (masterId == 0) return static_cast<int>(shadow);
    // SubIndex packs the signed tile X offset in the high byte and unsigned Y offset in the low byte.
    const std::uint16_t subIndex = definition[Formats::ObjdField::SubIndex];
    const int originX = static_cast<std::int8_t>(subIndex >> 8);
    const int originY = static_cast<std::uint8_t>(subIndex);
    static const std::pair<int, int> neighbours[8] = {{0, -1}, {-1, 0}, {0, 1}, {1, 0}, {-1, -1}, {-1, 1}, {1, 1}, {1, -1}};
    int mask = 0;
    for (int bit = 0; bit < 8; bit++) {
        const auto x = static_cast<std::uint8_t>(originX + neighbours[bit].first);
        const auto y = static_cast<std::uint8_t>(originY + neighbours[bit].second);
        const auto target = static_cast<std::uint16_t>((x << 8) | y);
        const auto part = parts.GetValueOrDefault(PartKey{entry.File.get(), masterId, target});
        if (part && part->Definition[Formats::ObjdField::Shadow] != 0xffff) mask |= 1 << bit;
    }
    return ShadowMaskIsValid(mask) ? mask : 0;
}

bool SceneExporter::ShadowMaskIsValid(int mask) {
    static const std::array<bool, 256> valid = [] {
        std::array<bool, 256> table{};
        for (int m = 0; m < 256; m++) {
            const auto corners = ShadowLookupValues(m);
            table[static_cast<std::size_t>(m)] = true;
            for (const int corner : corners)
                if (corner == 2 || corner == 4 || corner == 6) table[static_cast<std::size_t>(m)] = false;
        }
        return table;
    }();
    if (static_cast<unsigned>(mask) < valid.size()) return valid[static_cast<std::size_t>(mask)];
    for (const int corner : ShadowLookupValues(mask))
        if (corner == 2 || corner == 4 || corner == 6) return false;
    return true;
}

// Packs cardinal bit + flanking diagonal bits (weights 1, 2, 4) into 0..7 floor-shadow edge curve indices.
std::array<int, 4> SceneExporter::ShadowLookupValues(int mask) {
    return {(mask & 1) + 2 * ((mask >> 7) & 1) + 4 * ((mask >> 4) & 1),
            ((mask >> 1) & 1) + 2 * ((mask >> 5) & 1) + 4 * ((mask >> 4) & 1),
            ((mask >> 2) & 1) + 2 * ((mask >> 6) & 1) + 4 * ((mask >> 5) & 1),
            ((mask >> 3) & 1) + 2 * ((mask >> 6) & 1) + 4 * ((mask >> 7) & 1)};
}

// Shadow ID 16 is Sims 1's unrotated single-tile shadow; multi-tile masks rotate cardinal and diagonal nibbles.
int SceneExporter::RotateShadowId(int shadowId, int quarterTurns) {
    const int turns = ((quarterTurns % 4) + 4) % 4;
    if (turns == 0 || shadowId == 16) return shadowId & 0xff;
    int cardinal = shadowId & 0x0f;
    int diagonal = (shadowId >> 4) & 0x0f;
    for (int step = 0; step < turns; step++) {
        cardinal = ((cardinal >> 1) | ((cardinal & 1) << 3)) & 0x0f;
        diagonal = ((diagonal >> 1) | ((diagonal & 1) << 3)) & 0x0f;
    }
    return cardinal | (diagonal << 4);
}

float SceneExporter::ShadowLookup(int type, float value) {
    constexpr float Pi = 3.14159274f;  // MathF.PI
    switch (type) {
        case 1: return std::pow(std::max(0.0f, std::sin(value * Pi)), 0.6f);
        case 3: return std::pow(std::max(0.0f, std::sin(value * Pi * 0.5f)), 0.6f);
        case 5: return std::pow(std::max(0.0f, std::sin((1.0f - value) * Pi * 0.5f)), 0.6f);
        case 7: return 1.0f;
        default: return 0.0f;
    }
}

float SceneExporter::EvaluateFloorShadowShade(std::span<const int> lookupTypes, float u, float v) {
    // Evaluated left to right, one term at a time, as the C# does.
    const float a = (1.0f - v) * ShadowLookup(lookupTypes[0], u);
    const float b = (1.0f - u) * ShadowLookup(lookupTypes[1], v);
    const float c = v * ShadowLookup(lookupTypes[2], u);
    const float d = u * ShadowLookup(lookupTypes[3], v);
    return 0.5f * (a + b + c + d);
}

std::vector<std::pair<int, int>> SceneExporter::CutawayRectangle(const LotCamera& camera, int sourceX, int sourceY, int lotSize) {
    const auto origin = camera.CameraPoint(static_cast<float>(sourceX) + 0.5f, static_cast<float>(sourceY) + 0.5f);
    const int cameraX = static_cast<int>(std::floor(origin.X));
    const int cameraY = static_cast<int>(std::floor(origin.Y));
    int extent = 4;
    while (extent > 0 && (cameraX + extent >= lotSize || cameraY + extent >= lotSize)) extent--;
    std::vector<std::pair<int, int>> tiles;
    for (int y = 0; y <= extent; y++)
        for (int x = 0; x <= extent; x++) {
            const auto tile = camera.SourceTile(cameraX + x, cameraY + y);
            if (tile.first >= 0 && tile.second >= 0 && tile.first < lotSize && tile.second < lotSize) tiles.push_back(tile);
        }
    return tiles;
}

int SceneExporter::CutawayStoryPixels(int zoom) { return 58 << (std::clamp(zoom, 1, 3) - 1); }

}  // namespace SimsSimulation
