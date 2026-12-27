// AvatarSceneGeometry.cs, slice 1: construction, resource lookup, textures, the plumbob, skates and hand props.
#include "Base/FloatClass.hpp"
#include "Base/GsImage.hpp"
#include "SimsSimulation/AvatarSceneGeometry.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <sstream>

#include "Base/BinaryPrimitives.hpp"
#include "Base/Exceptions.hpp"
#include "Base/Json.hpp"
#include "Base/Number.hpp"
#include "Base/Path.hpp"
#include "Base/Sha1.hpp"
#include "SimsEngine/Formats/ResourceReader.hpp"
#include "SimsEngine/Simulation/FanSeasons.hpp"
#include "SimsEngine/World/MaterialFiles.hpp"
#include "SimsSimulation/AvatarCoordinates.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Content;
using namespace SimsEngine::Formats;
using namespace SimsEngine::Simulation;
using SimsEngine::Character::BonePose;
using SimsEngine::Character::Pose;
using Base::Matrix4x4;
using Base::Quaternion;
using Base::Vector2;
using Base::Vector3;

namespace {

bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f'; }

std::string Trim(const std::string& text) { return std::string(Base::Trim(text)); }

// string.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries)
std::vector<std::string> SplitWhitespace(const std::string& text) {
    std::vector<std::string> fields;
    std::size_t at = 0;
    while (at < text.size()) {
        while (at < text.size() && IsSpace(text[at])) at++;
        const std::size_t start = at;
        while (at < text.size() && !IsSpace(text[at])) at++;
        if (at > start) fields.push_back(text.substr(start, at - start));
    }
    return fields;
}

std::vector<std::string> SplitChar(const std::string& text, char separator) {
    std::vector<std::string> fields;
    std::size_t start = 0;
    for (;;) {
        const std::size_t at = text.find(separator, start);
        if (at == std::string::npos) {
            fields.push_back(text.substr(start));
            return fields;
        }
        fields.push_back(text.substr(start, at - start));
        start = at + 1;
    }
}


// Encoding.ASCII.GetString: bytes above 127 become '?'.
std::string AsciiString(Base::ByteSpan bytes) {
    std::string text(bytes.size(), '?');
    for (std::size_t i = 0; i < bytes.size(); i++)
        if (bytes[i] < 128) text[i] = static_cast<char>(bytes[i]);
    return text;
}

// int.TryParse(text, NumberStyles.None, InvariantCulture): digits only.
std::optional<int> TryParseDigits(const std::string& text) {
    if (text.empty()) return std::nullopt;
    long long value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return std::nullopt;
        value = value * 10 + (c - '0');
        if (value > 2147483647LL) return std::nullopt;
    }
    return static_cast<int>(value);
}

bool EndsWithIgnoreCase(const std::string& text, const std::string& suffix) {
    return text.size() >= suffix.size() && Base::EqualsOrdinalIgnoreCase(std::string_view(text).substr(text.size() - suffix.size()), suffix);
}
bool ContainsIgnoreCase(const std::string& text, const std::string& part) {
    return Base::ToUpperInvariant(text).find(Base::ToUpperInvariant(part)) != std::string::npos;
}

std::uint8_t ClampByte(float value) {
    const int rounded = static_cast<int>(std::nearbyint(value));
    return static_cast<std::uint8_t>(std::clamp(rounded, 0, 255));
}

// System.Text.Json reads of the metadata records (property names are matched ignoring case).
const Base::Json* Member(const Base::Json& object, std::string_view name) {
    const Base::Json* found = nullptr;
    for (const auto& [key, value] : object.Members())
        if (Base::EqualsOrdinalIgnoreCase(key, name)) found = &value;
    return found;
}
[[noreturn]] void BadJson() { throw Base::JsonException("The JSON value could not be converted."); }
const Base::Json* MemberOrNull(const Base::Json& object, std::string_view name) {
    const Base::Json* found = Member(object, name);
    return found != nullptr && !found->IsNull() ? found : nullptr;
}
std::optional<std::string> ReadString(const Base::Json* value) {
    if (value == nullptr) return std::nullopt;
    if (!value->IsString()) BadJson();
    return value->GetString();
}
std::optional<std::vector<float>> ReadFloats(const Base::Json* value) {
    if (value == nullptr) return std::nullopt;
    if (!value->IsArray()) BadJson();
    std::vector<float> floats;
    for (const auto& item : value->Items()) {
        if (!item.IsNumber()) BadJson();
        const auto single = item.TrySingle();
        if (!single) BadJson();
        floats.push_back(*single);
    }
    return floats;
}

}  // namespace

AvatarSceneGeometry::SkeletonInfo::SkeletonInfo(const Skeleton& skeleton) : Data(&skeleton) {
    const std::size_t count = skeleton.Bones.size();
    Signature = skeleton.Name;
    Signature.push_back('\0');
    for (std::size_t i = 0; i < count; i++) {
        const std::string& name = skeleton.Bones[i].Name;
        BoneSet.insert(name);
        IndexByNameIgnoreCase.TryAdd(name, static_cast<int>(i));
        IndexByNameOrdinal.emplace(name, static_cast<int>(i));
        if (i > 0) Signature.push_back('|');
        Signature += name;
    }
}

