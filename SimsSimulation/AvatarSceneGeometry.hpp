#pragma once

// AvatarSceneGeometry.cs: poses the Sims' meshes and projects them into scene parts. One instance per object
// registry. Written in slices (see docs/PROGRESS.md); the declarations of a slice are added with its code.
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "Base/Collections.hpp"
#include "Base/Memory.hpp"
#include "Base/Numerics.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Character/Pose.hpp"
#include "SimsEngine/Content/CharacterSearchPath.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/AnimationCurves.hpp"
#include "SimsEngine/Formats/CharacterData.hpp"
#include "SimsEngine/Formats/MeshFile.hpp"
#include "SimsEngine/Simulation/FanRainwear.hpp"
#include "SimsEngine/Simulation/PersonAgeCategory.hpp"
#include "SimsEngine/Simulation/SimulationCareerHost.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"
#include "SimsSimulation/AvatarAnimations.hpp"
#include "SimsSimulation/LotCamera.hpp"
#include "SimsSimulation/SceneExporter.hpp"

namespace SimsSimulation {

class AvatarSceneGeometry {
public:
    using Vertex = SceneExporter::Vertex;
    using VertexArena = SceneExporter::VertexArena;
    using VertexBuffer = std::shared_ptr<std::vector<Vertex>>;
    using Pair = std::pair<std::string, std::string>;
    struct EffectiveParts {
        Pair Body, LeftHand, RightHand, Head;
    };

    struct Part {
        std::shared_ptr<const Base::Bytes> Texture;
        std::string TextureHash;
        std::string Encoding;
        int Width = 0;
        int Height = 0;
        VertexBuffer Vertices;
        bool IgnoreRoomLighting = false;
    };
    struct CensorBounds {
        float X = 0, Y = 0, Width = 0, Height = 0, Depth = 0;
    };
    struct PosedHeadMesh {
        std::vector<Base::Vector3> Positions;
        std::vector<Base::Vector3> Normals;
        std::vector<Base::Vector2> UVs;
        std::vector<bool> OnHead;
        std::vector<std::tuple<int, int, int>> Faces;
        std::shared_ptr<const Base::Bytes> Texture;
        std::optional<Base::Vector3> HeadPivot;
        float HeadHeight = 0;
        std::optional<Base::Vector3> HeadOrigin;
        float HeadScale = 1;
    };

    // One per registry, kept by it (the C# uses a ConditionalWeakTable) and not to be used after it.
    static std::shared_ptr<AvatarSceneGeometry> For(const std::string& gameRoot, const SimsEngine::Content::ObjectRegistry* registry);
    // Drops the decoded textures, animations and body strings, all read again when wanted.
    void ReleaseCaches() {
        const std::scoped_lock guard(instanceLock_);
        textureCache_ = {};
        animations_ = {};
        bodyStringsCache_.clear();
    }

    bool HasHandPropMesh(std::uint32_t guid);

    // Drops the state kept for a person. The C# table is weak; call this before destroying a temporary person.
    void Forget(SimsEngine::Simulation::XPerson* person) {
        std::scoped_lock guard(instanceLock_);
        personStates_.erase(person);
    }

