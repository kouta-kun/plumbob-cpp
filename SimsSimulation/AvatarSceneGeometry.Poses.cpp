// AvatarSceneGeometry.cs, slice 2: person state accessors, body strings, head seek registrations, animation poses,
// anchor bone positions, locomotion strides and skeleton selection.
#include <algorithm>
#include <cmath>

#include "Base/Exceptions.hpp"
#include "Base/Number.hpp"
#include "Base/Path.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "SimsEngine/World/MaterialFiles.hpp"
#include "SimsSimulation/AvatarSceneGeometry.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Content;
using namespace SimsEngine::Formats;
using namespace SimsEngine::Simulation;
using SimsEngine::Character::BonePose;
using SimsEngine::Character::Pose;
using SimsEngine::Character::PoseBuffer;
using SimsEngine::Character::PoseList;
using Base::Matrix4x4;
using Base::Vector3;

namespace {

bool IsBlank(const std::string& text) { return Base::Trim(text).empty(); }

// [ThreadStatic] s_poseScratch: one destination array per bone count.
PoseBuffer PoseScratch(int count) {
    static thread_local std::map<int, PoseBuffer> scratch;
    auto& pose = scratch[count];
    if (!pose) pose = std::make_shared<std::vector<BonePose>>(static_cast<std::size_t>(count));
    return pose;
}

}  // namespace

std::optional<Vector3> AvatarSceneGeometry::SlotAttachmentPosition(XPerson* person, int hierarchySlot) {
    switch (hierarchySlot) {
        case 1:
        case 5: return HandPosition(person);
        case 2: return HeadPosition(person);
        case 3: {
            const auto pelvis = PelvisPosition(person);
            return pelvis ? pelvis : LeftHandPosition(person);
        }
        case 4: return HeadAttachmentPosition(person);
        default: return std::nullopt;
    }
}

std::optional<AvatarSceneGeometry::CensorBounds> AvatarSceneGeometry::Censor(XPerson* person) {
    const auto* state = TryStateFor(person);
    return state != nullptr ? state->Censor : std::nullopt;
}

std::optional<float> AvatarSceneGeometry::RootDirection(XPerson* person) {
    const auto* state = TryStateFor(person);
    return state != nullptr ? state->AvatarRootDirection : std::nullopt;
}

Vector3 AvatarSceneGeometry::RootPosition(XPerson* person) {
    const auto* state = TryStateFor(person);
    if (state != nullptr && state->AvatarRootPosition) return *state->AvatarRootPosition;
    throw Base::InvalidOperationException("Sim " + std::to_string(person->Id) + " avatar root position was not prepared");
}

std::optional<std::vector<std::string>> AvatarSceneGeometry::ReadBodyStrings(XPerson* person) {
    ObjectRegistry::Entry objectEntry;
    if (person->TypeRecord) objectEntry = registry_->Find(static_cast<std::uint32_t>(person->TypeRecord->Key));
    const std::uint16_t stringsId = objectEntry ? objectEntry->Definition[ObjdField::BodyStringsId] : 0;
    if (stringsId == 0) return std::nullopt;
    const auto key = std::make_pair(objectEntry->File.get(), stringsId);
    if (const auto cached = bodyStringsCache_.find(key); cached != bodyStringsCache_.end()) return cached->second;
    const IffChunk* bodyChunk = objectEntry->File->Find(ResourceType::Str, stringsId);
    if (bodyChunk == nullptr) return std::nullopt;
    auto parsed = StringTable::Read(*objectEntry->File, *bodyChunk).ForLanguage(1);
    bodyStringsCache_[key] = parsed;
    return parsed;
}

Base::Dictionary<std::string, std::string, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual> AvatarSceneGeometry::BuildTextureStemMap() {
    Base::Dictionary<std::string, std::string, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual> map;
    for (const auto& file : textures_->Files()) {
        const std::string stem = Base::Path::GetFileNameWithoutExtension(file.Name());
        if (!stem.empty()) map.TryAdd(SimsEngine::World::MaterialFiles::ToLowerInvariant(stem), stem);
    }
    return map;
}

void AvatarSceneGeometry::ClearHeadSeekRegistrations(XPerson* person) {
    if (auto* state = TryStateFor(person)) {
        state->HeadSeekRegistration.reset();
        state->HeadFakeRegistration.reset();
    }
    person->AnimatorHeadSeekRegistrationsAvailable = false;
}

