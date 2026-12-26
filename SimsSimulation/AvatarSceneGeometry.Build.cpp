// AvatarSceneGeometry.cs, slice 5: Build, which poses and projects every mesh a Sim wears.
#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_set>

#include "Base/Exceptions.hpp"
#include "Base/Number.hpp"
#include "SimsEngine/Character/AvatarDirection.hpp"
#include "SimsEngine/Simulation/InteractionLifecycle.hpp"
#include "SimsSimulation/AvatarCoordinates.hpp"
#include "SimsSimulation/AvatarSceneGeometry.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Content;
using namespace SimsEngine::Formats;
using namespace SimsEngine::Simulation;
using SimsEngine::Character::AvatarDirection;
using SimsEngine::Character::BonePose;
using SimsEngine::Character::Pose;
using SimsEngine::Character::PoseBuffer;
using SimsEngine::Character::PoseList;
using Base::Matrix4x4;
using Base::Vector2;
using Base::Vector3;

namespace {

bool IsBlank(const std::string& text) { return Base::Trim(text).empty(); }
bool ContainsIgnoreCase(const std::string& text, const std::string& part) {
    return Base::ToUpperInvariant(text).find(Base::ToUpperInvariant(part)) != std::string::npos;
}
bool StartsWithIgnoreCase(const std::string& text, std::string_view prefix) {
    return text.size() >= prefix.size() && Base::EqualsOrdinalIgnoreCase(std::string_view(text).substr(0, prefix.size()), prefix);
}
bool EndsWithIgnoreCase(const std::string& text, std::string_view suffix) {
    return text.size() >= suffix.size() && Base::EqualsOrdinalIgnoreCase(std::string_view(text).substr(text.size() - suffix.size()), suffix);
}

PoseBuffer PoseScratch(int count) {
    static thread_local std::map<int, PoseBuffer> scratch;
    auto& pose = scratch[count];
    if (!pose) pose = std::make_shared<std::vector<BonePose>>(static_cast<std::size_t>(count));
    return pose;
}

}  // namespace

std::vector<AvatarSceneGeometry::PosedHeadMesh> AvatarSceneGeometry::BuildHeadMeshes(XPerson* person, int level, int cameraOrientation,
                                                                                    const std::function<float(float, float)>& elevation,
                                                                                    const LotCamera& camera) {
    PersonGeometryState& state = StateFor(person);
    const auto head = state.HeadPosition;
    const auto headAttachment = state.HeadAttachmentPosition;
    const auto hand = state.HandPosition;
    const auto leftHand = state.LeftHandPosition;
    const auto pelvis = state.PelvisPosition;
    const auto root = state.AvatarRootPosition;
    const auto direction = state.AvatarRootDirection;
    const auto headSeek = state.HeadSeekRegistration;
    const auto headFake = state.HeadFakeRegistration;
    const auto hadHeadSeekRegistrationsAvailable = person->AnimatorHeadSeekRegistrationsAvailable;
    // The C# finally block.
    struct Restore {
        PersonGeometryState& State;
        XPerson* Person;
        std::optional<Vector3> Head, HeadAttachment, Hand, LeftHand, Pelvis, Root, HeadSeek, HeadFake;
        std::optional<float> Direction;
        std::optional<bool> HadAvailable;
        ~Restore() {
            State.HeadPosition = Head;
            State.HeadAttachmentPosition = HeadAttachment;
            State.HandPosition = Hand;
            State.LeftHandPosition = LeftHand;
            State.PelvisPosition = Pelvis;
            State.AvatarRootPosition = Root;
            State.AvatarRootDirection = Direction;
            State.HeadSeekRegistration = HeadSeek;
            State.HeadFakeRegistration = HeadFake;
            Person->AnimatorHeadSeekRegistrationsAvailable = HadAvailable;
        }
    } restore{state, person, head, headAttachment, hand, leftHand, pelvis, root, headSeek, headFake, direction, hadHeadSeekRegistrationsAvailable};
    std::vector<PosedHeadMesh> meshes;
    BuildOptions options;
    options.HeadMeshes = &meshes;
    Build(person, level, cameraOrientation, elevation, camera, options);
    return meshes;
}

