#pragma once

// The scene exporter: turns the simulation and the lot files into the scene description the renderer draws.
// The C# is one partial class over 11 files; here it is one struct whose functions are spread over
// SceneExporter*.cpp the same way. The record types write themselves with ToJson in the C# property order, with
// the System.Text.Json rules the C# attributes ask for (camelCase; "WhenWritingNull" members are left out when
// empty, the others are written as null).
#include <deque>
#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <functional>
#include <span>
#include <set>
#include <tuple>
#include <string>
#include <utility>
#include <unordered_map>
#include <variant>
#include <vector>

#include "Base/Base64.hpp"
#include "Base/ChunkedVector.hpp"
#include "Base/Collections.hpp"
#include "Base/CornerList.hpp"
#include "Base/HalfImage.hpp"
#include "Base/Json.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/DrawGroup.hpp"
#include "SimsEngine/Formats/Palette.hpp"
#include "SimsEngine/Formats/Sprite.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/LotArray.hpp"
#include "SimsEngine/Simulation/ObjectPosition.hpp"
#include "SimsEngine/World/LotWalls.hpp"
#include "SimsEngine/World/RoomMap.hpp"
#include "SimsEngine/World/FloorCatalog.hpp"
#include "SimsEngine/World/LotFoundation.hpp"
#include "SimsEngine/World/LotRoofCoverage.hpp"
#include "SimsEngine/World/LotRoofPlan.hpp"
#include "SimsEngine/World/RoofGrid.hpp"
#include "SimsPluginApi/PluginApi.hpp"
#include "SimsSimulation/ExporterCache.hpp"
#include "SimsSimulation/LotCamera.hpp"
#include "SimsSimulation/SceneLighting.hpp"

namespace SimsEngine::Simulation {
class SimulationWorld;
class XObject;
class XPerson;
}

namespace SimsSimulation {

struct SceneExporter {
    static constexpr int Size = 64;

    struct Vertex {
        float X = 0, Y = 0, Z = 0, U = 0, V = 0, Nx = 0, Ny = 0, Nz = 0;
        Base::Json ToJson() const;
    };
    struct Texture {
        std::string File;
        int Width = 0;
        int Height = 0;
        std::string Encoding;
        // Width and Height are the art's, for all geometry. With Half the stored pixels, and what a renderer is told,
        // are half that each way (Base/HalfImage.hpp).
        bool Half = false;
        // The stored bytes are a Base/GsImage.hpp picture (ArtPictures), which the PS2 draws as it is.
        bool Native = false;
        int StoredWidth() const { return Half ? Base::HalfImage::Half(Width) : Width; }
        int StoredHeight() const { return Half ? Base::HalfImage::Half(Height) : Height; }
        Base::Json ToJson() const;
    };
    struct WallSide {
        int X = 0, Y = 0, Level = 0, Direction = 0, Cut = 0;
        std::optional<int> Edge;
        std::optional<int> Side;
        Base::Json ToJson() const;
    };
    struct WallDepth {
        int X = 0, Y = 0, Level = 0, Configuration = 0;
        Base::Json ToJson() const;
    };
    struct WallJunction {
        int X = 0, Y = 0, Level = 0, Flags = 0, Frame = 0;
        bool Down = false;
        bool Roofed = false;
        Base::Json ToJson() const;
    };
    struct WaterSurface {
        int Adjacency = 0;
        std::uint16_t Sprite = 0;
        std::vector<std::uint16_t> Corners;
        Base::Json ToJson() const;
    };
    struct FloorSurface {
        int X = 0, Y = 0;
        std::uint16_t Pattern = 0;
        int Half = 0;
        int Level = 1;
        std::optional<WaterSurface> Water;
        Base::Json ToJson() const;
    };
    struct ZoomImage {
        int Texture = 0;
        float X = 0, Y = 0, Width = 0, Height = 0;
        std::optional<int> DepthTexture;
        Base::Json ToJson() const;
    };
    struct RoofSurface {
        std::string Part;
        std::uint32_t Style = 0;
        float Pitch = 0;
        std::string File;
        Base::Json ToJson() const;
    };
    struct Mesh {
        int Texture = 0;
        int ObjectID = 0;
        float Depth = 0;
        std::vector<Vertex> Vertices;
        int Level = 0;
        std::optional<int> Room;
        bool Unlit = false;
        std::optional<FloorSurface> Floor;
        std::optional<int> NearTexture;
        std::optional<int> FarTexture;
        std::optional<int> Layer;
        std::optional<RoofSurface> Roof;
        std::optional<int> Shadow;
        std::optional<int> ShadowBrightness;
        std::optional<ZoomImage> FloorShadow;
        std::optional<ZoomImage> FloorShadowNear;
        std::optional<ZoomImage> FloorShadowFar;
        std::optional<std::vector<float>> Tint;
        std::optional<bool> Indicator;
        std::optional<bool> Raised;
        std::optional<std::vector<int>> FoundationSide;
        std::optional<std::vector<int>> FoundationTop;
        Base::Json ToJson() const;
    };
    // A deque: a lot's meshes are over 300 KB in one piece as an array, which the PS2's heap may not have.
    using MeshList = std::deque<Mesh>;
    struct TerrainVertex {
        float X = 0, Y = 0;
        std::uint8_t R = 0, G = 0, B = 0, Dr = 0, Dg = 0, Db = 0, Grass = 0;
        bool operator==(const TerrainVertex&) const = default;
        Base::Json ToJson() const;
    };
    using TerrainList = ::Base::CornerList<TerrainVertex>;  // six corners a tile, each grid point kept once
    struct WallStyleArt {
        std::shared_ptr<const SimsEngine::Formats::IffFile> File;
        std::uint16_t SpriteBase = 0;
        std::uint16_t BaseStyle = 0;
        static WallStyleArt Base(std::uint16_t style) { return {nullptr, 0, style}; }
    };
    struct CensorRect {
        float X = 0, Y = 0, Width = 0, Height = 0, Depth = 0;
        Base::Json ToJson() const;
    };
    struct SceneSprite {
        int Texture = 0;
        float X = 0, Y = 0;
        int Width = 0, Height = 0;
        bool Flip = false;
        std::int16_t ObjectID = 0;
        float Depth = 0;
        int Layer = 0;
        std::optional<int> DepthTexture;
        std::optional<float> DepthNear;
        std::optional<float> DepthFar;
        std::optional<WallSide> Wall;
        int Level = 1;
        std::optional<int> Room;
        std::optional<WallJunction> Junction;
        std::optional<WallDepth> ArchitectureDepth;
        std::optional<ZoomImage> Near;
        std::optional<ZoomImage> Far;
        std::optional<int> Shadow;
        std::optional<int> ShadowBrightness;
        std::optional<ZoomImage> FloorShadow;
        std::optional<ZoomImage> FloorShadowNear;
        std::optional<ZoomImage> FloorShadowFar;
        std::optional<bool> HideAtFarZoom;
        std::optional<bool> DynamicShadow;
        Base::Json ToJson() const;
    };
    struct SoundSourceRecord {
        std::int16_t ObjectID = 0;
        int Level = 0;
        float X = 0, Y = 0, Z = 0;
        Base::Json ToJson() const;
    };
    struct OverheadMapRecord {
        int Width = 0, Height = 0, SamplesPerTile = 0;
        std::vector<std::uint8_t> Pixels;  // written as base64
        Base::Json ToJson() const;
    };
    struct OverheadFeedbackRecord {
        std::int16_t ObjectID = 0;
        std::string Kind;
        std::string Text;
        std::uint32_t BackgroundRgb = 0, ForegroundRgb = 0;
        int Delta = 0;
        float X = 0, Y = 0;
        int Level = 0, StackIndex = 0, RemainingTicks = 0;
        Base::Json ToJson() const;
    };
    struct SkillMeterRecord {
        std::int16_t ObjectID = 0;
        int SpriteId = 0, ProgressTenths = 0;
        float X = 0, Y = 0;
        int Level = 0;
        Base::Json ToJson() const;
    };
    struct SceneryType {
        std::uint32_t Guid = 0;
        std::string Name;
        Base::Json ToJson() const;
    };

    // Wall, shadow and junction arithmetic with no dependencies on the world.
    static constexpr float FlatDepthIncrement = 1.525f;
    static constexpr std::uint16_t ScaffoldWallStyle = 0xff;
    static const std::array<std::array<float, 5>, 21>& WallDepthConfig();
    // (X, Y, Width, Height)
    static const std::array<std::array<int, 4>, 4>& WallRectangles();
    static const std::array<std::array<int, 4>, 4>& NearWallRectangles();
    static const std::array<std::array<int, 4>, 4>& FarWallRectangles();
    static constexpr std::pair<int, int> JunctionOrigin{2, 159};
    static std::span<const std::uint8_t> JunctionFrames();

