#pragma once

// LotScene.cs: the lot scene model, its validation and loading it from scene.json. The conversion from the
// server's in-memory scene (FromExported and the To* helpers) and MeshVertexPool come with the live lot.
#include <deque>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Base/ChunkedVector.hpp"
#include "Base/CornerList.hpp"
#include "Base/Memory.hpp"
#include "SimsSDL/Core/LotZoom.hpp"
#include "SimsSDL/Core/SceneModels.hpp"

namespace Base {
class Json;
}

namespace SimsSDL {

struct LotScene {
    struct Texture {
        std::string File;
        int Width = 0, Height = 0;
        std::optional<std::string> Encoding;
        bool IsDepth() const { return Encoding == "depth8"; }
        long long ByteSize() const { return static_cast<long long>(Width) * Height * (IsDepth() ? 1 : 4); }
    };

    // X/Y in tile coordinates; Z altitude in medium-zoom pixels.
    struct SoundSource {
        int ObjectID = 0, Level = 0;
        float X = 0, Y = 0, Z = 0;
    };

    struct WallSide {
        std::optional<int> Cut;
        int X = 0, Y = 0, Level = 0, Direction = 0;
        std::optional<int> Edge;
        std::optional<int> Side;

        // ARRY wall edge flag: 1/2/4/8 for cardinal directions 0-3, 0x10/0x20 for diagonals.
        std::optional<int> EdgeBit() const {
            if (Edge && (*Edge == 1 || *Edge == 2 || *Edge == 4 || *Edge == 8 || *Edge == 16 || *Edge == 32)) return Edge;
            if (Direction >= 0 && Direction <= 3) return 1 << Direction;
            return std::nullopt;
        }
    };

    struct WallDepth {
        int X = 0, Y = 0, Level = 0, Configuration = 0;
    };

    struct WallJunction {
        int X = 0, Y = 0, Level = 0, Flags = 0, Frame = 0;
        bool Down = false;
        bool Roofed = false;
    };

    // X/Y/Width/Height in medium-zoom units (near = 2 texels/unit, far = 0.5 texels/unit).
    struct ZoomImage {
        int Texture = 0;
        float X = 0, Y = 0, Width = 0, Height = 0;
        std::optional<int> DepthTexture;
    };

    struct Sprite {
        int Texture = 0;
        float X = 0, Y = 0, Width = 0, Height = 0;
        bool Flip = false;
        std::optional<int> ObjectID;
        std::optional<int> Shadow;             // OBJD field 57: directional floor-shadow type index.
        std::optional<int> ShadowBrightness;   // Signed OBJD field 79: shadow palette brightness adjustment.
        std::optional<ZoomImage> FloorShadow, FloorShadowNear, FloorShadowFar;
        std::optional<int> Layer;
        std::optional<float> Depth;
        std::optional<int> DepthTexture;
        std::optional<float> DepthNear, DepthFar;
        std::optional<WallSide> Wall;
        std::optional<WallJunction> Junction;
        std::optional<WallDepth> ArchitectureDepth;
        std::optional<int> Room, Level;
        std::optional<ZoomImage> Near, Far;
        std::optional<bool> HideAtFarZoom, DynamicShadow;

        const ZoomImage* Image(LotZoom zoom) const {
            const auto asset = AssetZoom(zoom);
            const auto* image = asset == LotZoom::Near ? &Near : asset == LotZoom::Far ? &Far : nullptr;
            return image && *image ? &**image : nullptr;
        }
        const ZoomImage* FloorShadowImage(LotZoom zoom) const {
            const auto asset = AssetZoom(zoom);
            if (asset == LotZoom::Near && FloorShadowNear) return &*FloorShadowNear;
            if (asset == LotZoom::Far && FloorShadowFar) return &*FloorShadowFar;
            return FloorShadow ? &*FloorShadow : nullptr;
        }
    };

    struct MeshVertex {
        float X = 0, Y = 0, Z = 0, U = 0, V = 0, NX = 0, NY = 0, NZ = 0;
    };

    struct WaterSurface {
        int Adjacency = 0;
        std::uint16_t Sprite = 0;
        std::vector<std::uint16_t> Corners;
        void Validate(std::uint16_t pattern) const;
    };

    struct FloorSurface {
        int X = 0, Y = 0;
        std::uint16_t Pattern = 0;
        int Half = 0;
        std::optional<WaterSurface> Water;
        std::optional<int> Level;
    };