AvatarSceneGeometry::MeshBindingLayout::MeshBindingLayout(const Mesh& mesh) {
    const std::size_t vertexCount = mesh.TextureCoordinates.size();
    BoneForVertex.assign(vertexCount, 0);
    BlendBoneForVertex.assign(vertexCount, -1);
    BlendWeightForVertex.assign(vertexCount, 0);
    BlendVertexForVertex.assign(vertexCount, 0);
    if (mesh.Vertices.size() > 0xFFFF || mesh.Bones.size() > 0x7FFF)
        throw Base::InvalidDataException("Avatar mesh is too large");
    for (const auto& binding : mesh.Bindings) {
        if (binding.Bone < 0 || binding.Bone >= static_cast<int>(mesh.Bones.size())) {
            HasInvalidBoneIndex = true;
            break;
        }
        for (int vertex = binding.FirstVertex; vertex < binding.FirstVertex + binding.VertexCount; vertex++) {
            if (static_cast<std::size_t>(vertex) >= vertexCount) throw Base::IndexOutOfRangeException("Index was outside the bounds of the array.");
            BoneForVertex[static_cast<std::size_t>(vertex)] = static_cast<std::int16_t>(binding.Bone);
        }
        for (int index = binding.FirstBlend; index < binding.FirstBlend + binding.BlendCount; index++) {
            const auto& blend = mesh.Blends.at(static_cast<std::size_t>(index));
            const auto v = static_cast<std::size_t>(blend.Vertex);
            BlendBoneForVertex.at(v) = static_cast<std::int16_t>(binding.Bone);
            BlendWeightForVertex[v] = static_cast<std::uint16_t>(blend.Weight);
            const std::size_t other = vertexCount + static_cast<std::size_t>(index);
            if (other > 0xFFFF) throw Base::InvalidDataException("Avatar mesh is too large");
            BlendVertexForVertex[v] = static_cast<std::uint16_t>(other);
        }
    }
    IsLeftFootVertex.assign(vertexCount, false);
    IsRightFootVertex.assign(vertexCount, false);
    IsHeadBoneVertex.assign(vertexCount, false);
    if (!HasInvalidBoneIndex && !mesh.Bones.empty()) {
        const std::size_t boneCount = mesh.Bones.size();
        std::vector<bool> boneIsLeftFoot(boneCount), boneIsRightFoot(boneCount), boneIsHead(boneCount);
        for (std::size_t b = 0; b < boneCount; b++) {
            const std::string& name = mesh.Bones[b];
            boneIsLeftFoot[b] = Base::EqualsOrdinalIgnoreCase(name, "L_FOOT");
            boneIsRightFoot[b] = Base::EqualsOrdinalIgnoreCase(name, "R_FOOT");
            boneIsHead[b] = Base::EqualsOrdinalIgnoreCase(name, "HEAD");
        }
        for (std::size_t v = 0; v < vertexCount; v++) {
            const int primary = BoneForVertex[v];
            const int blendBone = BlendBoneForVertex[v];
            IsLeftFootVertex[v] = boneIsLeftFoot[static_cast<std::size_t>(primary)] || (blendBone >= 0 && boneIsLeftFoot[static_cast<std::size_t>(blendBone)]);
            IsRightFootVertex[v] = boneIsRightFoot[static_cast<std::size_t>(primary)] || (blendBone >= 0 && boneIsRightFoot[static_cast<std::size_t>(blendBone)]);
            IsHeadBoneVertex[v] = boneIsHead[static_cast<std::size_t>(primary)];
        }
    }
    const std::size_t faceCount = mesh.Faces.size();
    FlatFaceIndices.reserve(faceCount * 3);
    for (const auto& face : mesh.Faces)
        for (const int corner : {static_cast<int>(face.A), static_cast<int>(face.B), static_cast<int>(face.C)}) {
            if (corner < 0 || corner > 0xFFFF) throw Base::IndexOutOfRangeException("Index was outside the bounds of the array.");
            FlatFaceIndices.push_back(static_cast<std::uint16_t>(corner));
        }
}

const AvatarSceneGeometry::SkeletonMeshMap& AvatarSceneGeometry::MeshBindingLayout::ResolveSkeleton(const Mesh& mesh, const Skeleton& skeleton,
                                                                                                     AvatarSceneGeometry& owner) {
    const auto cached = SkeletonMaps.find(&skeleton);
    if (cached != SkeletonMaps.end()) return cached->second;
    SkeletonMeshMap result;
    const SkeletonInfo& info = owner.GetSkeletonInfo(skeleton);
    bool missing = false;
    for (const auto& binding : mesh.Bindings) {
        const std::string& boneName = mesh.Bones.at(static_cast<std::size_t>(binding.Bone));
        if (!info.IndexByNameOrdinal.contains(boneName)) {
            result.MissingBoneName = boneName;
            missing = true;
            break;
        }
    }
    if (!missing) {
        std::vector<int> map(mesh.Bones.size());
        for (std::size_t b = 0; b < mesh.Bones.size(); b++) {
            const auto found = info.IndexByNameOrdinal.find(mesh.Bones[b]);
            map[b] = found != info.IndexByNameOrdinal.end() ? found->second : -1;
        }
        result.BoneIndices = std::move(map);
    }
    return SkeletonMaps.emplace(&skeleton, std::move(result)).first->second;
}

AvatarSceneGeometry::SkeletonInfo& AvatarSceneGeometry::GetSkeletonInfo(const Skeleton& skeleton) {
    auto& slot = skeletonInfos_[&skeleton];
    if (!slot) slot = std::make_unique<SkeletonInfo>(skeleton);
    return *slot;
}

AvatarSceneGeometry::MeshBindingLayout& AvatarSceneGeometry::GetMeshLayout(const Mesh& mesh) {
    auto& slot = meshLayouts_[&mesh];
    if (!slot) slot = std::make_unique<MeshBindingLayout>(mesh);
    return *slot;
}

AvatarSceneGeometry::PersonGeometryState* AvatarSceneGeometry::TryStateFor(XPerson* person) {
    const auto found = personStates_.find(person);
    return found == personStates_.end() ? nullptr : &found->second;
}

AvatarSceneGeometry::AvatarSceneGeometry(const std::string& gameRoot, const ObjectRegistry* registry)
    : gameRoot_(gameRoot), registry_(registry) {
    sharedIndex_ = AvatarAnimations::GetSharedIndex(gameRoot, registry);
    skins_ = sharedIndex_->Skins;
    textures_ = sharedIndex_->Textures(registry);
    animationPath_ = sharedIndex_->Animation;
    for (const auto& parsed : sharedIndex_->ParsedFiles) {
        for (const auto& skeleton : parsed.Data.Skeletons) skeletons_.push_back(&skeleton);
        for (const auto& appearance : parsed.Data.Appearances)
            appearances_.TryAdd(appearance.Name, AppearanceSource{&appearance, parsed.File, &parsed.Data, parsed.Path});
    }
    std::unordered_set<std::string> seenSignatures;
    for (const Skeleton* skeleton : skeletons_) {
        SkeletonInfo& info = GetSkeletonInfo(*skeleton);
        if (seenSignatures.insert(info.Signature).second) uniqueSkeletons_.push_back(&info);
    }
}

std::shared_ptr<AvatarSceneGeometry> AvatarSceneGeometry::For(const std::string& gameRoot, const ObjectRegistry* registry) {
    static std::mutex lock;
    static std::shared_ptr<void> withoutRegistry;
    std::scoped_lock guard(lock);
    auto& slot = registry ? registry->AvatarGeometryCache : withoutRegistry;
    if (!slot) slot = std::shared_ptr<AvatarSceneGeometry>(new AvatarSceneGeometry(gameRoot, registry));
    return std::static_pointer_cast<AvatarSceneGeometry>(slot);
}

bool AvatarSceneGeometry::HasHandPropMesh(std::uint32_t guid) { return ReadHandPropBindings().contains(guid); }

std::shared_ptr<const AvatarSceneGeometry::AnimationSource> AvatarSceneGeometry::ResolveAnimation(const std::string& name) {
    if (const auto* cached = animations_.Find(name)) return *cached;
    const auto& curvesIndex = *sharedIndex_->Curves;
    if (const auto* candidatesForName = sharedIndex_->AnimationsByName.Find(name)) {
        for (const auto& ref : *candidatesForName) {
            const auto owner = sharedIndex_->LoadFile(ref.File);
            if (!owner || ref.Index >= owner->Animations.size()) continue;
            const Animation* animation = &owner->Animations[ref.Index];
            const auto* candidates = curvesIndex.Find(animation->CurveName + ".cfp");
            if (candidates == nullptr) continue;
            for (const CharacterFile* candidate : *candidates) {
                try {
                    auto source = std::make_shared<const AnimationSource>(animation, owner, candidate->Read(),
                                                                          candidate->Source() + ":" + candidate->Name());
                    source->Curves.Decode();  // a file that cannot be decoded is passed over
                    animations_.Set(name, source);
                    return source;
                } catch (const ResourceFormatException&) {
                }
            }
        }
    }
    animations_.Set(name, nullptr);
    return nullptr;
}