    static std::uint16_t SelectedGraphic(std::uint16_t baseGraphic, std::int16_t graphicOffset) {
        return static_cast<std::uint16_t>(baseGraphic + graphicOffset);
    }
    static int FacingFlag(int direction) { return 1 << (direction & 7); }
    static const SimsEngine::Formats::DrawGroupImage* SelectedImage(const SimsEngine::Formats::DrawGroup& group,
                                                                    int direction, int cameraOrientation, int zoom = 2);
    // Whether the near zoom's own art is exported. Without it a renderer scales the medium art up, which saves the
    // memory of the largest art. The client turns it off; it is on by default so exports match the C# ones.
    static inline bool NearArt = true;
    static inline bool FarArt = true;  // the same for the far zoom, whose view then scales the medium art down
    static inline bool PaletteArt = false;  // object sprites kept as "pal8" (Base/PaletteImage.hpp), not "rgba"
    static inline bool HalfArt = false;     // object, wall and floor art (and its depths) stored at half size
    // Every wall and floor picture of the game's files at the medium zoom, at full size: what ArtPictures.bin is made of.
    using ArtSink = std::function<void(const std::string& name, std::uint32_t variant, int width, int height,
                                       const std::vector<std::uint8_t>& rgba)>;
    static void BakeArchitectureArt(const std::string& gameRoot, const ArtSink& sink);
    static inline bool OverheadMaps = true;  // off where nothing draws with them (the PS2)
    static inline bool SurroundingPlants = true;  // the decorative wild plants drawn outside the lot
    static bool FrameHasPixels(int width, int height) { return width > 0 && height > 0; }
    static bool HasFloorArtwork(std::uint16_t pattern) { return pattern != 0 && pattern != 0xff; }
    static std::uint16_t WallMaskId(std::uint16_t wallStyle, bool down, int zoom = 1);
    static std::uint16_t NormalizedWallStyle(std::uint16_t style);
    static bool IsSolidWallStyle(int style);
    static std::pair<int, int> DiagonalFacingSlotAndSide(int sourceDiag, int cameraOrientation);
    static bool ShouldEmitWallJunction(int wallLevel, int viewLevel, const std::string& wallMode);
    static WallStyleArt ResolveWallStyle(std::uint16_t style, const std::optional<WallStyleArt>& objectStyle);
    static std::uint16_t ResolveWallMaskId(const WallStyleArt& styleArt, bool down, int zoom = 1);
    static void PopulateTileJunctionFlags(std::vector<int>& junctions, int lotSize, int x, int y, std::uint8_t segments,
                                          std::uint8_t styleSide0, std::uint8_t styleSide1,
                                          std::optional<std::uint8_t> diagonalStyle = std::nullopt, int stride = Size,
                                          const std::vector<bool>* cutawayMask = nullptr);
    static std::uint16_t WallPatternId(std::uint16_t pattern, int zoom);
    static int WallPaletteId(int paletteId) { return paletteId >= 0 && paletteId <= 65535 ? paletteId : 0; }
    static int RuntimeSlotSpriteFrame(int scale, int animationFrame) { return 3 - scale + animationFrame * 3; }
    static int RuntimeSlotOverlayFrame(int scale) { return 3 - scale; }
    static std::pair<int, int> RuntimeSlotSpeechImagePosition(float renderX, float renderY, float slotZ, int width,
                                                              int height, int scale = 2);
    static std::pair<int, int> RuntimeSlotSpritePosition(float renderX, float renderY, float slotZ, int height,
                                                         std::int16_t boundsLeft = 0, std::int16_t boundsTop = 0,
                                                         int scale = 2);
    static void KeySpeechBitmapTransparency(int width, int height, std::vector<std::uint8_t>& rgba, bool isPerson = false);

    using SpriteKeyTuple = std::tuple<std::uint32_t, int, int>;
    using PartKey = std::tuple<const SimsEngine::Formats::IffFile*, std::uint16_t, std::uint16_t>;
    struct PartKeyHash {
        std::size_t operator()(const PartKey& key) const {
            return std::hash<const void*>()(std::get<0>(key)) * 31 + std::get<1>(key) * 65599u + std::get<2>(key);
        }
    };
    using PartMap = Base::Dictionary<PartKey, std::shared_ptr<const SimsEngine::Content::ObjectEntry>, PartKeyHash>;
    static std::optional<int> ShadowId(const SimsEngine::Content::ObjectEntry& entry, const PartMap& parts);
    static bool ShadowMaskIsValid(int mask);
    static std::array<int, 4> ShadowLookupValues(int mask);
    static int RotateShadowId(int shadowId, int quarterTurns);
    static float ShadowLookup(int type, float value);
    static float EvaluateFloorShadowShade(std::span<const int> lookupTypes, float u, float v);
    static std::vector<std::pair<int, int>> CutawayRectangle(const LotCamera& camera, int sourceX, int sourceY, int lotSize);
    static int CutawayStoryPixels(int zoom);

    // ---- SceneExporter.Foundations.cs ----
    static constexpr std::uint16_t FoundationTopPattern = 13;
    static constexpr int BlockedFloorRoom = 0x10000;
    struct FoundationTop {
        int Texture = 0;
        std::optional<int> Near;
        std::optional<int> Far;
    };
    struct FoundationSide {
        int Texture = 0;
        float HeightMeters = 0;
    };
    // The vertex of a mesh and the tile it came from: (Vertex, TileX, TileY).
    using MeshVertexList = Base::ChunkedVector<std::tuple<Vertex, int, int>>;  // in pieces, as SpriteList
    static float FoundationAreaLift(const SimsEngine::World::LotFoundation* foundation, int left, int top, int right, int bottom);
    static constexpr int StairwellSoilSize = 32;
    static std::vector<std::uint8_t> StairwellSoil(float shade);
    // The C# returns the ground foundation itself when nothing overhangs; SameAsGround says so.
    struct UpperFoundationResult {
        std::optional<SimsEngine::World::LotFoundation> Value;
        bool SameAsGround = false;
    };
    static UpperFoundationResult UpperFoundation(const SimsEngine::World::LotFoundation* foundation, const SimsEngine::Formats::IffFile& lot,
                                                 SimsEngine::Simulation::SimulationWorld& world);
    static std::optional<std::vector<float>> OverhangLift(const SimsEngine::World::LotFoundation* ground,
                                                          const UpperFoundationResult& upper, int viewLevel, int lotSize);
    static std::optional<std::vector<float>> FoundationRoofCellLift(const SimsEngine::World::LotFoundation* foundation,
                                                                    const SimsEngine::World::RoofGrid& grid);
    static void EmitFoundations(const SimsEngine::World::LotFoundation& foundation, const LotCamera& camera, int lotSize,
                                const std::function<float(float, float)>& ground, const FoundationTop& top,
                                const std::function<std::optional<FoundationSide>(std::uint16_t, bool)>& side,
                                const std::function<std::optional<int>(int, int)>& room,
                                const std::function<std::optional<int>(int, int)>& roomAtPosition,
                                const std::function<bool(int, int)>& include, const std::function<bool(int, int, int)>& walled,
                                MeshList& meshes, MeshVertexList& meshVertices);
    // ---- SceneExporter.Roofs.cs ----
    static std::vector<std::uint8_t> RoofStories(const SimsEngine::Formats::IffFile& lot, int lotSize, int stories);
    struct FlatWallFace {
        int Width = 0;
        int Height = 0;
        std::vector<std::uint8_t> Bytes;
        float StoryFraction = 0;
        std::vector<int> Feet;
    };
    static std::optional<FlatWallFace> FlattenWallFace(const std::vector<std::uint8_t>& rgba, int width, int height,
                                                       std::optional<bool> descending);
    static constexpr float NearPixelsPerHeight = 80.0f;
    static constexpr float SeamlessMatch = 0.65f;
    static std::vector<std::uint8_t> SeamlessSiding(const std::vector<std::uint8_t>& rgba, int width, int rows);
    static std::pair<int, std::vector<std::uint8_t>> SlantSiding(const std::vector<std::uint8_t>& siding, int width, int rows,
                                                                 const std::vector<int>& feet, bool descending);
    static constexpr std::array<float, 4> RoofEdgeTint{0.82f, 0.82f, 0.82f, 1.0f};
    static constexpr std::array<float, 4> RoofSelectedTint{0.55f, 0.85f, 1.0f, 0.4f};
    static constexpr std::array<float, 4> RoofErasingTint{1.0f, 0.2f, 0.15f, 0.35f};
    static constexpr std::array<float, 4> RoofErasingGhostTint{1.0f, 0.55f, 0.5f, 0.6f};
    static constexpr std::array<float, 4> RoofGhostTint{1.0f, 1.0f, 1.0f, 0.6f};
    static constexpr std::array<float, 4> RoofGhostWashTint{0.55f, 0.8f, 1.0f, 0.42f};
    static constexpr std::array<float, 4> RoofOutlineTint{1.0f, 1.0f, 1.0f, 0.95f};
    static constexpr std::array<float, 4> RoofRefusedOutlineTint{1.0f, 0.35f, 0.3f, 0.95f};
    static constexpr float RoofOutlineWidth = 0.07f;
    struct OutlineVertex {
        Base::Vector3 Position;
        float U = 0;
        float V = 0;
    };
    static std::vector<OutlineVertex> RoofFootprintOutline(const SimsEngine::World::DrawnRoof& roof, float altitude);
    static constexpr float RoofMarkBias = 0.0008f;
    static constexpr float RoofGhostBias = 0.02f;
    static constexpr const char* RoofSelectionTexture = "roof-selection.rgba";
    static constexpr const char* RoofShadeTexture = "roof-shade.rgba";
    static constexpr int RoofShadeRows = 64;
    static constexpr float RoofShadeDarkest = 0.5f;
    static constexpr float RoofShadeBias = 0.0002f;
    static float RoofShadeV(float occlusion);
    static std::vector<std::uint8_t> RoofShadeBytes();
    static constexpr float RoofBoardShade = 0.55f;
    static constexpr std::uint16_t RoofBoardPattern = 1;
    static constexpr int RoofBoardRows = 19;
    struct Rgb {
        float R = 0, G = 0, B = 0;
    };
    static std::optional<Rgb> AverageBmpColor(const std::vector<std::uint8_t>& bmp);
    static void TintRoofBoard(std::vector<std::uint8_t>& band, Rgb roof);
    static std::optional<std::vector<std::uint8_t>> RoofBoardBand(const std::vector<std::uint8_t>& rgba, int width, int height);
    struct FlatImage {
        int Width = 0;
        int Height = 0;
        std::vector<std::uint8_t> Bytes;
    };
    static std::optional<FlatImage> FlattenWallObject(const std::vector<std::uint8_t>& rgba, int width, int height);
    static std::pair<std::vector<std::uint8_t>, int> ComposeDormerFront(const std::vector<std::uint8_t>& siding, int width,
                                                                        int height, const FlatImage& window, int sill);