    struct RoofSurface {
        std::optional<std::string> Part;
        std::uint32_t Style = 0;
        float Pitch = 0;
        std::string File;
    };

    struct Mesh {
        std::optional<int> Room;
        std::optional<int> Shadow;
        std::optional<int> ShadowBrightness;
        std::optional<ZoomImage> FloorShadow, FloorShadowNear, FloorShadowFar;
        std::optional<RoofSurface> Roof;
        std::optional<FloorSurface> Floor;
        std::optional<int> Level, Layer;
        std::optional<bool> Unlit;
        int Texture = 0, ObjectID = 0;
        float Depth = 0;
        std::vector<MeshVertex> Vertices;
        std::optional<int> NearTexture, FarTexture;
        std::optional<std::vector<float>> Tint;
        std::optional<bool> Indicator, Raised;
        std::optional<std::vector<int>> FoundationSide, FoundationTop;

        // UV coordinates span one tile at every zoom.
        int TextureFor(LotZoom zoom) const {
            const auto asset = AssetZoom(zoom);
            if (asset == LotZoom::Near) return NearTexture.value_or(Texture);
            if (asset == LotZoom::Far) return FarTexture.value_or(Texture);
            return Texture;
        }
        const ZoomImage* FloorShadowImage(LotZoom zoom) const {
            const auto asset = AssetZoom(zoom);
            if (asset == LotZoom::Near && FloorShadowNear) return &*FloorShadowNear;
            if (asset == LotZoom::Far && FloorShadowFar) return &*FloorShadowFar;
            return FloorShadow ? &*FloorShadow : nullptr;
        }
    };

    struct TerrainVertex {
        float X = 0, Y = 0;
        std::uint8_t R = 0, G = 0, B = 0;
        // Darkest grass palette shade (DR/DG/DB) and wear state (Grass: 0 = green, 255 = brown).
        std::optional<std::uint8_t> DR, DG, DB, Grass;
        bool operator==(const TerrainVertex&) const = default;
    };

    // Six corners a tile, each grid point kept once. In pieces: one array for a whole lot is larger than a fragmented
    // 32 MB heap can give.
    using TerrainList = ::Base::CornerList<TerrainVertex>;

    struct SceneryType {
        std::uint32_t Guid = 0;
        std::string Name;
    };

    // RGBA8 GPU texture: R=story coverage bitmask, G/B=hi/lo biased terrain altitude (1/256 tile), A=validity.
    struct OverheadMapData {
        int Width = 0, Height = 0, SamplesPerTile = 0;
        Base::Bytes Pixels;
    };

    struct CensorRect {
        float X = 0, Y = 0, Width = 0, Height = 0, Depth = 0;
    };

    struct ValidatedState {
        int Textures = 0, Sprites = 0, Meshes = 0;
        bool Architecture = false;
    };

    std::optional<OverheadMapData> OverheadMap, VoxelMap;
    std::optional<std::vector<CensorRect>> CensorRects;
    std::optional<std::vector<OverheadFeedbackDescriptor>> OverheadFeedback;
    std::optional<std::vector<SkillMeterDescriptor>> SkillMeters;
    std::optional<std::vector<int>> NonInteractiveObjectIds;
    int SchemaVersion = 0;
    std::optional<SceneLighting> Lighting;
    std::optional<std::string> WallMode;
    std::optional<int> CameraOrientation;
    int House = 0;
    float Width = 0, Height = 0;
    std::optional<int> LotWidth, LotHeight;
    std::optional<std::vector<std::uint8_t>> FloorDiagonals;
    // Two entries per tile at the viewed story: halves 1/3 then 2/4 of a diagonal tile, the same value twice elsewhere.
    std::optional<std::vector<int>> FloorRooms;
    // Height of each FloorRooms entry above its ConstructionVertices.
    std::optional<std::vector<float>> FloorLifts;
    std::optional<bool> RoofsVisible;
    std::optional<std::vector<std::uint8_t>> RoofStories;
    std::optional<int> ViewLevel;
    // Projection origin offset subtracted from scene coordinates (used to align SoundSource positions).
    std::optional<float> OriginX, OriginY;
    std::optional<std::vector<SoundSource>> SoundSources;
    std::optional<int> Stories;
    std::optional<TerrainList> PlacementVertices;
    std::optional<std::vector<float>> OverhangLift;
    std::vector<Texture> Textures;
    // In pieces: see Base/ChunkedVector.hpp.
    using SpriteList = Base::ChunkedVector<Sprite>;
    SpriteList Sprites;
    // The ground as drawn. FromExported leaves it out and it is worked out from PlacementVertices a vertex at a time
    // (HasTerrain, TerrainCount, TerrainAt): a second array of them was large and made again with every scene.
    std::optional<TerrainList> TerrainVertices;
    // How far PlacementVertices lie above the ground: a lift, and more for tiles under an overhang. Set by FromExported.
    std::optional<float> PlacementLift;
    std::vector<float> PlacementOverhang;
    bool HasTerrain() const { return TerrainVertices || (PlacementLift && PlacementVertices); }
    std::size_t TerrainCount() const {
        if (TerrainVertices) return TerrainVertices->size();
        return PlacementLift && PlacementVertices ? PlacementVertices->size() : 0;
    }
    TerrainVertex TerrainAt(std::size_t index) const;
    void RestoreTerrain();  // fills in TerrainVertices, for comparing with a scene read from JSON
    std::optional<std::vector<bool>> TerrainEditable;
    std::optional<std::vector<std::vector<Sprite>>> Scenery;
    std::optional<std::vector<SceneryType>> SceneryTypes;
    std::optional<std::vector<std::int16_t>> TerrainHeights;
    // A deque: a lot's meshes are over 200 KB in one piece as an array, which the PS2's heap may not have.
    using MeshList = std::deque<Mesh>;
    std::optional<MeshList> Meshes;
    std::vector<std::string> Limitations;
    bool LotThumbnail = false;
    std::optional<float> ThumbnailFootprintMinX, ThumbnailFootprintMaxX, ThumbnailFootprintMaxY;