    // The optional parameters of the C# Build, in their order.
    struct BuildOptions {
        std::vector<PosedHeadMesh>* HeadMeshes = nullptr;
        std::optional<Base::Vector3> AttachmentRoot;
        std::optional<float> InheritedRootDirection;
        int HeadIndicatorKind = 0;
        float SubTickAlpha = 0.f;
        std::int64_t Updates = 0;
        const SimsEngine::Simulation::ISimulationCareerHost* CareerHost = nullptr;
        const std::vector<std::uint32_t>* HeldPropGuids = nullptr;
        bool PoseOnly = false;
        VertexArena* Arena = nullptr;
    };
    std::vector<Part> Build(SimsEngine::Simulation::XPerson* person, int level, int cameraOrientation,
                            const std::function<float(float, float)>& elevation, const LotCamera& camera, const BuildOptions& options);
    std::vector<Part> Build(SimsEngine::Simulation::XPerson* person, int level, int cameraOrientation,
                            const std::function<float(float, float)>& elevation, const LotCamera& camera) {
        return Build(person, level, cameraOrientation, elevation, camera, BuildOptions{});
    }
    std::vector<PosedHeadMesh> BuildHeadMeshes(SimsEngine::Simulation::XPerson* person, int level, int cameraOrientation,
                                               const std::function<float(float, float)>& elevation, const LotCamera& camera);
    EffectiveParts ResolveEffectivePartsForTest(SimsEngine::Simulation::XPerson* person,
                                                const SimsEngine::Simulation::ISimulationCareerHost* careerHost = nullptr);
    std::optional<std::string> ResolveSimCategorySuit(SimsEngine::Simulation::XPerson* person, char categoryPrefix, int bodyStringIndex);
    std::optional<Base::Vector3> HeadPosition(SimsEngine::Simulation::XPerson* person) { return Read(person, &PersonGeometryState::HeadPosition); }
    std::optional<Base::Vector3> HeadAttachmentPosition(SimsEngine::Simulation::XPerson* person) { return Read(person, &PersonGeometryState::HeadAttachmentPosition); }
    std::optional<Base::Vector3> HandPosition(SimsEngine::Simulation::XPerson* person) { return Read(person, &PersonGeometryState::HandPosition); }
    std::optional<Base::Vector3> LeftHandPosition(SimsEngine::Simulation::XPerson* person) { return Read(person, &PersonGeometryState::LeftHandPosition); }
    std::optional<Base::Vector3> PelvisPosition(SimsEngine::Simulation::XPerson* person) { return Read(person, &PersonGeometryState::PelvisPosition); }
    std::optional<Base::Vector3> SlotAttachmentPosition(SimsEngine::Simulation::XPerson* person, int hierarchySlot);
    std::optional<CensorBounds> Censor(SimsEngine::Simulation::XPerson* person);
    std::optional<Base::Vector3> HeadSeekRegistration(SimsEngine::Simulation::XPerson* person) { return Read(person, &PersonGeometryState::HeadSeekRegistration); }
    std::optional<Base::Vector3> HeadFakeRegistration(SimsEngine::Simulation::XPerson* person) { return Read(person, &PersonGeometryState::HeadFakeRegistration); }
    void ClearHeadSeekRegistrations(SimsEngine::Simulation::XPerson* person);
    std::optional<float> RootDirection(SimsEngine::Simulation::XPerson* person);
    Base::Vector3 RootPosition(SimsEngine::Simulation::XPerson* person);
    std::optional<Base::Vector3> ResolveAnchorBoneAvatarPosition(SimsEngine::Simulation::XPerson* person, const std::string& boneName);
    std::optional<std::pair<float, float>> LocomotionStrides(SimsEngine::Simulation::XPerson* person, const std::string& animationName);
    // indicatorKind: 1 = selected (green-to-red by mood), 2 = date (G/B swapped), 3 = celebrity (gold).
    static std::tuple<std::uint8_t, std::uint8_t, std::uint8_t> PlumbobColor(int indicatorKind, int mood);

    // The helper types are public only so that their members can be defined in the .cpp.
    struct TextureSource {
        std::shared_ptr<const Base::Bytes> Bytes;
        std::string Sha1Hex;
        std::string Encoding;
        int Width = 0, Height = 0;
        std::string FileName;
    };
    using TexturePointer = std::shared_ptr<const TextureSource>;
    struct AppearanceSource {
        const SimsEngine::Formats::Appearance* Appearance = nullptr;
        const SimsEngine::Content::CharacterFile* File = nullptr;
        const SimsEngine::Formats::CharacterData* Data = nullptr;
        SimsEngine::Content::CharacterSearchPath::Pointer Path;
    };
    struct AnimationSource {
        const SimsEngine::Formats::Animation* Animation = nullptr;
        SimsEngine::Formats::PackedCurves Curves;  // decoded when sampled
        std::shared_ptr<const SimsEngine::Formats::CharacterData> Owner;  // keeps Animation alive
        AnimationSource(const SimsEngine::Formats::Animation* animation, std::shared_ptr<const SimsEngine::Formats::CharacterData> owner,
                        Base::ReadOnlyMemory data, std::string source)
            : Animation(animation),
              Curves(std::move(data), std::move(source), animation->TranslationCount, animation->RotationCount),
              Owner(std::move(owner)) {}
    };
    struct SkateMesh {
        std::vector<Base::Vector3> Positions;
        std::vector<Base::Vector2> UVs;
        std::vector<Base::Vector3> Normals;
        std::vector<std::tuple<int, int, int>> Corners;  // (Position, UV, Normal)
        TexturePointer Texture;
    };
    struct SkateFrame {
        std::optional<std::vector<float>> Translation;
        std::optional<std::vector<float>> Rotation;
    };
    struct SkateSideFrame {
        std::optional<std::string> SlotJoint;
        std::optional<SkateFrame> Slot;
        std::optional<std::string> FootJoint;
        std::optional<SkateFrame> Foot;
    };
    struct SkateSkeletonFrames {
        std::optional<std::string> Age;
        std::optional<std::map<std::string, std::optional<SkateSideFrame>>> Frames;
    };
    struct SkateAttachmentFrames {
        int SchemaVersion = 0;
        std::optional<std::string> CoordinateSystem;
        std::optional<std::map<std::string, std::optional<SkateSkeletonFrames>>> Skeletons;
    };
    struct HandPropBinding {
        std::string Stem;
        std::string Bone;
        Base::Matrix4x4 AdultMatrix;
        Base::Matrix4x4 ChildMatrix;
    };