    // ---- SceneExporter.WallsAndGhosts.cs: small shared helpers ----
    static std::optional<SimsEngine::Formats::LotArray> ReadArray(const SimsEngine::Formats::IffFile& lot, int id);
    static std::optional<SimsEngine::Formats::LotArray> ReadWalls(const SimsEngine::Formats::IffFile& lot, int level);
    static std::vector<float> ReadHeights(const SimsEngine::Formats::IffFile& lot);
    static std::vector<std::int16_t> TerrainHeights(const SimsEngine::Formats::IffFile& lot, int lotSize);
    static std::vector<std::uint8_t> ReadGrass(const SimsEngine::Formats::IffFile& lot);
    static std::vector<std::uint16_t> ReadFloors(const SimsEngine::Formats::IffFile& lot, int level);
    static std::uint16_t WallStyle0(Base::ByteSpan tile);
    static std::uint16_t WallStyle1(Base::ByteSpan tile);
    static std::uint16_t WallPattern(Base::ByteSpan tile, int slot);
    static SimsEngine::Simulation::XObject* ContainmentParent(SimsEngine::Simulation::SimulationWorld& world,
                                                              SimsEngine::Simulation::XObject& entity);
    static bool HeadSlotTargets(SimsEngine::Simulation::SimulationWorld& world, SimsEngine::Simulation::XPerson& owner,
                                const SimsEngine::Simulation::XObject* attached);
    static Base::Vector3 ResolveObjectPosition(
        SimsEngine::Simulation::XObject& entity, SimsEngine::Simulation::XObject* container,
        const std::function<Base::Vector3(const SimsEngine::Simulation::ObjectPosition&)>& rootPosition,
        const std::function<Base::Vector3(SimsEngine::Simulation::XPerson&)>& headPosition,
        const std::function<Base::Vector3(SimsEngine::Simulation::XObject&, int)>& authoredSlotPosition,
        const std::function<Base::Vector3(SimsEngine::Simulation::XPerson&)>& handPosition = nullptr,
        const std::function<Base::Vector3(SimsEngine::Simulation::XPerson&)>& pelvisPosition = nullptr,
        const std::function<Base::Vector3(SimsEngine::Simulation::XPerson&)>& headAttachmentPosition = nullptr);
    static bool IsHierarchyContained(const SimsEngine::Simulation::XObject* entity);
    static std::pair<float, float> RotateCardinalOffset(int direction, float dx, float dy);
    static std::pair<float, float> SpriteDepth(const LotCamera& camera, Base::Vector3 centre, Base::Vector3 offset);

    // ---- SceneExporter.CutawayAndAnimation.cs: cutaway masks and elevation ----
    using Mask = std::vector<std::uint8_t>;
    static Mask CutawayMatrix(const SimsEngine::World::RoomMap& rooms, const LotCamera& camera, int lotSize,
                              const std::set<std::uint16_t>& selectedRooms,
                              const std::set<std::pair<int, int>>& extraTiles, int zoom = 2,
                              const std::function<float(int, int)>& altitudePixels = nullptr);
    static std::uint16_t CutawayProbeRoom(const SimsEngine::World::RoomMap& rooms, const LotCamera& camera, int lotSize,
                                          int tileX, int tileY, int zoom = 2);
    struct EdgeOwnerResult {
        int X, Y, Side;
    };
    static EdgeOwnerResult EdgeOwner(int x, int y, int neighbourX, int neighbourY);
    static bool DynamicSpriteVisible(int spriteId, int dynamicBase, int dynamicCount, const std::vector<std::int16_t>* flags);
    static int TerrainType(std::int16_t house);
    static float HeightAtArray(const std::vector<float>& heights, int x, int y);
    static float ElevationAt(const std::vector<float>& heights, float baseHeight, float x, float y);
    static std::optional<Mask> ComputeCutawayMask(
        const SimsEngine::World::RoomMap* rooms, const LotCamera& camera, int lotSize, const std::string& wallMode,
        std::optional<std::pair<int, int>> cutawayTile, const std::vector<std::uint16_t>* cutawayRooms,
        std::optional<std::pair<int, int>> cutawaySim, int cutawayZoom, const std::vector<float>& heights,
        float baseHeight, bool raiseHoveredWalls = false, const SimsEngine::Formats::LotArray* viewLevelWalls = nullptr,
        const SimsEngine::World::LotFoundation* foundation = nullptr);
    static void ApplyWallpaperCutawayRaise(Mask& mask, const SimsEngine::Formats::LotArray& viewLevelWalls,
                                           const SimsEngine::World::RoomMap& rooms, const LotCamera& camera, int lotSize,
                                           int wtX, int wtY);