std::vector<AvatarSceneGeometry::Part> AvatarSceneGeometry::Build(XPerson* person, int level, int cameraOrientation,
                                                                  const std::function<float(float, float)>& elevation, const LotCamera& camera,
                                                                  const BuildOptions& options) {
    (void)cameraOrientation;
    std::vector<PosedHeadMesh>* headMeshes = options.HeadMeshes;
    const auto prepareRoot = [&] {
        return PrepareRootTransform(person, level, elevation, camera, headMeshes, options.AttachmentRoot, options.InheritedRootDirection,
                                    options.SubTickAlpha, options.Updates);
    };
    const std::optional<PersonCharacter>& characterSource = person->PresentationCharacter ? person->PresentationCharacter : person->SavedCharacter;
    if (!characterSource) {
        prepareRoot();
        if (headMeshes == nullptr)
            if (auto* state = TryStateFor(person)) state->Censor.reset();
        return {};
    }
    const PersonCharacter& character = *characterSource;
    std::vector<Pair> effectiveParts = character.Parts;
    while (effectiveParts.size() < 5) effectiveParts.emplace_back("NONE", "");

    const EffectiveParts resolvedParts = ResolveEffectiveParts(person, effectiveParts, options.CareerHost);
    const Pair& headPair = resolvedParts.Head;
    struct Selected {
        std::string Name;
        std::optional<std::string> Texture;
        std::optional<std::string> TextureFilter;
        std::string SavedName;
        int Role = 0;
    };
    std::vector<Selected> selected;
    constexpr int RoleBody = 0, RoleHand = 1, RoleHead = 2, RoleExtra = 3;
    const auto addPair = [&](const Pair& pair, int role) {
        const std::string name(Base::Trim(pair.first));
        if (name.empty() || Base::EqualsOrdinalIgnoreCase(name, "NONE")) return;
        std::string rawTex = pair.second;
        const auto semicolon = rawTex.find(';');
        if (semicolon != std::string::npos) rawTex.resize(semicolon);
        const auto equals = rawTex.find('=');
        std::optional<std::string> filter;
        if (equals != std::string::npos) filter = std::string(Base::Trim(std::string_view(rawTex).substr(0, equals)));
        if (filter && filter->empty()) filter.reset();
        std::optional<std::string> texture;
        if (equals != std::string::npos) texture = std::string(Base::Trim(std::string_view(rawTex).substr(equals + 1)));
        else if (!rawTex.empty()) texture = std::string(Base::Trim(rawTex));
        if (texture && texture->empty()) texture.reset();
        selected.push_back({EndsWithIgnoreCase(name, ".apr") ? name.substr(0, name.size() - 4) : name, texture, filter, name, role});
    };
    addPair(resolvedParts.Body, RoleBody);
    addPair(resolvedParts.LeftHand, RoleHand);
    addPair(resolvedParts.RightHand, RoleHand);
    addPair(resolvedParts.Head, RoleHead);
    std::size_t extraPartStart = selected.size();
    Base::HashSet<std::string, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual> seenExtraParts;
    std::vector<Pair> extraParts = character.ExtraParts;
    extraParts.insert(extraParts.end(), person->TransientExtraParts.begin(), person->TransientExtraParts.end());
    for (const auto& extraPart : extraParts) {
        const std::string normalizedExtra = NormalizeAppearance(std::string(Base::Trim(extraPart.first)));
        if (!normalizedExtra.empty() && !Base::EqualsOrdinalIgnoreCase(normalizedExtra, "NONE") && seenExtraParts.Add(normalizedExtra))
            addPair(extraPart, RoleExtra);
    }
    if (extraPartStart == 0 && appearances_.Count() > 0) {
        const std::string fallbackMarker = PersonFallbackMarker(person);
        if (const auto fallbackBody = BodyFallbackByMarker(fallbackMarker)) {
            selected.insert(selected.begin() + static_cast<std::ptrdiff_t>(extraPartStart++), Selected{*fallbackBody, std::nullopt, std::nullopt, *fallbackBody, RoleBody});
        }
        if (const auto fallbackHead = HeadFallbackByMarker(fallbackMarker)) {
            const std::string name = fallbackHead->Appearance->Name;
            selected.insert(selected.begin() + static_cast<std::ptrdiff_t>(extraPartStart++), Selected{name, std::nullopt, std::nullopt, name, RoleHead});
        }
    }
    if (selected.empty()) {
        prepareRoot();
        if (headMeshes == nullptr)
            if (auto* state = TryStateFor(person)) state->Censor.reset();
        return {};
    }

    struct ResolvedBinding {
        const Binding* Bind;
        const SimsEngine::Formats::Mesh* MeshPtr;
        TexturePointer Texture;
    };
    struct Resolved {
        std::string Name;
        AppearanceSource Source;
        std::vector<ResolvedBinding> Bindings;
        bool IsExtraPart;
    };
    std::vector<Resolved> resolved;
    bool bodySuppliesHead = false;
    static const TexturePointer fallbackWhiteTexture = CreateSolidWhiteTexture();
    for (std::size_t selectedIndex = 0; selectedIndex < selected.size(); selectedIndex++) {
        const bool isExtraPart = selectedIndex >= extraPartStart;
        const Selected& item = selected[selectedIndex];
        const std::string normalizedName = NormalizeAppearance(item.Name);
        std::optional<AppearanceSource> source;
        if (const auto* found = appearances_.Find(normalizedName)) source = *found;
        const auto lookup = [&](const std::string& name) -> std::optional<AppearanceSource> {
            const auto* found = appearances_.Find(name);
            return found != nullptr ? std::optional<AppearanceSource>(*found) : std::nullopt;
        };
        if (!source) {
            if (StartsWithIgnoreCase(normalizedName, "accessory-")) source = lookup(normalizedName.substr(std::string("accessory-").size()));
            else if (StartsWithIgnoreCase(normalizedName, "suit-")) source = lookup(normalizedName.substr(std::string("suit-").size()));
            // Normalizes a typo in the chemistry set expansion pack string table where the suit name
            // mismatches its registered character definition.
            if (!source && (Base::EqualsOrdinalIgnoreCase(normalizedName, "suit-chemset-heed-stars104") ||
                            Base::EqualsOrdinalIgnoreCase(normalizedName, "chemset-heed-stars104")))
                source = lookup("suit-chemsuit-heed-stars104");
        }
        if (!source && (item.Role == RoleBody || StartsWithIgnoreCase(normalizedName, "b"))) {
            const auto fallback = BodyFallbackByMarker(PersonFallbackMarker(person));
            source = fallback ? lookup(*fallback) : std::nullopt;
        }
        if (!source && item.Role == RoleHead && bodySuppliesHead) continue;
        if (!source && (item.Role == RoleHead || StartsWithIgnoreCase(normalizedName, "c"))) {
            source = HeadFallback(normalizedName);
            if (!source) source = HeadFallbackByMarker(PersonFallbackMarker(person));
        }
        if (item.Role == RoleBody && source &&
            std::ranges::any_of(source->Appearance->Bindings, [](const Binding& binding) { return Base::EqualsOrdinalIgnoreCase(binding.Bone, "HEAD"); }))
            bodySuppliesHead = true;
        if (!source) continue;
        std::vector<ResolvedBinding> bindings;
        bindings.reserve(source->Appearance->Bindings.size());
        for (const auto& binding : source->Appearance->Bindings) {
            const Mesh* mesh;
            try {
                mesh = &ReadMesh(source->Path, binding.Mesh);
            } catch (const Base::InvalidDataException&) {
                if (isExtraPart) continue;
                throw;
            }
            const bool useOverride = item.Texture && (!item.TextureFilter || ContainsIgnoreCase(binding.Mesh, *item.TextureFilter));
            const std::string requestedTexture = useOverride ? *item.Texture : mesh->Texture;
            TexturePointer texture;
            try {
                texture = ReadTexture(requestedTexture);
            } catch (const Base::InvalidDataException&) {
                if (useOverride) {
                    try {
                        texture = ReadTexture(mesh->Texture);
                    } catch (const Base::InvalidDataException&) {
                        if (!isExtraPart) throw;
                        texture = fallbackWhiteTexture;
                    }
                } else if (isExtraPart) {
                    texture = fallbackWhiteTexture;
                } else {
                    throw;
                }
            }
            bindings.push_back({&binding, mesh, texture});
        }
        if (bindings.empty()) continue;
        resolved.push_back({item.Name, *source, std::move(bindings), isExtraPart});
    }

    if (resolved.empty()) {
        prepareRoot();
        if (headMeshes == nullptr)
            if (auto* state = TryStateFor(person)) state->Censor.reset();
        return {};
    }

    static thread_local std::unordered_set<std::string> coreRequiredBones, allRequiredBones;
    coreRequiredBones.clear();
    allRequiredBones.clear();
    std::optional<AppearanceSource> bodySource;
    const std::string primaryBodyName = selected[0].Name;
    for (const auto& entry : resolved) {
        if (!bodySource && Base::EqualsOrdinalIgnoreCase(entry.Name, primaryBodyName)) bodySource = entry.Source;
        for (const auto& binding : entry.Bindings)
            for (const std::string& boneName : binding.MeshPtr->Bones) {
                allRequiredBones.insert(boneName);
                if (!entry.IsExtraPart) coreRequiredBones.insert(boneName);
            }
    }
    if (!bodySource) bodySource = resolved[0].Source;
    const Skeleton* skeletonPtr;
    try {
        skeletonPtr = &SelectSkeleton(*bodySource, allRequiredBones, person);
    } catch (const Base::InvalidDataException&) {
        if (!(allRequiredBones.size() > coreRequiredBones.size())) throw;
        skeletonPtr = &SelectSkeleton(*bodySource, coreRequiredBones, person);
    }
    const Skeleton& skeleton = *skeletonPtr;
    const SkeletonInfo& skeletonInfo = GetSkeletonInfo(skeleton);
    const PoseList pose = headMeshes == nullptr
                              ? Pose::ApplyHeadAdjustment(skeleton, AnimationPose(person, skeleton, options.SubTickAlpha), person->AnimatorHeadAdjustment,
                                                          PoseScratch(static_cast<int>(skeleton.Bones.size())))
                              : Pose::BindPose(skeleton);
    static thread_local std::vector<Matrix4x4> boneMatrices;
    if (boneMatrices.size() < pose->size()) boneMatrices.assign(std::max<std::size_t>(pose->size(), 64), Matrix4x4{});
    for (std::size_t b = 0; b < pose->size(); b++) {
        const BonePose& bone = (*pose)[b];
        Matrix4x4 matrix = Matrix4x4::CreateFromQuaternion(Pose::BoneMatrixRotation(bone.WorldRotation));
        matrix.M41 = bone.WorldTranslation.X;
        matrix.M42 = bone.WorldTranslation.Y;
        matrix.M43 = bone.WorldTranslation.Z;
        boneMatrices[b] = matrix;
    }

    const RootTransform root = prepareRoot();
    const float tileX = root.TileX, tileY = root.TileY, altitude = root.Altitude, rootDirection = root.RootDirection;
    const float facing = AvatarDirection::LotFacingAngle(rootDirection);
    const Matrix4x4 facingMatrix = headMeshes == nullptr ? Matrix4x4::CreateRotationY(facing) : Matrix4x4::Identity();
    const std::string headName = NormalizeAppearance(std::string(Base::Trim(headPair.first)));
    const Resolved* headResolved = nullptr;
    if (!headName.empty() && !Base::EqualsOrdinalIgnoreCase(headName, "NONE")) {
        for (const auto& item : resolved)
            if (Base::EqualsOrdinalIgnoreCase(item.Name, headName)) {
                headResolved = &item;
                break;
            }
    }
    // Filter to HEAD-bone bindings across suits to drop quadruped body parts while keeping head accessories.
    std::optional<std::vector<ResolvedBinding>> headBindingsList;
    if (headMeshes != nullptr) {
        headBindingsList.emplace();
        for (const auto& item : resolved)
            for (const auto& binding : item.Bindings)
                if (Base::EqualsOrdinalIgnoreCase(binding.Bind->Bone, "HEAD")) headBindingsList->push_back(binding);
    }
    if (headBindingsList && headBindingsList->empty()) headBindingsList = headResolved != nullptr ? headResolved->Bindings : resolved.back().Bindings;
    std::optional<std::unordered_set<const Mesh*>> headBindings;
    if (headBindingsList) {
        headBindings.emplace();
        for (const auto& item : *headBindingsList) headBindings->insert(item.MeshPtr);
    }
    std::optional<std::unordered_set<const Mesh*>> skullMeshes;
    if (headBindingsList) {
        skullMeshes.emplace();
        for (const auto& item : *headBindingsList)
            if (ContainsIgnoreCase(item.Bind->Mesh, "HEAD-HEAD")) skullMeshes->insert(item.MeshPtr);
    }
    if (skullMeshes && skullMeshes->empty()) {
        for (const auto& item : *headBindingsList)
            if (!ContainsIgnoreCase(item.Bind->Mesh, "-HAIR") && !ContainsIgnoreCase(item.Bind->Mesh, "-HAT") &&
                !ContainsIgnoreCase(item.Bind->Mesh, "-ACC") && !ContainsIgnoreCase(item.Bind->Mesh, "-SPECS"))
                skullMeshes->insert(item.MeshPtr);
    }
    if (skullMeshes && skullMeshes->empty()) skullMeshes = headBindings;
    const float scale = person->AnimatorBodyScale;
    const Matrix4x4 rootTransform = (facingMatrix * Matrix4x4::CreateScale(scale / 3.f)) *
                                    Matrix4x4::CreateTranslation(AvatarCoordinates::RootTranslation(tileX, tileY, altitude));
    const auto bodyStrings = ReadBodyStrings(person);
    CacheHeadSeekRegistrations(person, pose, skeletonInfo, bodyStrings, rootTransform);
    const auto findBoneIgnoreCase = [&](const std::string& name) -> const BonePose* {
        const int* idx = skeletonInfo.IndexByNameIgnoreCase.Find(name);
        return idx != nullptr ? &(*pose)[static_cast<std::size_t>(*idx)] : nullptr;
    };
    const int* foundHeadIdx = skeletonInfo.IndexByNameIgnoreCase.Find("HEAD");
    const int headIndex = foundHeadIdx != nullptr ? *foundHeadIdx : -1;
    const BonePose* head = headIndex >= 0 ? &(*pose)[static_cast<std::size_t>(headIndex)] : nullptr;
    std::optional<Vector3> headOrigin;
    std::optional<Vector3> pieHeadPivot;
    const float pieHeadHeight = 0.24f * scale;
    if (head != nullptr) {
        const BonePose& headBone = *head;
        if (headMeshes != nullptr) {
            // Override bind-pose neck tilt (e.g. quadrupeds) to upright camera-facing pose with 10-degree isometric pitch.
            constexpr float pi = std::numbers::pi_v<float>;
            Matrix4x4 uprightHead = Matrix4x4::CreateRotationZ(pi * 0.5f) * Matrix4x4::CreateRotationX(10.f * pi / 180.f);
            uprightHead.M41 = headBone.WorldTranslation.X;
            uprightHead.M42 = headBone.WorldTranslation.Y;
            uprightHead.M43 = headBone.WorldTranslation.Z;
            boneMatrices[static_cast<std::size_t>(headIndex)] = uprightHead;
        }
        PersonGeometryState& personState = StateFor(person);
        const Vector3 headRoot = Base::Transform(headBone.WorldTranslation, rootTransform);
        personState.HeadPosition = AvatarCoordinates::ToLot(headRoot);
        headOrigin = headRoot;
        pieHeadPivot = headRoot + Vector3{0.f, 0.105f * scale, 0.f};
    }
    PersonGeometryState& activePersonState = StateFor(person);
    const std::string headAttachmentBoneName = bodyStrings && bodyStrings->size() > 3 && !IsBlank((*bodyStrings)[3]) ? (*bodyStrings)[3] : "HEAD";
    const std::string headAttachmentSuffix = bodyStrings && bodyStrings->size() > 4 && !IsBlank((*bodyStrings)[4]) ? (*bodyStrings)[4] : "Top";
    const BonePose* headAttachmentBone = findBoneIgnoreCase(headAttachmentBoneName);
    if (headAttachmentBone == nullptr) headAttachmentBone = head;
    if (headAttachmentBone != nullptr) {
        const Vector3 headAttachmentRoot = Base::Transform(Pose::RegistrationTranslation(*headAttachmentBone, headAttachmentSuffix), rootTransform);
        activePersonState.HeadAttachmentPosition = AvatarCoordinates::ToLot(headAttachmentRoot);
    }
    const std::string handBoneName = bodyStrings && bodyStrings->size() > 5 && !IsBlank((*bodyStrings)[5]) ? (*bodyStrings)[5] : "R_HAND";
    const std::string handSuffix = bodyStrings && bodyStrings->size() > 6 && !IsBlank((*bodyStrings)[6]) ? (*bodyStrings)[6] : "Palm";
    const BonePose* hand = findBoneIgnoreCase(handBoneName);
    if (hand == nullptr) hand = findBoneIgnoreCase("R_HAND");
    if (hand != nullptr) {
        const Vector3 handRoot = Base::Transform(Pose::RegistrationTranslation(*hand, handSuffix), rootTransform);
        activePersonState.HandPosition = AvatarCoordinates::ToLot(handRoot);
    }
    const BonePose* leftHand = findBoneIgnoreCase("L_HAND");
    if (leftHand != nullptr) {
        const Vector3 leftHandRoot = Base::Transform(Pose::RegistrationTranslation(*leftHand, handSuffix), rootTransform);
        activePersonState.LeftHandPosition = AvatarCoordinates::ToLot(leftHandRoot);
    } else {
        activePersonState.LeftHandPosition.reset();
    }
    if (const BonePose* pelvis = findBoneIgnoreCase("PELVIS")) {
        const Vector3 pelvisRoot = Base::Transform(pelvis->WorldTranslation, rootTransform);
        activePersonState.PelvisPosition = AvatarCoordinates::ToLot(pelvisRoot);
    }
    if (options.PoseOnly) return {};
    std::vector<Part> parts;
    const bool hasSkates = person->InteractionAttachments.Contains(InteractionLifecycle::SkateAttachment);
    std::map<std::string, std::vector<Vector3>> skateFootPositions;
    if (hasSkates) {
        skateFootPositions["left"];
        skateFootPositions["right"];
    }
    // CensorshipFlags: 0x80 censors full body; 0x01..0x7F selects clusters from the -needs mesh.
    const std::uint16_t rawCensorFlags = headMeshes == nullptr ? static_cast<std::uint16_t>((*person)[PersonData::CensorshipFlags]) : std::uint16_t{0};
    const bool fullBodyCensor = (rawCensorFlags & 0x80) != 0;
    const int censorMask = fullBodyCensor ? 0x7f : (rawCensorFlags & 0x7f);
    const AppearanceSource* needsSource = nullptr;
    if (!fullBodyCensor && censorMask != 0) needsSource = appearances_.Find(skeleton.Name + "-needs");
    bool hasCensorBounds = false;
    float censorMinX = std::numeric_limits<float>::max();
    float censorMinY = std::numeric_limits<float>::max();
    float censorMaxX = std::numeric_limits<float>::lowest();
    float censorMaxY = std::numeric_limits<float>::lowest();
    float censorMinDepth = std::numeric_limits<float>::max();

    static thread_local std::vector<Vertex> projected;
    struct Posed {
        Vector3 Position, Normal;
        Vector2 UV;
    };
    static thread_local std::vector<Posed> posedScratch;

    for (const auto& entry : resolved) {
        for (const auto& resolvedBinding : entry.Bindings) {
            const Binding& outfitBinding = *resolvedBinding.Bind;
            const Mesh& mesh = *resolvedBinding.MeshPtr;
            const TexturePointer& texture = resolvedBinding.Texture;
            const bool censorThisBinding =
                rawCensorFlags != 0 &&
                (fullBodyCensor || (needsSource == nullptr && !outfitBinding.Integers.empty() && (outfitBinding.Integers[0] & censorMask) != 0));
            if (mesh.Faces.size() * 3 > 250'000) throw Base::InvalidDataException("Sim " + std::to_string(person->Id) + " avatar mesh exceeds the scene vertex limit");
            MeshBindingLayout& meshLayout = GetMeshLayout(mesh);
            if (meshLayout.HasInvalidBoneIndex) throw Base::InvalidDataException("Sim " + std::to_string(person->Id) + " mesh binding names an unknown bone");
            const SkeletonMeshMap& skeletonMap = meshLayout.ResolveSkeleton(mesh, skeleton, *this);
            if (!skeletonMap.BoneIndices) {
                if (entry.IsExtraPart) continue;
                throw Base::InvalidDataException("Sim " + std::to_string(person->Id) + " skeleton " + skeleton.Name + " has no mesh bone " +
                                                 skeletonMap.MissingBoneName.value_or(""));
            }
            const std::vector<int>& meshBoneToSkeleton = *skeletonMap.BoneIndices;

            const auto& boneForVertex = meshLayout.BoneForVertex;
            const auto& blendBoneForVertex = meshLayout.BlendBoneForVertex;
            const auto& blendWeightForVertex = meshLayout.BlendWeightForVertex;
            const auto& blendVertexForVertex = meshLayout.BlendVertexForVertex;
            const std::size_t vertexCount = mesh.TextureCoordinates.size();
            const bool needHeadPose = headBindings && headBindings->contains(&mesh);
            if (projected.size() < vertexCount) projected.resize(std::max<std::size_t>(vertexCount, 256));
            bool havePosed = false;
            if (needHeadPose) {
                if (posedScratch.size() < vertexCount) posedScratch.resize(std::max<std::size_t>(vertexCount, 256));
                havePosed = true;
            }
            const float skateScale = scale / 3.f;
            for (std::size_t vertexIndex = 0; vertexIndex < vertexCount; vertexIndex++) {
                const Matrix4x4& matrix = boneMatrices[static_cast<std::size_t>(meshBoneToSkeleton[static_cast<std::size_t>(boneForVertex[vertexIndex])])];
                const auto& source = mesh.Vertices[vertexIndex];
                Vector3 position = Base::Transform(source.Position, matrix);
                Vector3 normal = Base::TransformNormal(source.Normal, matrix);
                const int blendBone = blendBoneForVertex[vertexIndex];
                if (blendBone >= 0) {
                    const Matrix4x4& blendMatrix = boneMatrices[static_cast<std::size_t>(meshBoneToSkeleton[static_cast<std::size_t>(blendBone)])];
                    const auto& blendSource = mesh.Vertices[static_cast<std::size_t>(blendVertexForVertex[vertexIndex])];
                    const Vector3 blendPosition = Base::Transform(blendSource.Position, blendMatrix);
                    const float blendWeight = static_cast<float>(blendWeightForVertex[vertexIndex]) / 32768.f;
                    position = Base::Lerp(position, blendPosition, blendWeight);
                    // Blend vertex normals in original SKN/BMF assets are exported from the wrong
                    // vertex index and frequently point inward; only blend positions, keeping the
                    // primary bone's transformed normal.
                }
                normal = Base::TransformNormal(normal, facingMatrix);
                Vector3 cameraNormal = camera.CameraNormal(Vector3{normal.Z, normal.Y, normal.X});
                if (Base::LengthSquared(cameraNormal) > 0) cameraNormal = Base::Normalize(cameraNormal);
                if (hasSkates) {
                    if (meshLayout.IsLeftFootVertex[vertexIndex])
                        skateFootPositions["left"].push_back(Base::Transform(position, facingMatrix) * skateScale);
                    else if (meshLayout.IsRightFootVertex[vertexIndex])
                        skateFootPositions["right"].push_back(Base::Transform(position, facingMatrix) * skateScale);
                }
                const Vector3 rootPosition = Base::Transform(position, rootTransform);
                const Vector2 uv = mesh.TextureCoordinates[vertexIndex];
                if (havePosed) posedScratch[vertexIndex] = {rootPosition, Vector3{cameraNormal.X, cameraNormal.Y, cameraNormal.Z}, uv};

                const Vector3 lotPosition = AvatarCoordinates::ToLot(rootPosition);
                const Vector2 point = camera.Project(lotPosition.X, lotPosition.Y, rootPosition.Y * 40);
                const float vertexDepth = camera.Depth(lotPosition.X, lotPosition.Y, rootPosition.Y);
                projected[vertexIndex] = Vertex{point.X, point.Y, vertexDepth, uv.X, uv.Y, cameraNormal.X, cameraNormal.Y, cameraNormal.Z};
            }

            if (havePosed) {
                const bool framesHead = !skullMeshes || skullMeshes->contains(&mesh);
                PosedHeadMesh posedHead;
                posedHead.Positions.resize(vertexCount);
                posedHead.Normals.resize(vertexCount);
                posedHead.UVs.resize(vertexCount);
                posedHead.OnHead.assign(vertexCount, false);
                for (std::size_t v = 0; v < vertexCount; v++) {
                    posedHead.Positions[v] = posedScratch[v].Position;
                    posedHead.Normals[v] = posedScratch[v].Normal;
                    posedHead.UVs[v] = posedScratch[v].UV;
                    posedHead.OnHead[v] = framesHead && meshLayout.IsHeadBoneVertex[v];
                }
                const auto& corners = meshLayout.FlatFaceIndices;
                posedHead.Faces.reserve(corners.size() / 3);
                for (std::size_t i = 0; i + 2 < corners.size(); i += 3) posedHead.Faces.emplace_back(corners[i], corners[i + 1], corners[i + 2]);
                posedHead.Texture = texture->Bytes;
                posedHead.HeadPivot = pieHeadPivot;
                posedHead.HeadHeight = pieHeadHeight;
                posedHead.HeadOrigin = headOrigin;
                posedHead.HeadScale = scale;
                headMeshes->push_back(std::move(posedHead));
            }
            const auto& flatFaces = meshLayout.FlatFaceIndices;
            VertexBuffer vertices = options.Arena != nullptr ? options.Arena->Rent(flatFaces.size()) : std::make_shared<std::vector<Vertex>>(flatFaces.size());
            if (censorThisBinding) {
                for (std::size_t output = 0; output < flatFaces.size(); output++) {
                    const Vertex v = projected[static_cast<std::size_t>(flatFaces[output])];
                    hasCensorBounds = true;
                    if (v.X < censorMinX) censorMinX = v.X;
                    if (v.Y < censorMinY) censorMinY = v.Y;
                    if (v.X > censorMaxX) censorMaxX = v.X;
                    if (v.Y > censorMaxY) censorMaxY = v.Y;
                    if (v.Z < censorMinDepth) censorMinDepth = v.Z;
                    (*vertices)[output] = v;
                }
            } else {
                for (std::size_t output = 0; output < flatFaces.size(); output++) (*vertices)[output] = projected[static_cast<std::size_t>(flatFaces[output])];
            }
            parts.push_back(Part{texture->Bytes, texture->Sha1Hex, texture->Encoding, texture->Width, texture->Height, vertices, false});
        }
    }
    if (headMeshes == nullptr) {
        if (needsSource != nullptr) {
            for (const auto& needsBinding : needsSource->Appearance->Bindings) {
                if (needsBinding.Integers.empty() || (needsBinding.Integers[0] & censorMask) == 0) continue;
                const Mesh* needsMeshPtr;
                try {
                    needsMeshPtr = &ReadMesh(needsSource->Path, needsBinding.Mesh);
                } catch (const Base::InvalidDataException&) {
                    continue;
                }
                const Mesh& needsMesh = *needsMeshPtr;
                if (needsMesh.TextureCoordinates.empty() || needsMesh.TextureCoordinates.size() > 250'000) continue;

                MeshBindingLayout& needsLayout = GetMeshLayout(needsMesh);
                if (needsLayout.HasInvalidBoneIndex) continue;
                const SkeletonMeshMap& needsMap = needsLayout.ResolveSkeleton(needsMesh, skeleton, *this);
                if (!needsMap.BoneIndices) continue;
                const std::vector<int>& needsBoneMap = *needsMap.BoneIndices;

                for (std::size_t vertexIndex = 0; vertexIndex < needsMesh.TextureCoordinates.size(); vertexIndex++) {
                    const Matrix4x4& matrix = boneMatrices[static_cast<std::size_t>(needsBoneMap[static_cast<std::size_t>(needsLayout.BoneForVertex[vertexIndex])])];
                    Vector3 position = Base::Transform(needsMesh.Vertices[vertexIndex].Position, matrix);
                    const int blendBone = needsLayout.BlendBoneForVertex[vertexIndex];
                    if (blendBone >= 0) {
                        const Matrix4x4& blendMatrix = boneMatrices[static_cast<std::size_t>(needsBoneMap[static_cast<std::size_t>(blendBone)])];
                        const Vector3 blendPosition =
                            Base::Transform(needsMesh.Vertices[static_cast<std::size_t>(needsLayout.BlendVertexForVertex[vertexIndex])].Position, blendMatrix);
                        position = Base::Lerp(position, blendPosition, static_cast<float>(needsLayout.BlendWeightForVertex[vertexIndex]) / 32768.f);
                    }
                    const Vector3 rootPosition = Base::Transform(position, rootTransform);
                    const Vector3 lotPosition = AvatarCoordinates::ToLot(rootPosition);
                    const Vector2 point = camera.Project(lotPosition.X, lotPosition.Y, rootPosition.Y * 40);
                    const float needsDepth = camera.Depth(lotPosition.X, lotPosition.Y, rootPosition.Y);
                    hasCensorBounds = true;
                    if (point.X < censorMinX) censorMinX = point.X;
                    if (point.Y < censorMinY) censorMinY = point.Y;
                    if (point.X > censorMaxX) censorMaxX = point.X;
                    if (point.Y > censorMaxY) censorMaxY = point.Y;
                    if (needsDepth < censorMinDepth) censorMinDepth = needsDepth;
                }
            }
        }

        if (hasCensorBounds && censorMinX < censorMaxX && censorMinY < censorMaxY) {
            const auto* cachedState = TryStateFor(person);
            const Vector3 pelvisLot = cachedState != nullptr && cachedState->PelvisPosition ? *cachedState->PelvisPosition
                                                                                            : Vector3{tileX, tileY, altitude + 0.5f};
            const float baseCensorDepth =
                std::min(camera.Depth(pelvisLot.X, pelvisLot.Y, pelvisLot.Z) - 0.0013428f, censorMinDepth - 0.0001f);
            const float censorDepth = std::clamp(baseCensorDepth, 0.001f, 0.999f);
            // Expands censor bounds by 2 medium-zoom scene units, scaling to 1, 2, or 4 screen pixels
            // depending on the active zoom level.
            StateFor(person).Censor = CensorBounds{censorMinX - 2.f, censorMinY - 2.f, censorMaxX - censorMinX + 4.f, censorMaxY - censorMinY + 4.f, censorDepth};
        } else {
            if (auto* clearCensorState = TryStateFor(person)) clearCensorState->Censor.reset();
        }
    }
    if (hasSkates) AddSkateParts(person, parts, skateFootPositions, tileX, tileY, altitude, camera, options.Arena);
    if (headMeshes == nullptr && options.HeldPropGuids != nullptr && !options.HeldPropGuids->empty())
        AddHandPropParts(person, *options.HeldPropGuids, skeletonInfo, boneMatrices, facingMatrix, rootTransform, camera, parts, options.Arena);
    if (headMeshes == nullptr && (options.HeadIndicatorKind == 1 || options.HeadIndicatorKind == 2 || options.HeadIndicatorKind == 3) && head != nullptr)
        AddHeadIndicatorPart(person, options.HeadIndicatorKind, *head, facingMatrix, rootTransform, camera, parts, options.Arena, options.SubTickAlpha);
    return parts;
}

}  // namespace SimsSimulation