void AvatarSceneGeometry::CacheHeadSeekRegistrations(XPerson* person, const PoseList& pose, const SkeletonInfo& skeletonInfo,
                                                     const std::optional<std::vector<std::string>>& values, const Matrix4x4& rootTransform) {
    ClearHeadSeekRegistrations(person);
    if (!values || values->size() <= 4) return;

    auto& state = StateFor(person);
    const auto registration = [&](const std::string& boneName, const std::optional<std::string>& suffix) -> std::optional<Vector3> {
        const auto found = skeletonInfo.IndexByNameOrdinal.find(boneName);
        if (found == skeletonInfo.IndexByNameOrdinal.end()) return std::nullopt;
        const Vector3 position = Pose::RegistrationTranslation(pose->at(static_cast<std::size_t>(found->second)), suffix);
        return Base::Transform(position, rootTransform);
    };
    const auto actor = registration((*values)[3], (*values)[4]);
    state.HeadSeekRegistration = actor;
    const auto headFake = registration((*values)[3], std::string("HeadFake"));
    state.HeadFakeRegistration = headFake;
    person->AnimatorHeadSeekRegistrationsAvailable = actor.has_value() && headFake.has_value();
}

PoseList AvatarSceneGeometry::AnimationPose(XPerson* person, const Skeleton& skeleton, float subTickAlpha) {
    PoseList pose = Pose::BindPose(skeleton);
    for (const auto& practice : person->GetAnimationPracticeApplicationOrder()) {
        const AvatarAnimationPlayback& playback = *practice;
        const auto source = ResolveAnimation(playback.Clip->Name);
        if (!source)
            throw Base::InvalidDataException("Sim " + std::to_string(person->Id) + " is playing " + playback.Clip->Name +
                                             ", but its original animation curves are not installed");
        float sampleFrame = playback.Frame;
        if (subTickAlpha > 0.f && !playback.EndReached && playback.InterpolatePose && playback.Clip->DurationMilliseconds > 0.f &&
            playback.Clip->FrameCount > 0) {
            const float frameCount = static_cast<float>(playback.Clip->FrameCount);
            sampleFrame += (subTickAlpha * 42.f * playback.PracticeScale / playback.Clip->DurationMilliseconds) * frameCount;
            if (playback.Loop) {
                sampleFrame = std::fmod(sampleFrame, frameCount);
                if (sampleFrame < 0.f) sampleFrame += frameCount;
            } else {
                sampleFrame = std::clamp(sampleFrame, 0.f, std::max(0.f, frameCount - 1.f));
            }
        }
        const float weight = playback.EvaluatePracticeWeight(person->AnimatorMilliseconds, subTickAlpha);
        pose = Pose::Sample(skeleton, *source->Animation, *source->Curves.Decode(), sampleFrame, pose, weight, playback.Loop, playback.InterpolatePose,
                            playback.AllowUnblendedOverride, PoseScratch(static_cast<int>(skeleton.Bones.size())));
    }
    return pose;
}

std::optional<Vector3> AvatarSceneGeometry::ResolveAnchorBoneAvatarPosition(XPerson* person, const std::string& boneName) {
    std::scoped_lock guard(instanceLock_);
    return ResolveAnchorBoneAvatarPositionCore(person, boneName);
}