    // ---- SceneExporter.LotBuilder.cs tail: caches and depth textures ----
    using ByteArray = std::shared_ptr<const std::vector<std::uint8_t>>;
    using FileMap = Base::Dictionary<std::string, ByteArray>;
    using FileId = std::tuple<const SimsEngine::Formats::IffFile*, std::uint16_t>;
    static inline ConcurrentCache<FileId, SimsEngine::Formats::DrawGroup> groupCache;
    static inline ConcurrentCache<FileId, SimsEngine::Formats::DepthSprite> depthSpriteCache;
#ifdef _EE
    // Only wanted to make a texture that does not exist yet; what is drawn is the textures.
    static constexpr std::size_t DepthSpriteCacheBytes = 1024 * 1024;
#else
    static constexpr std::size_t DepthSpriteCacheBytes = 4 * 1024 * 1024;
#endif
    static constexpr std::size_t HalfArtSpriteBytes = 512 * 1024;  // of each decoded sprite cache, after a scene
    static std::size_t DecodedBytes(const SimsEngine::Formats::DepthSprite& sprite);
    static inline ConcurrentCache<FileId, SimsEngine::Formats::Sprite> spriteCache;
    // (file, palette id, sprite key, frame)
    static inline ConcurrentCache<std::tuple<const SimsEngine::Formats::IffFile*, int, int, int>, std::vector<std::uint8_t>>
        partRgbaBytesCache;
    static inline ConcurrentCache<std::tuple<const SimsEngine::Formats::IffFile*, int, int>, std::vector<std::uint8_t>>
        partDepthBytesCache;
    struct FloorShadowBytes {
        int Width = 0, Height = 0;
        std::optional<std::vector<std::uint8_t>> Bytes;
    };
    static inline ConcurrentCache<std::tuple<const SimsEngine::Formats::IffFile*, int, int, int>, FloorShadowBytes>
        floorShadowBytesCache;
    static inline ConcurrentCache<std::tuple<int, int, int>, std::vector<std::uint8_t>> archDepthBytesCache;
    static inline ConcurrentCache<std::tuple<const SimsEngine::Formats::IffFile*, int, int, bool>, std::vector<std::uint8_t>>
        loweredJunctionDepthBytesCache;
    struct WallRgbaBytes {
        int Width = 0, Height = 0;
        std::vector<std::uint8_t> Bytes;
    };
    static inline ConcurrentCache<std::tuple<const SimsEngine::Formats::IffFile*, std::uint16_t, const SimsEngine::Formats::IffFile*,
                                             std::uint16_t, int, int, bool>,
                                  WallRgbaBytes>
        wallRgbaBytesCache;
    static inline ConcurrentCache<std::tuple<const SimsEngine::Formats::IffFile*, int>,
                                  std::shared_ptr<const std::vector<SimsEngine::Formats::PaletteColor>>>
        objectPaletteCache;
    static std::shared_ptr<const SimsEngine::Formats::DrawGroup> CachedGroup(const SimsEngine::Formats::IffFile& file,
                                                                             const SimsEngine::Formats::IffChunk& chunk);
    static std::shared_ptr<const SimsEngine::Formats::DepthSprite> CachedDepthSprite(const SimsEngine::Formats::IffFile& file,
                                                                                     const SimsEngine::Formats::IffChunk& chunk);
    static std::shared_ptr<const SimsEngine::Formats::Sprite> CachedSprite(const SimsEngine::Formats::IffFile& file,
                                                                           const SimsEngine::Formats::IffChunk& chunk);
    static void TrimTransientCaches();
    static void ReleaseFullSizeArt();  // for HalfArt, after a scene
    static void ReleaseDecodedArt();   // every decoded picture kept, when memory has run out: read again when wanted
    // Drops what is cached by the address of a parsed file. Once a lot's server is gone its files are too, so none of
    // it can be asked for again (except wrongly, by a new file at the same address).
    static void ForgetFileCaches();
    static ByteArray ResolveLoweredJunctionDepthBytes(const SimsEngine::Formats::IffFile& wallArtwork, int zoom, int frame,
                                                      bool loweredSheet, const SimsEngine::Formats::IndexedFrame& artFrame,
                                                      const SimsEngine::Formats::IndexedFrame& maskFrame);
    using WallDepthKey = std::tuple<int, int, int>;
    using WallDepthTextures = Base::Dictionary<WallDepthKey, int, TupleHash>;
    static int ResolveArchitectureDepthTexture(int configuration, int width, int height, std::vector<Texture>& textures,
                                               FileMap& files, WallDepthTextures& wallDepthTextures);

    // ---- SceneExporter.WallsAndGhosts.cs: sprite parts and wall texture bytes ----
    static bool IsFenceStyle(std::uint16_t style) { return style == 2 || style == 12 || style == 13 || style == 14; }
    static void SoftenBakedRim(std::vector<std::uint8_t>& rgba, int width, int height);
    static std::shared_ptr<const std::vector<SimsEngine::Formats::PaletteColor>> PaletteFor(
        const SimsEngine::Formats::IffFile& file, int paletteId);
    struct DgrpPart {
        const SimsEngine::Formats::DepthFrame* Frame = nullptr;
        const SimsEngine::Formats::IndexedFrame* Legacy = nullptr;
        int Width = 0, Height = 0, PaletteId = -1;
        // keeps the cached sprite alive while Frame/Legacy point into it
        std::shared_ptr<const void> Owner;
    };
    // A sprite's palette and frame sizes, without pixels: a fraction of a kilobyte to keep, where reading it again means
    // the disc and decoding every frame.
    struct SpriteShape {
        int PaletteId = -1;
        std::vector<SimsEngine::Formats::DepthFrame> Frames;
    };
    static inline ConcurrentCache<FileId, SpriteShape> spriteShapeCache;
    static std::shared_ptr<const SpriteShape> CachedSpriteShape(const SimsEngine::Formats::IffFile& file, const SimsEngine::Formats::IffChunk& chunk);
    // With shapeOnly, an SPR2 part's Frame has its size and no pixels.
    static DgrpPart ReadDgrpPart(const SimsEngine::Formats::IffFile& file, const SimsEngine::Formats::DrawGroupSprite& part,
                                 std::int16_t objectId, Base::HashSet<std::string>* missingResources, bool shapeOnly = false);
    static ByteArray GetPartRgbaBytes(const SimsEngine::Formats::IffFile& file, const SimsEngine::Formats::DrawGroupSprite& part,
                                      const SimsEngine::Formats::DepthFrame* frame,
                                      const SimsEngine::Formats::IndexedFrame* legacy, int width, int height, int paletteId);
    static ByteArray GetPartDepthBytes(const SimsEngine::Formats::IffFile& file, const SimsEngine::Formats::DrawGroupSprite& part,
                                       const SimsEngine::Formats::DepthFrame& frame);
    static ByteArray ReadGeneratedOrStoredTextureBytes(const FileMap& files, const std::string& directory,
                                                       const std::string& fileName);
    // Stores a picture of the art (RGBA, or depth8), halved under HalfArt, and gives its record. `palettize` keeps
    // RGBA as "pal8" where it can.
    static Texture StoreArt(FileMap& files, const std::string& name, int width, int height, const std::string& encoding,
                            ByteArray bytes, bool palettize = false);
    // Stored pixels at Width x Height again, for pictures made out of other pictures.
    static ByteArray FullArt(const Texture& texture, ByteArray stored);
    static bool TryGetFullArt(const FileMap& files, const Texture& texture, ByteArray& bytes);
    using SplitKey = std::tuple<int, int>;
    using SplitTextures = Base::Dictionary<SplitKey, int, TupleHash>;
    static int SplitVerticalWallTexture(int leftTexture, int rightTexture, std::vector<Texture>& textures, FileMap& files,
                                        SplitTextures& splitTextures, const std::string& directory = "");

    // ---- SceneExporter.VoxelHull.cs ----
    static constexpr float OrthoDepthHalfStep = 1.0f / 97.97959f;
    struct VoxelStamp {
        const SimsEngine::Formats::IffFile* File = nullptr;
        std::uint16_t GroupId = 0;
        const SimsEngine::Formats::Objd* Definition = nullptr;  // compared by identity like the C# reference
        int Direction = 0;
        std::optional<std::vector<std::int16_t>> DynamicSpriteFlags;
        float OriginX = 0, OriginY = 0, OriginZ = 0;
        int Level = 1;
        float GroundAoScale = 1.0f;
        bool IsFoliage = false;
    };
    static OverheadMapRecord BuildOrthoDepthMap(int lotSize, int cameraOrientation, const std::vector<VoxelStamp>& stamps,
                                                const std::function<float(float, float)>& elevation = nullptr,
                                                const std::function<float(float, float)>& foundationLift = nullptr);

    using WallTextureKey = std::tuple<std::uint16_t, const SimsEngine::Formats::IffFile*, std::uint16_t, std::uint16_t, int, bool, int, bool>;
    using WallTextures = Base::Dictionary<WallTextureKey, int, TupleHash>;