    struct SkeletonInfo {
        explicit SkeletonInfo(const SimsEngine::Formats::Skeleton& skeleton);
        const SimsEngine::Formats::Skeleton* Data;
        std::unordered_set<std::string> BoneSet;
        Base::Dictionary<std::string, int, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual> IndexByNameIgnoreCase;
        std::unordered_map<std::string, int> IndexByNameOrdinal;
        std::string Signature;
    };
    struct SkeletonMeshMap {
        std::optional<std::vector<int>> BoneIndices;
        std::optional<std::string> MissingBoneName;
    };
    struct MeshBindingLayout {
        explicit MeshBindingLayout(const SimsEngine::Formats::Mesh& mesh);
        const SkeletonMeshMap& ResolveSkeleton(const SimsEngine::Formats::Mesh& mesh, const SimsEngine::Formats::Skeleton& skeleton,
                                               AvatarSceneGeometry& owner);
        bool HasInvalidBoneIndex = false;
        // Two bytes each: every mesh drawn is kept, and these were 4 MB in a house of three Sims.
        std::vector<std::int16_t> BoneForVertex;
        std::vector<std::int16_t> BlendBoneForVertex;
        std::vector<std::uint16_t> BlendWeightForVertex;  // of 32768
        std::vector<std::uint16_t> BlendVertexForVertex;
        std::vector<bool> IsLeftFootVertex;
        std::vector<bool> IsRightFootVertex;
        std::vector<bool> IsHeadBoneVertex;
        std::vector<std::uint16_t> FlatFaceIndices;
        std::unordered_map<const SimsEngine::Formats::Skeleton*, SkeletonMeshMap> SkeletonMaps;
    };

    struct TickRoot {
        std::int64_t Updates = 0;
        float RootX = 0, RootY = 0, RootDirection = 0;
        int Level = 0, ControlState = 0;
    };
    struct PersonGeometryState {
        std::optional<Base::Vector3> HeadPosition, HeadAttachmentPosition, HandPosition, LeftHandPosition, PelvisPosition;
        std::optional<Base::Vector3> HeadSeekRegistration, HeadFakeRegistration, AvatarRootPosition;
        std::optional<float> AvatarRootDirection;
        std::optional<CensorBounds> Censor;
        TickRoot LastTickRoot;
        TickRoot PrevTickRoot;
    };

private:
    AvatarSceneGeometry(const std::string& gameRoot, const SimsEngine::Content::ObjectRegistry* registry);

    SkeletonInfo& GetSkeletonInfo(const SimsEngine::Formats::Skeleton& skeleton);
    MeshBindingLayout& GetMeshLayout(const SimsEngine::Formats::Mesh& mesh);
    template <typename T>
    std::optional<T> Read(SimsEngine::Simulation::XPerson* person, std::optional<T> PersonGeometryState::*member) {
        const auto* state = TryStateFor(person);
        return state != nullptr ? state->*member : std::nullopt;
    }
    PersonGeometryState& StateFor(SimsEngine::Simulation::XPerson* person) { return personStates_[person]; }
    PersonGeometryState* TryStateFor(SimsEngine::Simulation::XPerson* person);