    static constexpr int MaxSupportedStories = 16;
    static constexpr int BasementLevel = MaxSupportedStories;
    static bool IsBasement(int level) { return level == BasementLevel; }
    static int Elevation(int level) { return level == BasementLevel ? -1 : level - 1; }
    bool ViewingBasement() const { return SelectedLevel() == BasementLevel; }
    bool Buried(int level) const { return level == BasementLevel && SelectedLevel() != BasementLevel; }
    int SelectedLevel() const { return ViewLevel.value_or(1); }
    LotCamera Camera() const {
        return CameraOrientation && *CameraOrientation >= 0 && *CameraOrientation <= 3
                   ? static_cast<LotCamera>(*CameraOrientation)
                   : LotCamera::TopLeft;
    }
    const TerrainList* ConstructionVertices() const {
        if (PlacementVertices) return &*PlacementVertices;
        return TerrainVertices ? &*TerrainVertices : nullptr;
    }
    float FloorLift(int x, int y, int half) const {
        return FloorLifts ? FloorLifts->at(FloorSlot(x, y, half)) : 0.0f;
    }
    std::optional<int> FloorRoom(int x, int y, int half) const;
    bool TakesFloor(int x, int y, int half) const;

    static LotScene FromJson(std::string_view utf8Json);
    // The same for a scene that is a member of a larger message.
    static LotScene FromElement(const Base::Json& json);
    static std::pair<LotScene, std::string> LoadMetadataWithRoot(const std::string& path);
    static std::pair<LotScene, std::vector<Base::Bytes>> Load(const std::string& path);
    static std::vector<Base::Bytes> ReadPixels(const std::vector<Texture>& textures, const std::string& rootDirectory);
    static std::vector<Base::Bytes> ReadPixelsFromResolvedRoot(const std::vector<Texture>& textures,
                                                               const std::string& resolvedRoot,
                                                           std::vector<Base::Bytes>* palettes = nullptr);
    static Base::Bytes DecodeTextureBytes(const Texture& texture, Base::Bytes data);
    // A "gsi" texture's bytes, shared with the session that holds them; null for any other kind.
    static std::shared_ptr<const Base::Bytes> NativeTexture(const Texture& texture, const std::string& resolvedRoot);

    void Validate() const { Validate(ValidatedState{}); }
    void ValidateWallSurface() const;
    void Validate(const ValidatedState& validated, bool wallSurface = false, bool allowSpriteOverhang = false) const;

    static std::string ResourceKey(const std::string& path);
    static std::string ResolveRealPath(const std::string& path);

private:
    std::size_t FloorSlot(int x, int y, int half) const {
        return static_cast<std::size_t>((y * LotWidth.value_or(0) + x) * 2 + (half == 2 || half == 4 ? 1 : 0));
    }
};

}  // namespace SimsSDL