    // A lot's sprites are too long for one array in the PS2's heap.
    using SpriteList = Base::ChunkedVector<SceneSprite>;
    // The records Build produces and the animation passes patch. Unlike the sprite records they carry no
    // JsonIgnore attributes: every member is written, nulls as null, in this order.
    struct CutawaySceneDelta {
        std::int64_t BaseRevision = 0;
        int TextureStart = 0;
        int StaticStart = 0;
        int RemoveCount = 0;
        std::vector<Texture> Textures;
        SpriteList Sprites;
        Base::Json ToJson() const;
    };
    struct ExportedLotScene {
        std::int16_t House = 0;
        float Width = 0, Height = 0;
        int LotSize = 0;
        std::vector<int> FloorDiagonals;
        std::vector<std::int16_t> TerrainHeights;
        int CameraOrientation = 0;
        float OriginX = 0, OriginY = 0;
        std::string WallMode;
        bool RoofsVisible = false;
        int ViewLevel = 0;
        int Stories = 0;
        std::optional<SceneLighting::State> Lighting;
        std::vector<Texture> Textures;
        SpriteList Sprites;
        std::vector<SoundSourceRecord> SoundSources;
        TerrainList Terrain;
        float PlacementLift = 0;
        MeshList Meshes;
        std::vector<CensorRect> CensorRects;
        std::vector<std::string> Limitations;
        std::vector<std::string> MissingResources;
        std::optional<OverheadMapRecord> OverheadMap;
        std::optional<std::vector<OverheadFeedbackRecord>> OverheadFeedback;
        std::optional<std::vector<SkillMeterRecord>> SkillMeters;
        std::optional<OverheadMapRecord> VoxelMap;
        std::optional<std::vector<std::vector<SceneSprite>>> Scenery;
        std::optional<std::vector<int>> NonInteractiveObjectIds;
        std::optional<std::vector<SceneryType>> SceneryTypes;
        bool LotThumbnail = false;
        std::optional<float> ThumbnailFootprintMinX, ThumbnailFootprintMaxX, ThumbnailFootprintMaxY;
        std::optional<std::vector<std::uint8_t>> RoofStories;  // base64
        std::optional<std::vector<float>> OverhangLift;
        std::optional<std::vector<int>> FloorRooms;
        std::optional<std::vector<float>> FloorLifts;
        std::optional<CutawaySceneDelta> Delta;
        Base::Json ToJson() const;
    };
    // AnimatedJsonPayload (the non-direct animation frame); Meshes are the C# anonymous objects, already written as JSON.
    struct AnimatedJsonPayload {
        std::int64_t BaseRevision = 0, Sequence = 0, Updates = 0;
        int TextureStart = 0;
        std::optional<SceneLighting::State> Lighting;
        std::vector<std::string> MissingResources;
        std::vector<Texture> Textures;
        SpriteList Sprites;
        std::vector<Base::Json> Meshes;
        std::vector<CensorRect> CensorRects;
        std::optional<std::vector<OverheadFeedbackRecord>> OverheadFeedback;
        std::optional<std::vector<SkillMeterRecord>> SkillMeters;
        std::optional<OverheadMapRecord> VoxelMap;
        bool VoxelMapCleared = false;
        std::optional<std::vector<int>> NonInteractiveObjectIds;
        Base::Json ToJson() const;
    };
    static Base::Json AnimatedMeshJson(const Mesh& mesh, float shiftX, float shiftY);
    // FullJsonPayload for a built scene (the client wire format).
    static Base::Json BuildJsonScene(const ExportedLotScene& payload);
    struct DirectAnimationMesh {
        int Texture = 0;
        int ObjectID = 0;
        float Depth = 0;
        int Level = 0;
        std::optional<int> Room;
        std::optional<ZoomImage> FloorShadow, FloorShadowNear, FloorShadowFar;
        std::vector<Vertex> Vertices;
        float ShiftX = 0, ShiftY = 0;
        std::optional<std::vector<float>> Tint;
        std::optional<bool> Indicator;
        Base::Json ToJson() const;
    };
    struct DirectAnimationFrame {
        std::int64_t BaseRevision = 0, Sequence = 0, Updates = 0;
        int TextureStart = 0;
        std::optional<SceneLighting::State> Lighting;
        std::vector<Texture> Textures;
        SpriteList Sprites;
        std::vector<DirectAnimationMesh> Meshes;
        std::vector<CensorRect> CensorRects;
        std::optional<std::vector<OverheadFeedbackRecord>> OverheadFeedback;
        std::optional<std::vector<SkillMeterRecord>> SkillMeters;
        std::optional<OverheadMapRecord> VoxelMap;
        bool VoxelMapUpdated = false;
        std::optional<std::vector<int>> NonInteractiveObjectIds;
        Base::Json ToJson() const;
    };

    // A door saved with the lot, replayed while the cutaway changes.
    struct SavedDoor {
        const SimsEngine::Content::ObjectEntry* Entry = nullptr;
        std::uint32_t Guid = 0;
        std::int16_t Id = 0;
        float X = 0, Y = 0;
        int TileX = 0, TileY = 0, Level = 0, Direction = 0;
        std::uint16_t Flags1 = 0, Flags2 = 0;
        std::int16_t WallPlacement = 0, Graphic = 0;
        std::vector<std::int16_t> DynamicSpriteFlags;
    };

    // Hands out vertex buffers frame after frame without reallocating (the C# VertexArena).
    class VertexArena {
    public:
        void BeginFrame();
        // The buffer stays valid until the next BeginFrame.
        std::shared_ptr<std::vector<Vertex>> Rent(std::size_t length);

    private:
        std::vector<std::shared_ptr<std::vector<Vertex>>> buffers_;
        std::size_t cursor_ = 0;
    };

    struct ObjectSpriteCacheKey {
        std::uint32_t Guid = 0;
        float OriginX = 0, OriginY = 0, OriginZ = 0;
        int Level = 0, Direction = 0;
        std::int16_t Graphic = 0;
        bool Contained = false, ShadowHidden = false, Lit = false;
        int SubtileRoom = 0, RoomLightByte = 0, CameraOrientation = 0, SpriteVariant = 0;
        bool DynamicShadow = false;
        // record struct equality: the float members compare with float.Equals, so NaN equals NaN
        friend bool operator==(const ObjectSpriteCacheKey& a, const ObjectSpriteCacheKey& b);
    };
    struct CachedObjectSprites {
        ObjectSpriteCacheKey Key;
        std::optional<std::vector<std::int16_t>> DynamicFlags;
        std::vector<SceneSprite> Sprites;
    };

    using SpriteKey = SpriteKeyTuple;
    using ShiftedSpriteMap = std::unordered_map<const void*, std::shared_ptr<SceneSprite>>;

    // Everything the animation passes keep between frames of one lot.
    struct Kept {
        std::vector<Texture> Textures;
        int BaseTextureCount = 0;
        Base::Dictionary<SpriteKey, int, TupleHash> SpriteTextures;
        Base::Dictionary<std::tuple<std::uint32_t, int>, std::tuple<int, int, int>, TupleHash> SpeechImageTextures;
        Base::Dictionary<SpriteKey, int, TupleHash> SpriteDepthTextures;
        // Sprite textures earlier scenes of the lot listed and this one does not (another turn of the camera): their
        // files are still there.
        Base::Dictionary<SpriteKey, Texture, TupleHash> RetiredTextures;
        Base::Dictionary<SpriteKey, Texture, TupleHash> RetiredDepthTextures;
        Base::Dictionary<std::tuple<int, int, int>, std::optional<int>, TupleHash> FloorShadowTextures;
        Base::Dictionary<std::string, int> AvatarTextures;
        Base::Dictionary<std::tuple<std::int16_t, int>, std::tuple<std::string, std::string, std::string>, TupleHash> AvatarTextureNames;
        Base::Dictionary<std::int16_t, CachedObjectSprites> ObjectSprites;
        Base::HashSet<std::string> Written;
        std::vector<float> Heights;
        float BaseHeight = 0;
        std::shared_ptr<SimsEngine::World::LotFoundation> Foundation;
        std::shared_ptr<SimsEngine::World::LotFoundation> UpperFoundation;
        const SimsEngine::World::LotFoundation* StoryFoundation(int level) const;
        std::optional<Mask> CutawayMask;
        std::optional<Mask> WallAdjacentTiles;
        int ViewLevel = 0;
        std::string WallMode = "down";
        int CameraOrientation = 0;
        std::optional<std::pair<int, int>> CutawayTile;
        std::vector<std::uint16_t> CutawayRooms;
        std::optional<std::pair<int, int>> CutawaySim;
        int CutawayZoom = 2;
        Base::HashSet<std::int16_t> WallObjectIds;
        std::vector<SavedDoor> SavedDoors;
        float ShiftX = 0, ShiftY = 0;
        ShiftedSpriteMap ShiftedSprites;
        ShiftedSpriteMap ShiftedSpritesSpare;
        float ShiftedSpritesX = std::numeric_limits<float>::quiet_NaN();
        float ShiftedSpritesY = std::numeric_limits<float>::quiet_NaN();
        std::optional<SceneLighting::State> CachedLighting;
        std::uint64_t CachedLightingXor = 0;
        std::uint64_t CachedLightingSum = 0;
        int CachedLightingRoomCount = -1;
        int CachedLightingMapRooms = -1;
        int CachedLightingMinute = -1;
        int CachedLightingPhase = -1;
        std::int16_t CachedLightingHouse = -1;
        std::int64_t LastAnimatedUpdates = -1;
        std::optional<SpriteList> CachedNonCarriedObjectSprites;
        std::optional<std::vector<SceneLighting::Light>> CachedSubTickLights;
        std::shared_ptr<const SimsEngine::Formats::IffFile> FloorArtwork;
        bool HasFloorArtwork = false;
        std::optional<std::vector<SceneLighting::Window>> CachedSubTickWindows;
        bool CutawayRaiseHoveredWalls = false;
        std::optional<SimsEngine::Formats::LotArray> ViewLevelWalls;
        std::optional<std::vector<std::tuple<int, int, int, int>>> CutawayWallPairs;
        std::optional<std::vector<std::pair<int, int>>> CutawayDiagonalTiles;
        Base::Dictionary<std::tuple<int, int, int, int>, WallStyleArt, TupleHash> ObjectStyles;
        Base::Dictionary<std::tuple<int, int, int, int>, int, TupleHash> WallObjectKinds;
        bool HasLiveObjects = false;
        int SpriteVariant = 0;
        std::shared_ptr<SimsNative::Plugins::IPluginObjectSpriteModifier> SpriteModifier;
        std::optional<Base::HashSet<std::int16_t>> ModifiedSpriteObjectIds;
        std::optional<Base::Dictionary<std::tuple<std::int16_t, int>, SimsNative::Plugins::PluginObjectSpriteOverride, TupleHash>> SpriteOverrides;
        std::optional<OverheadMapRecord> CachedVoxelMap;
        int CachedVoxelLotSize = 0;
        int CachedVoxelCameraOrientation = -1;
        float CachedVoxelBaseHeight = 0;
        std::optional<std::vector<float>> CachedVoxelHeights;
        std::optional<std::vector<VoxelStamp>> CachedVoxelStamps;
        Base::HashSet<std::int16_t> DynamicShadowObjectIds;
        Base::Dictionary<std::int16_t, std::tuple<int, int, int>> LastObjectPositions;
        std::shared_ptr<const SimsEngine::Formats::IffFile> Lot;
        bool RoofsVisible = false;
        std::optional<int> StoriesOverride;
        std::optional<std::string> FanGroundKey;
        std::optional<std::string> StairwellKey;
        WallTextures WallTextureIds;
        Base::Dictionary<std::tuple<int, int, bool>, int, TupleHash> WallJunctionTextures;
        Base::Dictionary<std::tuple<int, int, bool>, int, TupleHash> WallJunctionDepthTextures;
        Base::Dictionary<std::tuple<int, int, int>, int, TupleHash> WallDepthTextureIds;
        Base::Dictionary<std::tuple<int, int, bool>, int, TupleHash> WallStripTextures;
        Base::Dictionary<std::tuple<int, int>, int, TupleHash> WallSplitTextureIds;
        std::optional<std::size_t> StaticMeshCount;  // of Exported->Meshes: those of no object, which come first
        std::optional<MeshVertexList> StaticMeshVertices;
        float StaticMinX = 0, StaticMaxX = 0, StaticMinY = 0, StaticMaxY = 0;
        bool HasStaticBounds = false;
        bool HasCachedScenery = false;
        std::optional<std::vector<std::vector<SceneSprite>>> CachedScenery;
        std::optional<std::vector<SceneryType>> CachedSceneryTypes;
        int WallSpriteStart = 0, WallSpriteCount = 0;
        std::tuple<float, float, float, float> NonWallBounds{};
        bool WallsBound = false;
        std::shared_ptr<const ExportedLotScene> Exported;  // shared with the stored scene payload
    };