    // Slice 1: files, textures, plumbob, skates and hand props.
    std::shared_ptr<const AnimationSource> ResolveAnimation(const std::string& name);
    std::optional<std::string> BodyFallback(const std::string& name);
    std::optional<std::string> BodyFallbackByMarker(const std::string& marker);
    std::optional<AppearanceSource> HeadFallback(const std::string& name);
    std::optional<AppearanceSource> HeadFallbackByMarker(const std::string& marker);
    static std::string PersonFallbackMarker(SimsEngine::Simulation::XPerson* person);
    static std::string Category(const std::string& name);
    const SimsEngine::Formats::Mesh& ReadMesh(const SimsEngine::Content::CharacterSearchPath::Pointer& path, const std::string& name);
    std::shared_ptr<const SimsEngine::Formats::Mesh> ReadMeshUncached(const SimsEngine::Content::CharacterSearchPath::Pointer& path,
                                                                      const std::string& name);
    static TexturePointer CreateSolidWhiteTexture();
    TexturePointer ReadTexture(const std::optional<std::string>& name);
    void AddHeadIndicatorPart(SimsEngine::Simulation::XPerson* person, int indicatorKind, const SimsEngine::Character::BonePose& head,
                              const Base::Matrix4x4& facingMatrix, const Base::Matrix4x4& parentRootTransform, const LotCamera& camera,
                              std::vector<Part>& parts, VertexArena* vertexArena, float subTickAlpha = 0.f);
    void AddSkateParts(SimsEngine::Simulation::XPerson* person, std::vector<Part>& parts,
                       const std::map<std::string, std::vector<Base::Vector3>>& footPositions, float tileX, float tileY, float altitude,
                       const LotCamera& camera, VertexArena* vertexArena);
    static Base::Vector3 SourcePositionNative(Base::Vector3 source);
    static Base::Matrix4x4 BoneMatrix(const SimsEngine::Character::BonePose& bone);
    static Base::Matrix4x4 SourceFrameMatrix(const std::optional<SkateFrame>& frame);
    const SkateAttachmentFrames& ReadSkateAttachmentFrames();
    const std::unordered_map<std::uint32_t, HandPropBinding>& ReadHandPropBindings();
    void AddHandPropParts(SimsEngine::Simulation::XPerson* person, const std::vector<std::uint32_t>& heldPropGuids,
                          const SkeletonInfo& skeletonInfo, const std::vector<Base::Matrix4x4>& boneMatrices,
                          const Base::Matrix4x4& facingMatrix, const Base::Matrix4x4& rootTransform, const LotCamera& camera,
                          std::vector<Part>& parts, VertexArena* vertexArena);
    std::shared_ptr<const SkateMesh> ReadSkateMesh(const std::string& stem);
    static SkateMesh ParseSkateObj(const std::string& source, const std::string& stem, TexturePointer texture);
    static const SimsEngine::Content::CharacterFile& Find(const SimsEngine::Content::CharacterSearchPath& path, const std::string& name,
                                                          const std::vector<std::string>& extensions);
    static std::string NormalizeAppearance(const std::string& name);

    // Slice 2: person state accessors, body strings, head seek, poses, anchors and strides.
    std::optional<std::vector<std::string>> ReadBodyStrings(SimsEngine::Simulation::XPerson* person);
    Base::Dictionary<std::string, std::string, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual> BuildTextureStemMap();
    void CacheHeadSeekRegistrations(SimsEngine::Simulation::XPerson* person, const SimsEngine::Character::PoseList& pose,
                                    const SkeletonInfo& skeletonInfo, const std::optional<std::vector<std::string>>& values,
                                    const Base::Matrix4x4& rootTransform);
    SimsEngine::Character::PoseList AnimationPose(SimsEngine::Simulation::XPerson* person, const SimsEngine::Formats::Skeleton& skeleton,
                                                  float subTickAlpha = 0.f);
    std::optional<Base::Vector3> ResolveAnchorBoneAvatarPositionCore(SimsEngine::Simulation::XPerson* person, const std::string& boneName);
    std::optional<std::pair<float, float>> LocomotionStridesCore(SimsEngine::Simulation::XPerson* person, const std::string& animationName);
    const SimsEngine::Formats::Skeleton& SelectSkeleton(const AppearanceSource& body, const std::unordered_set<std::string>& requiredBones,
                                                        SimsEngine::Simulation::XPerson* person);
    EffectiveParts ResolveEffectiveParts(SimsEngine::Simulation::XPerson* person, const std::vector<Pair>& parts,
                                         const SimsEngine::Simulation::ISimulationCareerHost* careerHost = nullptr);
    bool FanSeasonsInstalled();