std::optional<Vector3> AvatarSceneGeometry::ResolveAnchorBoneAvatarPositionCore(XPerson* person, const std::string& boneName) {
    if (IsBlank(boneName)) return std::nullopt;
    const std::optional<PersonCharacter>& characterSource = person->PresentationCharacter ? person->PresentationCharacter : person->SavedCharacter;
    if (!characterSource) return std::nullopt;
    const PersonCharacter& character = *characterSource;
    if (person->AnimationPlayback && !ResolveAnimation(person->AnimationPlayback->Clip->Name)) return std::nullopt;

    std::vector<Pair> effectiveParts = character.Parts;
    while (effectiveParts.size() < 5) effectiveParts.emplace_back("NONE", "");

    const EffectiveParts resolved = ResolveEffectiveParts(person, effectiveParts);
    const std::string bodyName = NormalizeAppearance(resolved.Body.first);

    const auto resolveAppearance = [&](const std::string& name) -> std::optional<AppearanceSource> {
        if (IsBlank(name) || Base::EqualsOrdinalIgnoreCase(name, "NONE")) return std::nullopt;
        if (const auto* source = appearances_.Find(name)) return *source;
        if (name.starts_with('b')) {
            const auto bodyFallback = BodyFallback(name);
            if (!bodyFallback) return std::nullopt;
            const auto* found = appearances_.Find(*bodyFallback);
            return found != nullptr ? std::optional<AppearanceSource>(*found) : std::nullopt;
        }
        return name.starts_with('c') ? HeadFallback(name) : std::nullopt;
    };

    auto body = resolveAppearance(bodyName);
    if (!body) {
        const auto fallbackBody = BodyFallbackByMarker(PersonFallbackMarker(person));
        if (fallbackBody) {
            if (const auto* found = appearances_.Find(*fallbackBody)) body = *found;
        }
        if (!body) return std::nullopt;
    }

    try {
        std::vector<AppearanceSource> sourceList{*body};
        for (const std::string* name : {&resolved.LeftHand.first, &resolved.RightHand.first, &resolved.Head.first}) {
            if (IsBlank(*name) || Base::EqualsOrdinalIgnoreCase(*name, "NONE")) continue;
            const auto source = resolveAppearance(NormalizeAppearance(*name));
            if (source) sourceList.push_back(*source);
        }
        std::unordered_set<std::string> requiredBones;
        for (const auto& source : sourceList) {
            for (const auto& binding : source.Appearance->Bindings) {
                try {
                    const Mesh& mesh = ReadMesh(source.Path, binding.Mesh);
                    requiredBones.insert(mesh.Bones.begin(), mesh.Bones.end());
                } catch (const Base::InvalidDataException&) {
                }
            }
        }
        const Skeleton& skeleton = SelectSkeleton(*body, requiredBones, person);
        const SkeletonInfo& skeletonInfo = GetSkeletonInfo(skeleton);
        const int* boneIndex = skeletonInfo.IndexByNameIgnoreCase.Find(boneName);
        if (boneIndex == nullptr) return std::nullopt;

        PoseList pose = Pose::BindPose(skeleton);
        for (const auto& practice : person->GetAnimationPracticeApplicationOrder()) {
            const auto animSource = ResolveAnimation(practice->Clip->Name);
            if (!animSource) continue;
            const float weight = practice->EvaluatePracticeWeight(person->AnimatorMilliseconds);
            pose = Pose::Sample(skeleton, *animSource->Animation, *animSource->Curves.Decode(), practice->Frame, pose, weight, practice->Loop,
                                practice->InterpolatePose, practice->AllowUnblendedOverride);
        }
        return pose->at(static_cast<std::size_t>(*boneIndex)).WorldTranslation;
    } catch (const Base::InvalidDataException&) {
        return std::nullopt;
    }
}

std::optional<std::pair<float, float>> AvatarSceneGeometry::LocomotionStrides(XPerson* person, const std::string& animationName) {
    std::scoped_lock guard(instanceLock_);
    return LocomotionStridesCore(person, animationName);
}

std::optional<std::pair<float, float>> AvatarSceneGeometry::LocomotionStridesCore(XPerson* person, const std::string& animationName) {
    const std::optional<PersonCharacter>& characterSource = person->PresentationCharacter ? person->PresentationCharacter : person->SavedCharacter;
    if (!characterSource || characterSource->Parts.size() != 5) return std::nullopt;
    const PersonCharacter& character = *characterSource;
    const auto animationSource = ResolveAnimation(animationName);
    if (!animationSource) return std::nullopt;

    const EffectiveParts resolved = ResolveEffectiveParts(person, character.Parts);
    const std::string bodyName = NormalizeAppearance(resolved.Body.first);
    const auto resolveAppearance = [&](const std::string& name) -> std::optional<AppearanceSource> {
        if (const auto* source = appearances_.Find(name)) return *source;
        if (name.starts_with('b')) {
            const auto bodyFallback = BodyFallback(name);
            if (!bodyFallback) return std::nullopt;
            const auto* found = appearances_.Find(*bodyFallback);
            return found != nullptr ? std::optional<AppearanceSource>(*found) : std::nullopt;
        }
        return name.starts_with('c') ? HeadFallback(name) : std::nullopt;
    };
    const auto body = resolveAppearance(bodyName);
    if (!body) return std::nullopt;

    try {
        std::vector<AppearanceSource> sourceList{*body};
        for (const std::string* name : {&resolved.LeftHand.first, &resolved.RightHand.first, &resolved.Head.first}) {
            if (IsBlank(*name) || Base::EqualsOrdinalIgnoreCase(*name, "NONE")) continue;
            const std::string normalized = NormalizeAppearance(*name);
            const auto source = resolveAppearance(normalized);
            if (!source && !normalized.starts_with('h')) return std::nullopt;
            if (source) sourceList.push_back(*source);
        }
        std::unordered_set<std::string> requiredBones;
        for (const auto& source : sourceList)
            for (const auto& binding : source.Appearance->Bindings) {
                const Mesh& mesh = ReadMesh(source.Path, binding.Mesh);
                requiredBones.insert(mesh.Bones.begin(), mesh.Bones.end());
            }
        const Skeleton& skeleton = SelectSkeleton(*body, requiredBones, person);
        const auto locomotionMarker = [&](const std::string& value) -> std::optional<AvatarAnimationMarker> {
            const auto tag = animationSource->Animation->FindTagTime("anchor", value);
            if (!tag) return std::nullopt;
            return AvatarAnimationMarker{static_cast<float>(tag->first) / animationSource->Animation->Floats.at(0), tag->second};
        };
        const auto markerOne = locomotionMarker("1");
        const auto markerTwo = locomotionMarker("2");
        if (!markerOne || markerOne->Bone.empty() || !markerTwo || markerTwo->Bone.empty()) return std::nullopt;
        const int frameCount = animationSource->Animation->PlaybackFrameCount();
        if (frameCount <= 0) return std::nullopt;
        const auto strides = Pose::LocomotionStrides(skeleton, *animationSource->Animation, *animationSource->Curves.Decode(),
                                                     markerOne->NormalizedTime * static_cast<float>(frameCount), markerOne->Bone,
                                                     markerTwo->NormalizedTime * static_cast<float>(frameCount), markerTwo->Bone);
        return std::make_pair(strides.MarkerOneStride, strides.MarkerTwoStride);
    } catch (const Base::InvalidDataException&) {
        return std::nullopt;
    }
}