    struct AnimationState {
        std::int64_t Revision = 0;
        std::shared_ptr<Kept> KeptState;
        VertexArena AvatarVertices;
    };

    static bool CutawayMaskMatches(SimsEngine::Simulation::SimulationWorld& world, AnimationState& state, std::int64_t revision,
                                   int viewLevel, const std::string& wallMode, int cameraOrientation,
                                   std::optional<std::pair<int, int>> cutawayTile, const std::vector<std::uint16_t>* cutawayRooms,
                                   std::optional<std::pair<int, int>> cutawaySim, int cutawayZoom, bool raiseHoveredWalls = false);
    static bool CutawayChangesIgnoreWallsAndPortals(SimsEngine::Simulation::SimulationWorld& world, int viewLevel, int lotSize,
                                                    const Mask& previousMask, const Mask& nextMask,
                                                    const Kept& kept);
    // Returns the stored scene path, or nothing when the delta cannot be applied.
    static std::optional<std::string> CommitCutawayDelta(
        Kept& kept, AnimationState& retain, std::int64_t revision, const std::string& directory, const SpriteList& sprites,
        int wallSpriteStart, int wallSpriteEnd, const std::vector<Texture>& textures, const FileMap& files,
        const std::optional<Mask>& cutawayMask, const std::optional<Mask>& wallAdjacentTiles,
        const std::optional<SimsEngine::Formats::LotArray>& viewLevelWalls,
        const std::optional<std::vector<std::tuple<int, int, int, int>>>& cutawayWallPairs,
        const std::optional<std::vector<std::pair<int, int>>>& cutawayDiagonalTiles,
        const Base::Dictionary<std::tuple<int, int, int, int>, WallStyleArt, TupleHash>& objectStyles,
        const Base::Dictionary<std::tuple<int, int, int, int>, int, TupleHash>& wallObjectKinds,
        const Base::HashSet<std::int16_t>& wallObjectIds, const std::vector<SavedDoor>& savedDoors,
        std::optional<std::pair<int, int>> cutawayTile, const std::vector<std::uint16_t>* cutawayRooms,
        std::optional<std::pair<int, int>> cutawaySim, int cutawayZoom, bool raiseHoveredWalls, const WallTextures& wallTextures,
        const Base::Dictionary<std::tuple<int, int, bool>, int, TupleHash>& wallJunctionTextures,
        const Base::Dictionary<std::tuple<int, int, bool>, int, TupleHash>& wallJunctionDepthTextures,
        const Base::Dictionary<std::tuple<int, int, int>, int, TupleHash>& wallDepthTextures,
        const Base::Dictionary<std::tuple<int, int, bool>, int, TupleHash>& wallStripTextures,
        const Base::Dictionary<std::tuple<int, int>, int, TupleHash>& wallSplitTextures,
        const std::function<Base::Json(const ExportedLotScene&)>& jsonScene);

    // ---- SceneExporter.CutawayAndAnimation.cs: cutaway reuse, delta commit, lighting stamp ----
    struct LightingStampResult {
        std::uint64_t Xor = 0, Sum = 0;
        int RoomCount = 0, MapRooms = 0, Minute = 0, Phase = 0;
    };
    static std::uint64_t MixLightingTerm(std::uint64_t value);
    static LightingStampResult LightingStamp(SimsEngine::Simulation::SimulationWorld& world);
    static bool IsPersonHiddenBehindClosedRoof(SimsEngine::Simulation::SimulationWorld& world, SimsEngine::Simulation::XPerson& person);

    // ---- SceneExporter.cs: ghosts cut out of an already written scene file ----
    static std::optional<Base::Json> PlacementGhost(const std::string& scenePath, std::int16_t objectId,
                                                    const std::optional<std::string>& referenceScenePath = std::nullopt);
    static std::optional<Base::Json> PlacementGhost(const std::string& scenePath, const std::set<std::int16_t>& objectIds,
                                                    const std::optional<std::string>& referenceScenePath = std::nullopt);
    static std::optional<Base::Json> WallPaintGhost(const std::string& scenePath,
                                                    const std::set<std::tuple<int, int, int, int>>& changedWalls,
                                                    const std::optional<std::string>& referenceScenePath = std::nullopt);

    // ---- SceneExporter.WallsAndGhosts.cs: placement and cursor ghosts ----
    static void WriteGhostAssetFiles(const std::string& directory, Kept& kept, const FileMap& files);
    static std::optional<int> ResolveGhostSubtileRoom(const SimsEngine::World::RoomMap* roomMap, Base::Vector3 origin,
                                                      const SimsEngine::Simulation::XObject* source);
    static bool AppendDgrpGhostSprites(const SimsEngine::Content::ObjectEntry& entry, std::uint32_t guid, std::int16_t objectId,
                                       std::int16_t graphic, Base::Vector3 origin, int direction, int level, const LotCamera& camera,
                                       std::int16_t house, std::optional<int> subtileRoom, bool contained, bool litLightSource,
                                       const std::vector<std::int16_t>* dynamicSpriteFlags, std::vector<Texture>& textures,
                                       FileMap& files, Base::Dictionary<SpriteKeyTuple, int, TupleHash>& spriteTextures,
                                       Base::Dictionary<SpriteKeyTuple, int, TupleHash>& spriteDepthTextures,
                                       std::vector<SceneSprite>& sprites);
    static Base::Json FinalizeGhostObject(const std::string& directory, Kept& kept, int cameraOrientation,
                                          const std::vector<Texture>& textures, FileMap& files, const std::vector<SceneSprite>& sprites);
    static bool TryBuildPlacementGhost(const SimsEngine::Content::ObjectRegistry& registry,
                                       SimsEngine::Simulation::SimulationWorld& world, std::int16_t house, AnimationState& state,
                                       std::int64_t revision, const std::string& directory,
                                       const std::vector<SimsEngine::Simulation::XObject*>& entities, int viewLevel,
                                       int cameraOrientation, int lotSize, std::optional<Base::Json>& ghost);
    static bool TryBuildWallPaintGhost(const SimsEngine::Formats::IffFile& lot, SimsEngine::Simulation::SimulationWorld& world,
                                       const std::string& gameRoot, const std::string& directory, AnimationState& state,
                                       std::int64_t revision, int wallLevel, const std::string& wallMode,
                                       SimsEngine::World::LotWalls& previewWalls,
                                       const std::set<std::tuple<int, int, int, int>>& changedWalls, int cameraOrientation,
                                       int lotSize, std::optional<Base::Json>& wallPreview);
    static bool TryBuildCursorGhost(const SimsEngine::Content::ObjectRegistry& registry,
                                    SimsEngine::Simulation::SimulationWorld& world, std::int16_t house, AnimationState& state,
                                    std::int64_t revision, const std::string& directory, std::uint32_t guid, std::int16_t objectId,
                                    std::int16_t graphic, SimsEngine::Simulation::ObjectPosition position, int direction,
                                    int cameraOrientation, int lotSize, const std::vector<std::int16_t>* dynamicSpriteFlags,
                                    std::optional<Base::Json>& ghost);