    // Slice 3: root transform, category suits and special outfit templates.
    struct RootTransform {
        float TileX = 0, TileY = 0, Altitude = 0, RootDirection = 0;
    };
    struct OutfitTemplate {
        std::optional<std::string> BodyMesh, BodyTex, FallbackBodyMesh, FallbackBodyTex, HeadMesh, HeadTex, FallbackHeadMesh, FallbackHeadTex,
            HandTex, FallbackHandTex;
    };
    RootTransform PrepareRootTransform(SimsEngine::Simulation::XPerson* person, int level, const std::function<float(float, float)>& elevation,
                                       const LotCamera& camera, std::vector<PosedHeadMesh>* headMeshes,
                                       const std::optional<Base::Vector3>& attachmentRoot, std::optional<float> inheritedRootDirection,
                                       float subTickAlpha, std::int64_t updates);
    std::optional<std::string> ResolveCategorySuit(const std::optional<std::vector<std::string>>& values, int index, char category, bool female,
                                                   bool child, std::optional<int> fallbackIndex = std::nullopt);
    static bool FitsWearer(const std::string& suit, char category, bool female, bool child);
    static std::optional<OutfitTemplate> ResolveSpecialOutfitTemplate(int currentOutfit);
    static OutfitTemplate RunwayTemplate(const std::string& name);

    // Slice 4 onward declares its members here.

    std::recursive_mutex instanceLock_;
    std::string gameRoot_;
    const SimsEngine::Content::ObjectRegistry* registry_;
    SimsEngine::Content::CharacterSearchPath::Pointer skins_;
    SimsEngine::Content::CharacterSearchPath::Pointer textures_;
    Base::Dictionary<std::string, AppearanceSource, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual> appearances_;
    Base::Dictionary<std::string, std::shared_ptr<const SimsEngine::Formats::Mesh>, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual> meshes_;
    std::map<std::pair<const SimsEngine::Content::CharacterSearchPath*, std::string>, std::shared_ptr<const SimsEngine::Formats::Mesh>> meshesByName_;
    Base::Dictionary<std::string, TexturePointer, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual> textureCache_;
    std::optional<Base::Dictionary<std::string, std::string, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual>> textureStemByLower_;
    std::optional<bool> fanSeasonsInstalled_;
    std::shared_ptr<SimsEngine::Simulation::FanRainwear::Catalog> fanRainwearCatalog_;
    std::map<std::tuple<std::uint8_t, std::uint8_t, std::uint8_t>, std::pair<std::shared_ptr<const Base::Bytes>, std::string>> plumbobTextures_;
    Base::Dictionary<std::string, std::shared_ptr<const SkateMesh>, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual> skateMeshes_;
    std::optional<SkateAttachmentFrames> skateAttachmentFrames_;
    std::optional<std::unordered_map<std::uint32_t, HandPropBinding>> handPropBindings_;
    Base::Dictionary<std::string, std::shared_ptr<const AnimationSource>, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual> animations_;
    AvatarAnimations::IndexPointer sharedIndex_;
    SimsEngine::Content::CharacterSearchPath::Pointer animationPath_;
    std::vector<const SimsEngine::Formats::Skeleton*> skeletons_;
    std::vector<SkeletonInfo*> uniqueSkeletons_;
    std::unordered_map<const SimsEngine::Formats::Skeleton*, std::unique_ptr<SkeletonInfo>> skeletonInfos_;
    std::unordered_map<const SimsEngine::Formats::Mesh*, std::unique_ptr<MeshBindingLayout>> meshLayouts_;
    std::unordered_map<SimsEngine::Simulation::XPerson*, PersonGeometryState> personStates_;
    std::map<std::pair<const SimsEngine::Formats::IffFile*, std::uint16_t>, std::vector<std::string>> bodyStringsCache_;
};

}  // namespace SimsSimulation