const Skeleton& AvatarSceneGeometry::SelectSkeleton(const AppearanceSource& body, const std::unordered_set<std::string>& requiredBones, XPerson* person) {
    const std::string bodyAppearanceCategory = Category(body.Appearance->Name);
    const bool isChildAppearance = bodyAppearanceCategory == "mc" || bodyAppearanceCategory == "fc" || bodyAppearanceCategory == "uc" ||
                                   Base::ToUpperInvariant(body.Appearance->Name).find("CHD_") != std::string::npos;
    const auto bodyStrings = ReadBodyStrings(person);
    const std::string bodySkeleton = bodyStrings && !bodyStrings->empty() ? std::string(Base::Trim((*bodyStrings)[0])) : std::string();
    const int mode = person->AnimatorBodyStringMode;
    const int gender = (*person)[PersonData::Gender];
    const bool isPet = mode >= 2 || (gender & 6) != 0;
    std::string preferred;
    if (!isPet && (PersonAgeCategory::IsChild(person) || isChildAppearance)) preferred = "child";
    else if (!IsBlank(bodySkeleton)) preferred = bodySkeleton;
    else if (mode == 2 || mode == 3 || (gender & 2) != 0) preferred = "dog";
    else if (mode == 4 || mode == 5 || (gender & 4) != 0) preferred = "kat";
    else preferred = "adult";

    const Skeleton* bestSkeleton = nullptr;
    bool bestPreferred = false;
    int bestCoverage = -1;
    static thread_local std::unordered_set<std::string> seenBodySignatures;
    bool haveSeen = false;
    if (!body.Data->Skeletons.empty()) {
        haveSeen = true;
        seenBodySignatures.clear();
    }
    const auto evaluateCandidate = [&](const SkeletonInfo& info) {
        for (const auto& required : requiredBones)
            if (!info.BoneSet.contains(required)) return;
        const bool isPreferred = Base::EqualsOrdinalIgnoreCase(info.Data->Name, preferred);
        if (bestSkeleton != nullptr && bestPreferred && !isPreferred) return;
        int coverage = 0;
        for (const auto& bone : info.Data->Bones)
            if (requiredBones.contains(bone.Name)) coverage++;
        if (bestSkeleton == nullptr || (isPreferred && !bestPreferred) || coverage > bestCoverage) {
            bestSkeleton = info.Data;
            bestPreferred = isPreferred;
            bestCoverage = coverage;
        }
    };
    for (const auto& skeleton : body.Data->Skeletons) {
        const SkeletonInfo& info = GetSkeletonInfo(skeleton);
        if (!seenBodySignatures.insert(info.Signature).second) continue;
        evaluateCandidate(info);
    }
    for (const SkeletonInfo* info : uniqueSkeletons_) {
        if (haveSeen && seenBodySignatures.contains(info->Signature)) continue;
        evaluateCandidate(*info);
    }
    if (bestSkeleton == nullptr)
        throw Base::InvalidDataException("No installed avatar skeleton covers Sim " + std::to_string(person->Id) + "'s saved mesh bones");
    return *bestSkeleton;
}

}  // namespace SimsSimulation