    static bool DynamicFlagsSequenceEqual(const std::optional<std::vector<std::int16_t>>& left,
                                          const std::optional<std::vector<std::int16_t>>& right);
    static bool VoxelStampsStructureEqual(const std::optional<std::vector<VoxelStamp>>& left, const std::vector<VoxelStamp>& right);
    static bool VoxelStampsEqual(const std::optional<std::vector<VoxelStamp>>& left, const std::vector<VoxelStamp>& right);
    static bool CutawayRoomsSequenceEqual(const std::vector<std::uint16_t>& left, const std::vector<std::uint16_t>* right);

    // ---- SceneExporter.ThumbnailAo.cs ----
    static float SmoothstepAo(float edge0, float edge1, float x);
    static std::vector<std::uint8_t> ApplyWallSpriteAo(const std::vector<std::uint8_t>& src, int width, int height,
                                                       bool leftConcave, bool rightConcave);
    static std::vector<std::uint8_t> ApplyPropRootAo(const std::vector<std::uint8_t>& src, int width, int height);
    using ShadowedObjectTiles = Base::HashSet<std::tuple<int, int, int>, TupleHash>;
    using RoofCoverageByLevel = Base::Dictionary<int, std::shared_ptr<const SimsEngine::World::LotRoofCoverage>>;
    static void EmitThumbnailAmbientOcclusion(
        const SimsEngine::Formats::IffFile& lot, SimsEngine::Simulation::SimulationWorld& world,
        const SimsEngine::Content::ObjectRegistry& registry, int lotSize, int viewLevel, const LotCamera& camera,
        const std::vector<float>& heights, float baseHeight, const std::function<bool(int, int)>& isInThumbnailLot,
        const RoofCoverageByLevel* roofGrids, const ShadowedObjectTiles& shadowedObjectTiles, std::vector<Texture>& textures,
        FileMap& files, SpriteList& sprites, MeshList& meshes, MeshVertexList& meshVertices);

    // ---- SceneExporter.SpriteModifiers.cs ----
    struct CapturedGroupObject {
        SimsNative::Plugins::PluginObjectSpriteMember Member;
        SimsEngine::Content::ObjectRegistry::Entry Entry;
        std::optional<std::vector<std::int16_t>> DynamicFlags;
    };
    using PluginSpriteOverrides =
        Base::Dictionary<std::tuple<std::int16_t, int>, SimsNative::Plugins::PluginObjectSpriteOverride, TupleHash>;
    static std::optional<PluginSpriteOverrides> BuildPluginSpriteOverrides(
        const SimsEngine::Formats::IffFile& lot, SimsEngine::Simulation::SimulationWorld& world,
        const SimsEngine::Content::ObjectRegistry& registry, const LotCamera& camera, int lotSize,
        SimsNative::Plugins::IPluginObjectSpriteModifier* modifier,
        const std::function<Base::Vector3(SimsEngine::Simulation::XObject&)>& objectPosition,
        const std::function<bool(const SimsEngine::Simulation::XObject*)>& isContained);
    static std::vector<SimsNative::Plugins::PluginObjectSpritePart> CaptureGroupParts(const std::vector<CapturedGroupObject>& members,
                                                                                      const LotCamera& camera, float mediumUnitHeight);
    static std::vector<std::uint8_t> Upscale2xRgba(const std::vector<std::uint8_t>& src, int w, int h);
    static std::vector<std::uint8_t> Upscale2xDepth(const std::vector<std::uint8_t>& src, int w, int h);

    // ---- SceneExporter.Scenery.cs ----
    struct SceneryPrototypes {
        std::optional<std::vector<std::vector<SceneSprite>>> Prototypes;
        std::optional<std::vector<SceneryType>> Types;
    };
    using SpriteTextureMap = Base::Dictionary<std::tuple<std::uint32_t, int, int>, int, TupleHash>;
    using FloorShadowAt = std::function<std::optional<ZoomImage>(std::optional<int>, int, int, int, float, float, float)>;
    static std::vector<std::uint32_t> BiomeFallbackFloraGuids(std::int16_t house, int terrainType);
    static bool IsEligibleWildScenery(const SimsEngine::Content::ObjectRegistry& registry, const SimsEngine::Content::ObjectEntry& lead,
                                      int terrainType);
    static SceneryPrototypes BuildSceneryPrototypes(
        SimsEngine::Simulation::SimulationWorld& world, const SimsEngine::Content::ObjectRegistry& registry, const LotCamera& camera,
        std::int16_t house, int terrainType, int outsideLightByte, const PartMap& shadowParts,
        SimsNative::Plugins::IPluginObjectSpriteModifier* spriteModifier, int spriteVariant, std::vector<Texture>& textures,
        FileMap& files, SpriteTextureMap& spriteTextures, SpriteTextureMap& spriteDepthTextures, const FloorShadowAt& floorShadowAt);
    // Keyed by registry address (the C# ConditionalWeakTable): keep the registry alive while its parts are in use.
    static std::shared_ptr<const PartMap> GetShadowParts(const SimsEngine::Content::ObjectRegistry& registry);

    // The roof/floor/wall data the shelter queries need, kept per lot file (the C# ConditionalWeakTable).
    struct ShelterCacheEntry {
        const SimsEngine::Formats::IffFile* Lot = nullptr;
        std::uint64_t Fingerprint = 0;
        int StoriesCount = 0;
        std::vector<std::vector<std::uint16_t>> Floors;
        std::vector<std::optional<SimsEngine::Formats::LotArray>> Walls;
        std::vector<std::shared_ptr<SimsEngine::World::LotRoofCoverage>> Roofs;
        std::vector<std::shared_ptr<SimsEngine::World::RoomMap>> Rooms;
        std::vector<std::optional<std::set<std::uint16_t>>> RoofableRooms;
        std::optional<OverheadMapRecord> CachedOverheadMap;
        int CachedOverheadLotSize = 0;
        float CachedOverheadBaseHeight = 0;
    };

    struct ShelterQuery {
        ShelterQuery() = default;
        ShelterQuery(std::shared_ptr<const ShelterCacheEntry> cache, int lotSize) : cache_(std::move(cache)), lotSize_(lotSize) {}
        bool IsSheltered(SimsEngine::Simulation::ObjectPosition position) const;

    private:
        std::shared_ptr<const ShelterCacheEntry> cache_;
        int lotSize_ = 0;
    };

    static std::uint64_t HashLotArchitecture(const SimsEngine::Formats::IffFile& lot);
    static std::uint64_t LotArchitectureFingerprint(const SimsEngine::Formats::IffFile& lot);
    static std::uint64_t ArchitectureFingerprint(const SimsEngine::Formats::IffFile& lot, SimsEngine::Simulation::SimulationWorld& world);
    static std::shared_ptr<ShelterCacheEntry> GetShelterCache(const SimsEngine::Formats::IffFile& lot,
                                                              SimsEngine::Simulation::SimulationWorld& world);
    static ShelterQuery CaptureShelterQuery(const SimsEngine::Formats::IffFile* lot, SimsEngine::Simulation::SimulationWorld& world, int lotSize);
    static bool IsShelteredAt(const SimsEngine::Formats::IffFile* lot, SimsEngine::Simulation::SimulationWorld& world, int lotSize,
                              SimsEngine::Simulation::ObjectPosition position);
    static bool IsDirectRoofedAt(const ShelterCacheEntry& cache, int rLevel, float worldTileX, float worldTileY);
    static bool IsRoofFootprintAt(const ShelterCacheEntry& cache, int rLevel, float worldTileX, float worldTileY);
    static bool OutsideDiagonalWall(const ShelterCacheEntry& cache, int level, int tx, int ty, int wx16, int wy16);
    static bool IsCoveredSubtile(const ShelterCacheEntry& cache, int level, int tx, int ty, float fx, float fy);
    static std::uint16_t FloorPatternAt(const std::vector<std::uint16_t>& floors, const std::optional<SimsEngine::Formats::LotArray>& walls,
                                        int tx, int ty, float fx, float fy);
    static bool HasUpperFloorAt(const std::vector<std::uint16_t>& floors, const std::optional<SimsEngine::Formats::LotArray>& walls,
                                int tx, int ty, float fx, float fy);
    static bool HasPavedNonRoadFloorAt(const std::vector<std::uint16_t>& floors, const std::optional<SimsEngine::Formats::LotArray>& walls,
                                       int tx, int ty, float fx, float fy);