std::optional<std::string> AvatarSceneGeometry::BodyFallback(const std::string& name) { return BodyFallbackByMarker(Category(name)); }

std::optional<std::string> AvatarSceneGeometry::BodyFallbackByMarker(const std::string& marker) {
    std::optional<std::string> common;
    if (marker == "ma") common = "b007mafit_01";
    else if (marker == "fa") common = "b010fafit_01";
    if (common && appearances_.ContainsKey(*common)) return common;
    const auto hasBody = [](const AppearanceSource& source) {
        return std::ranges::any_of(source.Appearance->Bindings, [](const Binding& binding) { return ContainsIgnoreCase(binding.Mesh, "BODY"); });
    };
    for (const auto& [key, source] : appearances_)
        if (source.Appearance->Name.starts_with('b') && source.Appearance->Name.size() > 5 && Category(source.Appearance->Name) == marker && hasBody(source))
            return source.Appearance->Name;
    for (const auto& [key, source] : appearances_)
        if (source.Appearance->Name.starts_with('b') && hasBody(source)) return source.Appearance->Name;
    return std::nullopt;
}

std::optional<AvatarSceneGeometry::AppearanceSource> AvatarSceneGeometry::HeadFallback(const std::string& name) {
    return HeadFallbackByMarker(Category(name));
}

std::optional<AvatarSceneGeometry::AppearanceSource> AvatarSceneGeometry::HeadFallbackByMarker(const std::string& marker) {
    const auto hasHead = [](const AppearanceSource& source) {
        return std::ranges::any_of(source.Appearance->Bindings, [](const Binding& binding) { return ContainsIgnoreCase(binding.Mesh, "HEAD-HEAD"); });
    };
    for (const auto& [key, source] : appearances_)
        if (source.Appearance->Name.starts_with('c') && source.Appearance->Name.size() > 5 && Category(source.Appearance->Name) == marker && hasHead(source))
            return source;
    for (const auto& [key, source] : appearances_)
        if (source.Appearance->Name.starts_with('c') && hasHead(source)) return source;
    return std::nullopt;
}

std::string AvatarSceneGeometry::PersonFallbackMarker(XPerson* person) {
    const int mode = person->AnimatorBodyStringMode;
    if (mode == 2 || mode == 3) return "dg";
    if (mode == 4 || mode == 5) return "ct";
    const bool isChild = PersonAgeCategory::IsChild(person);
    const bool isFemale = (*person)[PersonData::Gender] == 1;
    if (isChild) return isFemale ? "fc" : "mc";
    return isFemale ? "fa" : "ma";
}

std::string AvatarSceneGeometry::Category(const std::string& name) {
    // name.Length counts UTF-16 units and Substring(4, 2) takes two of them; the names are ASCII.
    return name.size() >= 6 ? SimsEngine::World::MaterialFiles::ToLowerInvariant(name.substr(4, 2)) : std::string();
}

const Mesh& AvatarSceneGeometry::ReadMesh(const CharacterSearchPath::Pointer& path, const std::string& name) {
    const auto key = std::make_pair(path.get(), name);
    if (const auto found = meshesByName_.find(key); found != meshesByName_.end()) return *found->second;
    auto mesh = ReadMeshUncached(path, name);
    return *meshesByName_.emplace(key, std::move(mesh)).first->second;
}

std::shared_ptr<const Mesh> AvatarSceneGeometry::ReadMeshUncached(const CharacterSearchPath::Pointer& path, const std::string& name) {
    static const std::vector<std::string> meshExtensions{".skn", ".bmf"};
    const CharacterFile* resource;
    try {
        resource = &Find(*path, name, meshExtensions);
    } catch (const Base::InvalidDataException&) {
        if (!animationPath_) animationPath_ = CharacterSearchPath::Animation(gameRoot_, registry_);
        const auto& fallbackPath = path == skins_ ? animationPath_ : skins_;
        resource = &Find(*fallbackPath, name, meshExtensions);
    }
    if (const auto* cached = meshes_.Find(resource->Source())) return *cached;
    const auto bytes = resource->Read();
    auto parsed = std::make_shared<const Mesh>(Base::EqualsOrdinalIgnoreCase(resource->Extension(), ".skn")
                                                   ? Mesh::ReadText(bytes, resource->Source())
                                                   : Mesh::ReadBinary(bytes, resource->Source()));
    meshes_.Add(resource->Source(), parsed);
    return parsed;
}

AvatarSceneGeometry::TexturePointer AvatarSceneGeometry::CreateSolidWhiteTexture() {
    auto bytes = std::make_shared<Base::Bytes>(4 * 4 * 4, std::uint8_t{255});
    auto result = std::make_shared<TextureSource>();
    result->Sha1Hex = Base::Sha1::ShortHex(*bytes);
    result->Bytes = bytes;
    result->Encoding = "rgba";
    result->Width = 4;
    result->Height = 4;
    result->FileName = "__white_fallback";
    return result;
}

AvatarSceneGeometry::TexturePointer AvatarSceneGeometry::ReadTexture(const std::optional<std::string>& name) {
    if (!name || Trim(*name).empty()) throw Base::InvalidDataException("Saved avatar binding has no texture name");
    static const std::vector<std::string> textureExtensions{".bmp", ".tga"};
    const CharacterFile& resource = Find(*textures_, *name, textureExtensions);
    if (const auto* cached = textureCache_.Find(resource.Source())) return *cached;
    Base::Bytes bytes = resource.Read().ToArray();
    int width, height;
    const std::string extension = resource.Extension();
    // The PS2's disc holds the picture as the GS draws it, under the game's name for it.
    const auto native = Base::GsImage::Read(bytes);
    if (native) {
        width = native->Width;
        height = native->Height;
    } else if (Base::EqualsOrdinalIgnoreCase(extension, ".bmp") && bytes.size() >= 54 && bytes[0] == 'B' && bytes[1] == 'M') {
        width = Base::BinaryPrimitives::ReadInt32LittleEndian(Base::ByteSpan(bytes).subspan(18, 4));
        height = std::abs(Base::BinaryPrimitives::ReadInt32LittleEndian(Base::ByteSpan(bytes).subspan(22, 4)));
    } else if (Base::EqualsOrdinalIgnoreCase(extension, ".tga") && bytes.size() >= 18) {
        width = Base::BinaryPrimitives::ReadUInt16LittleEndian(Base::ByteSpan(bytes).subspan(12, 2));
        height = Base::BinaryPrimitives::ReadUInt16LittleEndian(Base::ByteSpan(bytes).subspan(14, 2));
    } else {
        throw Base::InvalidDataException("Avatar texture " + *name + " is not a readable BMP or TGA");
    }
    if (width < 1 || width > 4096 || height < 1 || height > 4096)
        throw Base::InvalidDataException("Avatar texture " + *name + " has invalid dimensions");
    auto result = std::make_shared<TextureSource>();
    result->Sha1Hex = Base::Sha1::ShortHex(bytes);
    result->Bytes = std::make_shared<const Base::Bytes>(std::move(bytes));
    result->Encoding = native ? "gsi" : SimsEngine::World::MaterialFiles::ToLowerInvariant(extension.substr(1));
    result->Width = width;
    result->Height = height;
    result->FileName = resource.Name();
    textureCache_.Add(resource.Source(), result);
    return result;
}