    // Lot FLRm / WALm material maps and the shared artwork tables.
    static SimsEngine::Formats::IffFile WriteLotMaterialMap(const SimsEngine::Formats::IffFile& lot, SimsEngine::Formats::ResourceType chunkType,
                                                            const std::string& reverseTag,
                                                            const Base::Dictionary<std::uint16_t, std::string>& map);
    static Base::Dictionary<std::uint16_t, std::string> ReadLotMaterialMap(const SimsEngine::Formats::IffFile& lot,
                                                                           SimsEngine::Formats::ResourceType chunkType);
    static std::vector<std::uint8_t> PackVertices(const std::vector<Vertex>& vertices, float shiftX, float shiftY);
    static std::shared_ptr<const SimsEngine::Formats::IffFile> OpenArtwork(const std::string& path);
    static std::shared_ptr<const SimsEngine::Formats::IffFile> TryOpenOptionalArtwork(const std::string& path);
    static const Base::Dictionary<int, SimsEngine::World::DynamicMaterialEntry>& DynamicFloorEntries(const std::string& gameRoot);
    static const Base::Dictionary<int, SimsEngine::World::DynamicMaterialEntry>& DynamicWallEntries(const std::string& gameRoot);
    static bool HasProductSpeechBuffers(const std::string& gameRoot);

    // A wall's and a floor's art as composed from its sprites, RGBA.
    static WallRgbaBytes ComposeWall(const SimsEngine::Formats::IndexedFrame& art,
                                     const std::vector<SimsEngine::Formats::PaletteColor>& colors,
                                     const SimsEngine::Formats::IndexedFrame& mask, int frame, int zoom, bool sealTop, bool soften);
    // Empty when the palette lacks a colour of the frame's.
    static std::vector<std::uint8_t> ComposeFloor(const SimsEngine::Formats::DepthFrame& frame,
                                                  const std::vector<SimsEngine::Formats::PaletteColor>& colors, bool road);

    static int ResolveWallTexture(const SimsEngine::Formats::IffFile* wallArtwork, const std::string& gameRoot,
                                  const Base::Dictionary<std::uint16_t, std::string>& lotWallMap,
                                  const Base::Dictionary<int, SimsEngine::World::DynamicMaterialEntry>& dynamicWallEntries,
                                  std::uint16_t pattern, const WallStyleArt& styleArt, int frame, bool down, int zoom,
                                  std::vector<Texture>& textures, FileMap& files, WallTextures& wallTextures,
                                  Base::HashSet<std::string>* missingResources, bool sealTop = false);


    // ---- SceneExporter.LotBuilder.cs: Build ----
    static inline const SimsEngine::Formats::ResourceType FlrmType = SimsEngine::Formats::ResourceType::Parse("FLRm");
    static inline const SimsEngine::Formats::ResourceType WalmType = SimsEngine::Formats::ResourceType::Parse("WALm");
    // What the C# `object Build` returns: null, the written scene path, or the direct animation frame.
    using BuildResult = std::variant<std::monostate, std::string, std::shared_ptr<DirectAnimationFrame>, Base::Json>;
    // The optional trailing parameters of Build, with the C# defaults.
    struct BuildOptions {
        bool ShowLoweredPortals = false;
        float SubTickAlpha = 0.f;
        bool DirectAnimation = false;
        bool HideInteriorPeople = false;
        bool AllowPlumbbob = true;
        std::optional<std::int16_t> AuthoritativeSelectedPersonId;
        bool RaiseHoveredWalls = false;
        std::shared_ptr<SimsNative::Plugins::IPluginObjectSpriteModifier> SpriteModifier;
        int CachedSpriteVariant = 0;
        std::optional<int> StoriesOverride;
        bool LotThumbnail = false;
        bool ExternalSeasonsPresented = false;
        bool IncludeVoxelMap = true;
        bool CutawayDeltaOnly = false;
    };
    static BuildResult Build(const std::shared_ptr<const SimsEngine::Formats::IffFile>& lotShared,
                             SimsEngine::Simulation::SimulationWorld& world, const SimsEngine::Content::ObjectRegistry& registry,
                             const std::string& gameRoot, const std::string& directory, std::int16_t house, std::int64_t revision,
                             int viewLevel, std::string wallMode, int cameraOrientation,
                             std::optional<std::pair<int, int>> cutawayTile, bool roofsVisible, AnimationState* retain, bool animating,
                             std::int64_t sequence, std::int64_t updates, const std::vector<std::uint16_t>* cutawayRooms,
                             std::optional<std::pair<int, int>> cutawaySim, int cutawayZoom, const BuildOptions& options);

    // The thin wrappers of SceneExporter.CutawayAndAnimation.cs; the options carry the C# defaults for what they leave out.
    // Export: the written scene path (state may be null).
    static std::string Export(const std::shared_ptr<const SimsEngine::Formats::IffFile>& lotShared, SimsEngine::Simulation::SimulationWorld& world,
                              const SimsEngine::Content::ObjectRegistry& registry, const std::string& gameRoot, const std::string& directory,
                              std::int16_t house, std::int64_t revision, int viewLevel, std::string wallMode, int cameraOrientation,
                              std::optional<std::pair<int, int>> cutawayTile, bool roofsVisible, AnimationState* state,
                              const std::vector<std::uint16_t>* cutawayRooms, std::optional<std::pair<int, int>> cutawaySim, int cutawayZoom,
                              std::int64_t updates, const BuildOptions& options);
    // Animation: the AnimatedJsonPayload as JSON, or null (monostate) when the state does not match the revision.
    static BuildResult Animation(const std::shared_ptr<const SimsEngine::Formats::IffFile>& lotShared, SimsEngine::Simulation::SimulationWorld& world,
                                 const SimsEngine::Content::ObjectRegistry& registry, const std::string& gameRoot, const std::string& directory,
                                 std::int16_t house, std::int64_t revision, AnimationState& state, std::int64_t sequence, std::int64_t updates,
                                 int viewLevel, std::string wallMode, int cameraOrientation, std::optional<std::pair<int, int>> cutawayTile,
                                 bool roofsVisible, const std::vector<std::uint16_t>* cutawayRooms, std::optional<std::pair<int, int>> cutawaySim,
                                 int cutawayZoom, const BuildOptions& options);
    static std::shared_ptr<DirectAnimationFrame> AnimationDirect(
        const std::shared_ptr<const SimsEngine::Formats::IffFile>& lotShared, SimsEngine::Simulation::SimulationWorld& world,
        const SimsEngine::Content::ObjectRegistry& registry, const std::string& gameRoot, const std::string& directory, std::int16_t house,
        std::int64_t revision, AnimationState& state, std::int64_t sequence, std::int64_t updates, int viewLevel, std::string wallMode,
        int cameraOrientation, std::optional<std::pair<int, int>> cutawayTile, bool roofsVisible, const std::vector<std::uint16_t>* cutawayRooms,
        std::optional<std::pair<int, int>> cutawaySim, int cutawayZoom, const BuildOptions& options);
    static std::optional<std::string> CutawayDelta(
        const std::shared_ptr<const SimsEngine::Formats::IffFile>& lotShared, SimsEngine::Simulation::SimulationWorld& world,
        const SimsEngine::Content::ObjectRegistry& registry, const std::string& gameRoot, const std::string& directory, std::int16_t house,
        std::int64_t revision, AnimationState& state, int viewLevel, std::string wallMode, int cameraOrientation,
        std::optional<std::pair<int, int>> cutawayTile, const std::vector<std::uint16_t>* cutawayRooms, std::optional<std::pair<int, int>> cutawaySim,
        int cutawayZoom, std::int64_t updates, const BuildOptions& options);

    // BuiltStories of the lot and the world's objects.
    static int Stories(const SimsEngine::Formats::IffFile& lot, const SimsEngine::Simulation::SimulationWorld* world = nullptr);
};

}  // namespace SimsSimulation