std::tuple<std::uint8_t, std::uint8_t, std::uint8_t> AvatarSceneGeometry::PlumbobColor(int indicatorKind, int mood) {
    float r = 1.0f, g = 1.0f, b = 1.0f;
    if (indicatorKind == 3) {
        b = 0.0f;
    } else {
        const float fVar3 = std::clamp(static_cast<float>(mood) * 0.01f, -1.0f, 1.0f);
        if (fVar3 >= 0.0f) {
            r = 1.0f - fVar3;
            b = 1.0f - fVar3;
            if (fVar3 < 0.5f) b -= 0.5f - fVar3;
        } else {
            const float fVar4 = 1.0f - fVar3 * fVar3;
            b = fVar4;
            g = fVar4;
            if (fVar3 > -0.5f) b -= fVar3 + 0.5f;
        }
        if (indicatorKind == 2) std::swap(g, b);
    }
    return {ClampByte(r * 255.f), ClampByte(g * 255.f), ClampByte(b * 255.f)};
}

void AvatarSceneGeometry::AddHeadIndicatorPart(XPerson* person, int indicatorKind, const BonePose& head, const Matrix4x4& facingMatrix,
                                               const Matrix4x4& parentRootTransform, const LotCamera& camera, std::vector<Part>& parts,
                                               VertexArena* vertexArena, float subTickAlpha) {
    const char* appearanceName = indicatorKind == 1 ? "head-arrow" : indicatorKind == 2 ? "head-arrow-date" : indicatorKind == 3 ? "head-star" : nullptr;
    if (appearanceName == nullptr) return;
    const AppearanceSource* source = appearances_.Find(appearanceName);
    if (source == nullptr) return;

    const auto colorKey = PlumbobColor(indicatorKind, static_cast<int>((*person)[Motive::Mood]));
    const auto [keyR, keyG, keyB] = colorKey;
    auto cachedTexture = plumbobTextures_.find(colorKey);
    if (cachedTexture == plumbobTextures_.end()) {
        constexpr int rampWidth = 32;
        auto bytes = std::make_shared<Base::Bytes>(rampWidth * 4);
        for (int x = 0; x < rampWidth; x++) {
            const float t = static_cast<float>(x) / static_cast<float>(rampWidth - 1);
            float r, g, b;
            if (t <= 0.65f) {
                const float k = 0.42f + (t / 0.65f) * 0.58f;
                r = static_cast<float>(keyR) * k;
                g = static_cast<float>(keyG) * k;
                b = static_cast<float>(keyB) * k;
            } else {
                const float spec = (t - 0.65f) / 0.35f;
                const float highlight = spec * spec * 0.68f;
                r = static_cast<float>(keyR) + (255.f - static_cast<float>(keyR)) * highlight;
                g = static_cast<float>(keyG) + (255.f - static_cast<float>(keyG)) * highlight;
                b = static_cast<float>(keyB) + (255.f - static_cast<float>(keyB)) * highlight;
            }
            const std::size_t offset = static_cast<std::size_t>(x) * 4;
            (*bytes)[offset] = ClampByte(r);
            (*bytes)[offset + 1] = ClampByte(g);
            (*bytes)[offset + 2] = ClampByte(b);
            (*bytes)[offset + 3] = 255;
        }
        std::string hash = Base::Sha1::ShortHex(*bytes);
        cachedTexture = plumbobTextures_.emplace(colorKey, std::make_pair(std::shared_ptr<const Base::Bytes>(bytes), std::move(hash))).first;
    }
    const auto textureBytes = cachedTexture->second.first;
    const std::string textureHash = cachedTexture->second.second;

    const float elapsedMs = static_cast<float>(person->AnimatorMilliseconds) + subTickAlpha * 42.f;
    constexpr float pi = std::numbers::pi_v<float>;
    const float spinAngle = (pi + pi) * elapsedMs * 0.001f * 0.5f;
    const float sx = std::sin(pi * 0.25f);
    const float cx = std::cos(pi * 0.25f);
    const float sz = std::sin(spinAngle * 0.5f);
    const float cz = std::cos(spinAngle * 0.5f);
    const Quaternion localRotation{sx * cz, sx * sz, cx * sz, cx * cz};
    const Quaternion worldRotation = Base::Conjugate(localRotation);
    Matrix4x4 boneMatrix = Matrix4x4::CreateFromQuaternion(Pose::BoneMatrixRotation(worldRotation));
    boneMatrix.M42 = 3.0f;

    const Vector3 headRoot = Base::Transform(head.WorldTranslation, parentRootTransform);
    const Matrix4x4 indicatorRootTransform = (facingMatrix * Matrix4x4::CreateScale(1.f / 3.f)) * Matrix4x4::CreateTranslation(headRoot);

    const Vector3 keyLight{-0.32444283f, 0.8111071f, -0.48666427f};
    const Vector3 specHalf = Base::Normalize(keyLight + Vector3{0.f, 0.25f, -0.97f});

    for (const auto& binding : source->Appearance->Bindings) {
        const Mesh& mesh = ReadMesh(source->Path, binding.Mesh);
        if (mesh.Faces.empty() || mesh.Faces.size() * 3 > 250'000) continue;
        struct Posed {
            Vector3 Position, Normal;
            Vector2 UV;
        };
        std::vector<Posed> posed(mesh.TextureCoordinates.size());
        for (std::size_t vertexIndex = 0; vertexIndex < posed.size(); vertexIndex++) {
            const auto& vertex = mesh.Vertices.at(vertexIndex);
            const Vector3 position = Base::Transform(vertex.Position, boneMatrix);
            Vector3 normal = Base::TransformNormal(vertex.Normal, boneMatrix);
            normal = Base::TransformNormal(normal, facingMatrix);
            const Vector3 rootPosition = Base::Transform(position, indicatorRootTransform);
            posed[vertexIndex] = {rootPosition, normal, mesh.TextureCoordinates[vertexIndex]};
        }
        const auto& flatFaces = GetMeshLayout(mesh).FlatFaceIndices;
        VertexBuffer vertices = vertexArena != nullptr ? vertexArena->Rent(flatFaces.size()) : std::make_shared<std::vector<Vertex>>(flatFaces.size());
        for (std::size_t tri = 0; tri + 2 < flatFaces.size(); tri += 3) {
            const Posed& a = posed.at(static_cast<std::size_t>(flatFaces[tri]));
            const Posed& b = posed.at(static_cast<std::size_t>(flatFaces[tri + 1]));
            const Posed& c = posed.at(static_cast<std::size_t>(flatFaces[tri + 2]));

            Vector3 faceNormal = Base::Cross(b.Position - a.Position, c.Position - a.Position);
            const Vector3 avgVertexNormal = a.Normal + b.Normal + c.Normal;
            if (Base::LengthSquared(faceNormal) > 1e-8f) {
                if (Base::Dot(faceNormal, avgVertexNormal) < 0.f) faceNormal = -faceNormal;
            } else {
                faceNormal = avgVertexNormal;
            }

            Vector3 normal = camera.CameraNormal(Vector3{faceNormal.Z, faceNormal.Y, faceNormal.X});
            if (Base::LengthSquared(normal) > 0) normal = Base::Normalize(normal);

            const float ndotl = std::max(0.f, Base::Dot(normal, keyLight));
            const float hemi = 0.5f + 0.5f * normal.Y;
            const float spec = std::pow(std::max(0.f, Base::Dot(normal, specHalf)), 8.f);
            const float rampU = std::clamp(0.05f + ndotl * 0.62f + hemi * 0.14f + spec * 0.35f, 0.02f, 0.98f);

            for (std::size_t corner = 0; corner < 3; corner++) {
                const Posed& item = posed.at(static_cast<std::size_t>(flatFaces[tri + corner]));
                const Vector3 lotPosition = AvatarCoordinates::ToLot(item.Position);
                const float worldX = lotPosition.X;
                const float worldY = lotPosition.Y;
                const Vector2 point = camera.Project(worldX, worldY, item.Position.Y * 40);
                (*vertices)[tri + corner] =
                    Vertex{point.X, point.Y, camera.Depth(worldX, worldY, item.Position.Y), rampU, 0.5f, normal.X, normal.Y, normal.Z};
            }
        }
        parts.push_back(Part{textureBytes, textureHash, "rgba", 32, 1, vertices, true});
    }
}

void AvatarSceneGeometry::AddSkateParts(XPerson* person, std::vector<Part>& parts, const std::map<std::string, std::vector<Vector3>>& footPositions,
                                        float tileX, float tileY, float altitude, const LotCamera& camera, VertexArena* vertexArena) {
    const std::string age = PersonAgeCategory::IsChild(person) ? "child" : "adult";
    const auto add = [&](const std::string& side) {
        const std::string stem = "accessoryskateice" + age + side;
        const auto mesh = ReadSkateMesh(stem);
        const auto& points = footPositions.at(side);
        if (points.size() < 3)
            throw Base::InvalidDataException("Sim " + std::to_string(person->Id) + " has no skinned " + side + " foot vertices for skate attachment " + stem);
        Vector3 footMin{points[0].X, points[0].Y, points[0].Z}, footMax = footMin;
        for (const auto& point : points) {
            footMin = {std::min(footMin.X, point.X), std::min(footMin.Y, point.Y), std::min(footMin.Z, point.Z)};
            footMax = {std::max(footMax.X, point.X), std::max(footMax.Y, point.Y), std::max(footMax.Z, point.Z)};
        }
        const float shoeSpanX = footMax.X - footMin.X;
        const float shoeSpanZ = footMax.Z - footMin.Z;
        const bool longAxisIsX = shoeSpanX > shoeSpanZ;
        const float shoeLength = std::max(0.12f, std::max(shoeSpanX, shoeSpanZ) * 1.12f);
        const float shoeWidth = std::max(0.035f, std::min(std::max(shoeSpanX, 0.04f), std::max(shoeSpanZ, 0.04f)));
        float sourceMinX = -mesh->Positions[0].X, sourceMaxX = sourceMinX;
        float sourceMinY = mesh->Positions[0].Y, sourceMaxY = sourceMinY;
        float sourceMinZ = mesh->Positions[0].Z, sourceMaxZ = sourceMinZ;
        for (const auto& point : mesh->Positions) {
            sourceMinX = std::min(sourceMinX, -point.X);
            sourceMaxX = std::max(sourceMaxX, -point.X);
            sourceMinY = std::min(sourceMinY, point.Y);
            sourceMaxY = std::max(sourceMaxY, point.Y);
            sourceMinZ = std::min(sourceMinZ, point.Z);
            sourceMaxZ = std::max(sourceMaxZ, point.Z);
        }
        VertexBuffer vertices = vertexArena != nullptr ? vertexArena->Rent(mesh->Corners.size()) : std::make_shared<std::vector<Vertex>>(mesh->Corners.size());
        for (std::size_t index = 0; index < mesh->Corners.size(); index++) {
            const auto [positionIndex, uvIndex, normalIndex] = mesh->Corners[index];
            (void)normalIndex;
            const Vector3 source = mesh->Positions[static_cast<std::size_t>(positionIndex)];
            const float along = (source.Y - sourceMinY) / std::max(0.0001f, sourceMaxY - sourceMinY);
            const float across = (-source.X - sourceMinX) / std::max(0.0001f, sourceMaxX - sourceMinX);
            const float height = (source.Z - sourceMinZ) / std::max(0.0001f, sourceMaxZ - sourceMinZ);
            const float centerX = (footMin.X + footMax.X) * 0.5f;
            const float centerZ = (footMin.Z + footMax.Z) * 0.5f;
            const Vector3 posed = longAxisIsX ? Vector3{centerX - shoeLength * 0.5f + along * shoeLength, footMin.Y - 0.012f + height * 0.004f,
                                                       centerZ - shoeWidth * 0.5f + across * shoeWidth}
                                              : Vector3{centerX - shoeWidth * 0.5f + across * shoeWidth, footMin.Y - 0.012f + height * 0.004f,
                                                       centerZ - shoeLength * 0.5f + along * shoeLength};
            const Vector3 lotPosition = AvatarCoordinates::ToLot(posed);
            const float worldX = tileX + lotPosition.X;
            const float worldY = tileY + lotPosition.Y;
            const float bladeDepth = camera.Depth(worldX, worldY, posed.Y + altitude);
            const Vector2 point = camera.Project(worldX, worldY, posed.Y * 40 + altitude * 40);
            Vector3 normal = camera.CameraNormal(Vector3{0, 1, 0});
            if (Base::LengthSquared(normal) > 0) normal = Base::Normalize(normal);
            const Vector2 uv = mesh->UVs[static_cast<std::size_t>(uvIndex)];
            (*vertices)[index] = Vertex{point.X, point.Y, bladeDepth, uv.X, uv.Y, normal.X, normal.Y, normal.Z};
        }
        parts.push_back(Part{mesh->Texture->Bytes, mesh->Texture->Sha1Hex, mesh->Texture->Encoding, mesh->Texture->Width, mesh->Texture->Height, vertices, false});
    };
    add("left");
    add("right");
}

namespace {
const Matrix4x4& SourceAxis() {
    static const Matrix4x4 value = [] {
        Matrix4x4 m;
        m.M11 = -1; m.M12 = 0; m.M13 = 0; m.M14 = 0;
        m.M21 = 0; m.M22 = 0; m.M23 = 1; m.M24 = 0;
        m.M31 = 0; m.M32 = 1; m.M33 = 0; m.M34 = 0;
        m.M41 = 0; m.M42 = 0; m.M43 = 0; m.M44 = 1;
        return m;
    }();
    return value;
}
}  // namespace

Vector3 AvatarSceneGeometry::SourcePositionNative(Vector3 source) { return Base::Transform(source * 3.f, SourceAxis()); }

Matrix4x4 AvatarSceneGeometry::BoneMatrix(const BonePose& bone) {
    Matrix4x4 matrix = Matrix4x4::CreateFromQuaternion(bone.WorldRotation);
    matrix.M41 = bone.WorldTranslation.X;
    matrix.M42 = bone.WorldTranslation.Y;
    matrix.M43 = bone.WorldTranslation.Z;
    return matrix;
}

Matrix4x4 AvatarSceneGeometry::SourceFrameMatrix(const std::optional<SkateFrame>& frame) {
    const auto invalid = [] { return Base::InvalidDataException("Source skate attachment frame has invalid CRES transform data"); };
    if (!frame || !frame->Translation || !frame->Rotation || frame->Translation->size() != 3 || frame->Rotation->size() != 4) throw invalid();
    for (const float value : *frame->Translation)
        if (!Base::IsFinite(value)) throw invalid();
    for (const float value : *frame->Rotation)
        if (!Base::IsFinite(value)) throw invalid();
    const auto& r = *frame->Rotation;
    const Quaternion rotation{r[0], r[1], r[2], r[3]};
    if (Base::LengthSquared(rotation) < 0.99f || Base::LengthSquared(rotation) > 1.01f)
        throw Base::InvalidDataException("Source skate attachment frame has a non-unit CRES quaternion");
    Matrix4x4 matrix = Matrix4x4::CreateFromQuaternion(Base::Normalize(rotation));
    matrix.M41 = (*frame->Translation)[0];
    matrix.M42 = (*frame->Translation)[1];
    matrix.M43 = (*frame->Translation)[2];
    return matrix;
}

const AvatarSceneGeometry::SkateAttachmentFrames& AvatarSceneGeometry::ReadSkateAttachmentFrames() {
    if (skateAttachmentFrames_) return *skateAttachmentFrames_;
    const CharacterFile* file = skins_->Find("ice-skate-attachment-frames.txt");
    if (file == nullptr) throw Base::InvalidDataException("Source skate ankle-grip frame metadata is missing in the installed pack");
    const auto content = file->Read();
    const Base::Json document = Base::Json::Parse(std::string_view(reinterpret_cast<const char*>(content.Span().data()), content.Length()));
    if (document.IsNull()) throw Base::InvalidDataException("Source skate ankle-grip frame metadata is empty");
    if (!document.IsObject()) BadJson();
    SkateAttachmentFrames metadata;
    if (const auto* version = MemberOrNull(document, "SchemaVersion")) {
        const auto value = version->IsNumber() ? version->TryInt32() : std::nullopt;
        if (!value) BadJson();
        metadata.SchemaVersion = *value;
    }
    metadata.CoordinateSystem = ReadString(MemberOrNull(document, "CoordinateSystem"));
    const auto readFrame = [](const Base::Json* value) -> std::optional<SkateFrame> {
        if (value == nullptr) return std::nullopt;
        if (!value->IsObject()) BadJson();
        SkateFrame frame;
        frame.Translation = ReadFloats(MemberOrNull(*value, "Translation"));
        frame.Rotation = ReadFloats(MemberOrNull(*value, "Rotation"));
        return frame;
    };
    if (const auto* skeletons = MemberOrNull(document, "Skeletons")) {
        if (!skeletons->IsObject()) BadJson();
        std::map<std::string, std::optional<SkateSkeletonFrames>> table;
        for (const auto& [age, skeletonValue] : skeletons->Members()) {
            if (skeletonValue.IsNull()) {
                table[age] = std::nullopt;
                continue;
            }
            if (!skeletonValue.IsObject()) BadJson();
            SkateSkeletonFrames skeleton;
            skeleton.Age = ReadString(MemberOrNull(skeletonValue, "Age"));
            if (const auto* frames = MemberOrNull(skeletonValue, "Frames")) {
                if (!frames->IsObject()) BadJson();
                std::map<std::string, std::optional<SkateSideFrame>> sides;
                for (const auto& [side, sideValue] : frames->Members()) {
                    if (sideValue.IsNull()) {
                        sides[side] = std::nullopt;
                        continue;
                    }
                    if (!sideValue.IsObject()) BadJson();
                    SkateSideFrame frame;
                    frame.SlotJoint = ReadString(MemberOrNull(sideValue, "SlotJoint"));
                    frame.Slot = readFrame(MemberOrNull(sideValue, "Slot"));
                    frame.FootJoint = ReadString(MemberOrNull(sideValue, "FootJoint"));
                    frame.Foot = readFrame(MemberOrNull(sideValue, "Foot"));
                    sides[side] = std::move(frame);
                }
                skeleton.Frames = std::move(sides);
            }
            table[age] = std::move(skeleton);
        }
        metadata.Skeletons = std::move(table);
    }
    if (metadata.SchemaVersion != 1 || !metadata.CoordinateSystem || *metadata.CoordinateSystem != "source Sims 2 CRES; Z-up")
        throw Base::InvalidDataException("Source skate ankle-grip frame metadata has an unsupported schema or coordinate system");
    if (!metadata.Skeletons) throw Base::InvalidDataException("Source skate attachment metadata has no adult/child skeleton table");
    for (const char* age : {"adult", "child"}) {
        const auto fail = [&] {
            return Base::InvalidDataException(std::string("Source skate attachment metadata has invalid ") + age + " left/right ankle-grip bindings");
        };
        const auto skeletonEntry = metadata.Skeletons->find(age);
        if (skeletonEntry == metadata.Skeletons->end() || !skeletonEntry->second) throw fail();
        const auto& skeleton = *skeletonEntry->second;
        if (!skeleton.Age || !Base::EqualsOrdinalIgnoreCase(*skeleton.Age, age) || !skeleton.Frames || skeleton.Frames->size() != 2) throw fail();
        const auto leftEntry = skeleton.Frames->find("left");
        const auto rightEntry = skeleton.Frames->find("right");
        if (leftEntry == skeleton.Frames->end() || rightEntry == skeleton.Frames->end() || !leftEntry->second || !rightEntry->second) throw fail();
        const auto& left = *leftEntry->second;
        const auto& right = *rightEntry->second;
        if (!left.Slot || !left.Foot || !right.Slot || !right.Foot || !left.SlotJoint || !right.SlotJoint || !left.FootJoint || !right.FootJoint ||
            !Base::EqualsOrdinalIgnoreCase(*left.SlotJoint, "l_ankle_grip") || !Base::EqualsOrdinalIgnoreCase(*right.SlotJoint, "r_ankle_grip") ||
            !Base::EqualsOrdinalIgnoreCase(*left.FootJoint, "L_FOOT") || !Base::EqualsOrdinalIgnoreCase(*right.FootJoint, "R_FOOT"))
            throw fail();
        (void)SourceFrameMatrix(left.Slot);
        (void)SourceFrameMatrix(left.Foot);
        (void)SourceFrameMatrix(right.Slot);
        (void)SourceFrameMatrix(right.Foot);
    }
    skateAttachmentFrames_ = std::move(metadata);
    return *skateAttachmentFrames_;
}

const std::unordered_map<std::uint32_t, AvatarSceneGeometry::HandPropBinding>& AvatarSceneGeometry::ReadHandPropBindings() {
    if (handPropBindings_) return *handPropBindings_;
    const CharacterFile* file = skins_->Find("hand-prop-attachments.txt");
    if (file == nullptr) {
        handPropBindings_.emplace();
        return *handPropBindings_;
    }
    const auto content = file->Read();
    const Base::Json manifest = Base::Json::Parse(std::string_view(reinterpret_cast<const char*>(content.Span().data()), content.Length()));
    if (manifest.IsNull()) throw Base::InvalidDataException("Hand prop attachment metadata is empty");
    if (!manifest.IsObject()) BadJson();
    int schema = 0;
    if (const auto* version = MemberOrNull(manifest, "SchemaVersion")) {
        const auto value = version->IsNumber() ? version->TryInt32() : std::nullopt;
        if (!value) BadJson();
        schema = *value;
    }
    const Base::Json* props = MemberOrNull(manifest, "Props");
    if (props != nullptr && !props->IsObject()) BadJson();
    if (schema != 1 || props == nullptr) throw Base::InvalidDataException("Hand prop attachment metadata has an unsupported schema");

    const auto parseMatrix = [](const std::optional<std::vector<float>>& values, const std::string& key, const char* label) {
        if (!values || values->size() != 12 || !std::ranges::all_of(*values, [](float v) { return Base::IsFinite(v); }))
            throw Base::InvalidDataException("Hand prop " + key + " has invalid " + label + " transform");
        const auto& v = *values;
        Matrix4x4 m;
        m.M11 = v[0]; m.M12 = v[1]; m.M13 = v[2]; m.M14 = 0.f;
        m.M21 = v[3]; m.M22 = v[4]; m.M23 = v[5]; m.M24 = 0.f;
        m.M31 = v[6]; m.M32 = v[7]; m.M33 = v[8]; m.M34 = 0.f;
        m.M41 = v[9]; m.M42 = v[10]; m.M43 = v[11]; m.M44 = 1.f;
        return m;
    };

    std::unordered_map<std::uint32_t, HandPropBinding> parsed;
    for (const auto& [rawKey, entry] : props->Members()) {
        const std::string hex = rawKey.size() >= 2 && Base::EqualsOrdinalIgnoreCase(rawKey.substr(0, 2), "0x") ? rawKey.substr(2) : rawKey;
        std::uint32_t guid = 0;
        bool valid = !hex.empty();
        for (const char c : hex) {
            const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (digit < 0 || (guid >> 28) != 0) {
                valid = false;
                break;
            }
            guid = guid << 4 | static_cast<std::uint32_t>(digit);
        }
        if (!valid) throw Base::InvalidDataException("Hand prop metadata key '" + rawKey + "' is not a valid hex GUID");
        if (entry.IsNull()) throw Base::InvalidDataException("Hand prop " + rawKey + " is missing a mesh stem or target bone");
        if (!entry.IsObject()) BadJson();
        const auto stem = ReadString(MemberOrNull(entry, "Stem"));
        const auto boneName = ReadString(MemberOrNull(entry, "Bone"));
        if (!stem || Trim(*stem).empty() || !boneName || Trim(*boneName).empty())
            throw Base::InvalidDataException("Hand prop " + rawKey + " is missing a mesh stem or target bone");
        std::string bone;
        if (Base::EqualsOrdinalIgnoreCase(*boneName, "R_HAND")) bone = "R_HAND";
        else if (Base::EqualsOrdinalIgnoreCase(*boneName, "L_HAND")) bone = "L_HAND";
        else throw Base::InvalidDataException("Hand prop " + rawKey + " names unsupported bone '" + *boneName + "'");
        HandPropBinding binding;
        binding.Stem = Trim(*stem);
        binding.Bone = bone;
        binding.AdultMatrix = parseMatrix(ReadFloats(MemberOrNull(entry, "AdultMatrix")), rawKey, "adultMatrix");
        binding.ChildMatrix = parseMatrix(ReadFloats(MemberOrNull(entry, "ChildMatrix")), rawKey, "childMatrix");
        parsed[guid] = std::move(binding);
    }
    handPropBindings_ = std::move(parsed);
    return *handPropBindings_;
}

void AvatarSceneGeometry::AddHandPropParts(XPerson* person, const std::vector<std::uint32_t>& heldPropGuids, const SkeletonInfo& skeletonInfo,
                                           const std::vector<Matrix4x4>& boneMatrices, const Matrix4x4& facingMatrix, const Matrix4x4& rootTransform,
                                           const LotCamera& camera, std::vector<Part>& parts, VertexArena* vertexArena) {
    const auto& bindings = ReadHandPropBindings();
    if (bindings.empty()) return;
    const bool isChild = PersonAgeCategory::IsChild(person);
    for (const std::uint32_t guid : heldPropGuids) {
        const auto binding = bindings.find(guid);
        if (binding == bindings.end()) continue;
        const int* handBoneIndex = skeletonInfo.IndexByNameIgnoreCase.Find(binding->second.Bone);
        if (handBoneIndex == nullptr) continue;
        const auto mesh = ReadSkateMesh(binding->second.Stem);
        const Matrix4x4& localMatrix = isChild ? binding->second.ChildMatrix : binding->second.AdultMatrix;
        const Matrix4x4 combined = localMatrix * boneMatrices.at(static_cast<std::size_t>(*handBoneIndex));
        VertexBuffer vertices = vertexArena != nullptr ? vertexArena->Rent(mesh->Corners.size()) : std::make_shared<std::vector<Vertex>>(mesh->Corners.size());
        for (std::size_t index = 0; index < mesh->Corners.size(); index++) {
            const auto [positionIndex, uvIndex, normalIndex] = mesh->Corners[index];
            const Vector3 pos = Base::Transform(mesh->Positions[static_cast<std::size_t>(positionIndex)], combined);
            Vector3 norm = Base::TransformNormal(mesh->Normals[static_cast<std::size_t>(normalIndex)], combined);
            if (Base::LengthSquared(norm) > 1e-12f) norm = Base::Normalize(norm);
            norm = Base::TransformNormal(norm, facingMatrix);
            Vector3 camNorm = camera.CameraNormal(Vector3{norm.Z, norm.Y, norm.X});
            if (Base::LengthSquared(camNorm) > 0.f) camNorm = Base::Normalize(camNorm);
            const Vector3 rootPos = Base::Transform(pos, rootTransform);
            const Vector3 lotPos = AvatarCoordinates::ToLot(rootPos);
            const Vector2 point = camera.Project(lotPos.X, lotPos.Y, rootPos.Y * 40.f);
            const float depth = camera.Depth(lotPos.X, lotPos.Y, rootPos.Y);
            const Vector2 rawUv = mesh->UVs[static_cast<std::size_t>(uvIndex)];
            (*vertices)[index] = Vertex{point.X, point.Y, depth, rawUv.X, 1.f - rawUv.Y, camNorm.X, camNorm.Y, camNorm.Z};
        }
        parts.push_back(Part{mesh->Texture->Bytes, mesh->Texture->Sha1Hex, mesh->Texture->Encoding, mesh->Texture->Width, mesh->Texture->Height, vertices, false});
    }
}

std::shared_ptr<const AvatarSceneGeometry::SkateMesh> AvatarSceneGeometry::ReadSkateMesh(const std::string& stem) {
    if (const auto* cached = skateMeshes_.Find(stem)) return *cached;
    const CharacterFile* obj = skins_->Find(stem + ".obj");
    if (obj == nullptr) throw Base::InvalidDataException("Source skate attachment mesh " + stem + ".obj is not installed in the installed pack");
    const CharacterFile* mtl = skins_->Find(stem + ".mtl");
    if (mtl == nullptr) throw Base::InvalidDataException("Source skate attachment material " + stem + ".mtl is missing");
    const auto mtlBytes = mtl->Read();
    std::optional<std::string> textureName;
    for (const std::string& line : SplitChar(AsciiString(mtlBytes.Span()), '\n')) {
        const auto fields = SplitWhitespace(Trim(line));
        if (fields.size() == 2 && Base::EqualsOrdinalIgnoreCase(fields[0], "map_Kd")) {
            textureName = fields[1];
            break;
        }
    }
    if (!textureName) throw Base::InvalidDataException("Source skate attachment material " + stem + ".mtl has no diffuse texture");
    const CharacterFile* textureFile = skins_->Find(*textureName);
    if (textureFile == nullptr) throw Base::InvalidDataException("Source skate texture " + *textureName + " is missing in the installed pack");
    const Base::Bytes textureBytes = textureFile->Read().ToArray();
    static const std::array<std::uint8_t, 8> pngSignature = {137, 80, 78, 71, 13, 10, 26, 10};
    if (Base::EqualsOrdinalIgnoreCase(textureFile->Extension(), ".png") && textureBytes.size() >= 24 &&
        std::equal(pngSignature.begin(), pngSignature.end(), textureBytes.begin())) {
        const int width = Base::BinaryPrimitives::ReadInt32BigEndian(Base::ByteSpan(textureBytes).subspan(16, 4));
        const int height = Base::BinaryPrimitives::ReadInt32BigEndian(Base::ByteSpan(textureBytes).subspan(20, 4));
        if (width < 1 || width > 4096 || height < 1 || height > 4096)
            throw Base::InvalidDataException("Source skate texture " + *textureName + " has invalid dimensions");
        auto texture = std::make_shared<TextureSource>();
        texture->Bytes = std::make_shared<const Base::Bytes>(textureBytes);
        texture->Sha1Hex = Base::Sha1::ShortHex(textureBytes);
        texture->Encoding = "png";
        texture->Width = width;
        texture->Height = height;
        texture->FileName = textureFile->Name();
        const auto objBytes = obj->Read();
        auto model = std::make_shared<const SkateMesh>(ParseSkateObj(AsciiString(objBytes.Span()), stem, texture));
        skateMeshes_.Add(stem, model);
        return model;
    }
    throw Base::InvalidDataException("Source skate texture " + *textureName + " is not a PNG");
}

AvatarSceneGeometry::SkateMesh AvatarSceneGeometry::ParseSkateObj(const std::string& source, const std::string& stem, TexturePointer texture) {
    SkateMesh mesh;
    mesh.Texture = std::move(texture);
    int lineNumber = 0;
    for (const std::string& rawLine : SplitChar(source, '\n')) {
        lineNumber++;
        const std::string line = Trim(rawLine);
        if (line.empty() || line[0] == '#') continue;
        const auto fields = SplitWhitespace(line);
        const auto number = [&](std::size_t index) {
            const auto fail = [&] { return Base::InvalidDataException("Skate OBJ " + stem + ".obj line " + std::to_string(lineNumber) + " has an invalid coordinate"); };
            if (index >= fields.size()) throw fail();
            const auto value = Base::TryParseSingle(fields[index]);
            if (!value || !Base::IsFinite(*value) || std::fabs(*value) > 1000) throw fail();
            return *value;
        };
        if (fields[0] == "v") {
            const float x = number(1), y = number(2), z = number(3);
            mesh.Positions.push_back({x, y, z});
        } else if (fields[0] == "vt") {
            const float x = number(1), y = number(2);
            mesh.UVs.push_back({x, y});
        } else if (fields[0] == "vn") {
            const float x = number(1), y = number(2), z = number(3);
            mesh.Normals.push_back({x, y, z});
        } else if (fields[0] == "f") {
            if (fields.size() != 4) throw Base::InvalidDataException("Skate OBJ " + stem + ".obj line " + std::to_string(lineNumber) + " is not a triangle");
            for (std::size_t corner = 1; corner <= 3; corner++) {
                const auto indexes = SplitChar(fields[corner], '/');
                const auto fail = [&] { return Base::InvalidDataException("Skate OBJ " + stem + ".obj line " + std::to_string(lineNumber) + " has an invalid face index"); };
                if (indexes.size() != 3) throw fail();
                const auto p = TryParseDigits(indexes[0]);
                const auto uv = TryParseDigits(indexes[1]);
                const auto n = TryParseDigits(indexes[2]);
                if (!p || !uv || !n || *p < 1 || *p > static_cast<int>(mesh.Positions.size()) || *uv < 1 || *uv > static_cast<int>(mesh.UVs.size()) ||
                    *n < 1 || *n > static_cast<int>(mesh.Normals.size()))
                    throw fail();
                mesh.Corners.emplace_back(*p - 1, *uv - 1, *n - 1);
            }
        }
        if (mesh.Positions.size() > 10'000 || mesh.UVs.size() > 10'000 || mesh.Normals.size() > 10'000 || mesh.Corners.size() > 60'000)
            throw Base::InvalidDataException("Source skate mesh " + stem + ".obj exceeds the native scene limits");
    }
    if (mesh.Positions.empty() || mesh.UVs.empty() || mesh.Normals.empty() || mesh.Corners.empty() || mesh.Corners.size() % 3 != 0)
        throw Base::InvalidDataException("Source skate mesh " + stem + ".obj has incomplete geometry");
    return mesh;
}

const CharacterFile& AvatarSceneGeometry::Find(const CharacterSearchPath& path, const std::string& name, const std::vector<std::string>& extensions) {
    const std::string stem = Base::Path::GetFileName(Trim(name));
    if (Base::Path::HasExtension(stem))
        if (const CharacterFile* exact = path.Find(stem)) return *exact;
    for (const auto& extension : extensions)
        if (const CharacterFile* found = path.Find(stem + extension)) return *found;
    if (Base::Path::HasExtension(stem)) {
        const std::string ext = Base::Path::GetExtension(stem);
        if (std::ranges::any_of(extensions, [&](const std::string& candidate) { return Base::EqualsOrdinalIgnoreCase(candidate, ext); })) {
            const std::string withoutExt = Base::Path::GetFileNameWithoutExtension(stem);
            for (const auto& extension : extensions)
                if (const CharacterFile* alt = path.Find(withoutExt + extension)) return *alt;
        }
    }
    throw Base::InvalidDataException("Avatar resource " + name + " is missing from the original search path");
}

std::string AvatarSceneGeometry::NormalizeAppearance(const std::string& name) {
    const std::string trimmed = Trim(name);
    for (const char* suffix : {".cmx.bcf", ".apr", ".bcf", ".cmx"})
        if (EndsWithIgnoreCase(trimmed, suffix)) return trimmed.substr(0, trimmed.size() - std::char_traits<char>::length(suffix));
    return trimmed;
}

}  // namespace SimsSimulation
