// AvatarSceneGeometry.cs, slice 3: the avatar root transform, category suit lookup and the special outfit templates.
#include <algorithm>
#include <cmath>
#include <limits>

#include "Base/FloatClass.hpp"
#include "Base/Exceptions.hpp"
#include "Base/Number.hpp"
#include "Base/Path.hpp"
#include "SimsEngine/Character/AvatarDirection.hpp"
#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/World/MaterialFiles.hpp"
#include "SimsSimulation/AvatarCoordinates.hpp"
#include "SimsSimulation/AvatarSceneGeometry.hpp"
#include "SimsSimulation/EntityTransform.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Content;
using namespace SimsEngine::Formats;
using namespace SimsEngine::Simulation;
using SimsEngine::Character::AvatarDirection;
using Base::Vector3;

namespace {

std::string Lower(const std::string& text) { return SimsEngine::World::MaterialFiles::ToLowerInvariant(text); }
bool IsDigit(char c) { return c >= '0' && c <= '9'; }

std::string StripComment(const std::string& value) {
    const auto semicolon = value.find(';');
    return std::string(Base::Trim(semicolon != std::string::npos ? std::string_view(value).substr(0, semicolon) : std::string_view(value)));
}

}  // namespace

AvatarSceneGeometry::RootTransform AvatarSceneGeometry::PrepareRootTransform(
    XPerson* person, int level, const std::function<float(float, float)>& elevation, const LotCamera& camera, std::vector<PosedHeadMesh>* headMeshes,
    const std::optional<Vector3>& attachmentRoot, std::optional<float> inheritedRootDirection, float subTickAlpha, std::int64_t updates) {
    (void)camera;
    const auto& route = person->NativeRoute;
    float rootFtileX = (person->AnimatorRootX && Base::IsFinite(*person->AnimatorRootX)
                            ? *person->AnimatorRootX
                            : route && Base::IsFinite(route->MotionX) ? route->MotionX : static_cast<float>(person->Position.X)) +
                       person->AnimatorDisplacementX;
    float rootFtileY = (person->AnimatorRootY && Base::IsFinite(*person->AnimatorRootY)
                            ? *person->AnimatorRootY
                            : route && Base::IsFinite(route->MotionY) ? route->MotionY : static_cast<float>(person->Position.Y)) +
                       person->AnimatorDisplacementY;
    const float baseRootDirection = AvatarDirection::RootDirection(person->AnimatorRootDirection, (*person)[ObjectData::Direction],
                                                                   person->AnimatorDisplacementDirection, inheritedRootDirection);
    float rootDirection = baseRootDirection;
    PersonGeometryState& rootState = StateFor(person);
    if (headMeshes == nullptr && updates > 0) {
        const int controlState = person->AnimatorControlState;
        TickRoot lastRoot = rootState.LastTickRoot;
        if (lastRoot.Updates != updates) {
            if (lastRoot.Updates > 0) rootState.PrevTickRoot = lastRoot;
            lastRoot = TickRoot{updates, rootFtileX, rootFtileY, baseRootDirection, level, controlState};
            rootState.LastTickRoot = lastRoot;
        }
        const TickRoot prevRoot = rootState.PrevTickRoot;
        const bool hasPrevRoot = prevRoot.Updates > 0 && prevRoot.Level == level && prevRoot.Updates == updates - 1;
        if (subTickAlpha > 0.f && route && person->AnimationPlayback && person->AnimationPlayback->RouteDriven) {
            const auto& subRoute = *route;
            const auto& playback = *person->AnimationPlayback;
            const auto samples = playback.Clip->StandardRootMotionSamples();
            const int sampleCount = samples ? static_cast<int>(samples->size()) : 0;
            if ((controlState == 4 || controlState == 5) && sampleCount > 0 && playback.Clip->DurationMilliseconds > 0.f) {
                const float turnScale = subRoute.TurnRootPracticeScale ? *subRoute.TurnRootPracticeScale : person->AnimatorWalkingScale;
                const float subFrame = std::min(static_cast<float>(sampleCount),
                                                subRoute.MotionPracticeFrame + static_cast<float>(sampleCount) *
                                                    (subTickAlpha * 42.f * std::fabs(turnScale) / playback.Clip->DurationMilliseconds));
                const float phase = std::clamp(subFrame / static_cast<float>(sampleCount), 0.f, 1.f);
                if (subRoute.TurnRootOriginX && subRoute.TurnRootOriginY && subRoute.TurnRootTargetX && subRoute.TurnRootTargetY) {
                    const float ox = *subRoute.TurnRootOriginX, oy = *subRoute.TurnRootOriginY;
                    const float tx = *subRoute.TurnRootTargetX, ty = *subRoute.TurnRootTargetY;
                    rootFtileX = ox + (tx - ox) * phase + person->AnimatorDisplacementX;
                    rootFtileY = oy + (ty - oy) * phase + person->AnimatorDisplacementY;
                }
                if (!inheritedRootDirection && subRoute.TurnRootStartDirection && subRoute.TurnRootPracticeDirection) {
                    const float sd = *subRoute.TurnRootStartDirection, pd = *subRoute.TurnRootPracticeDirection;
                    rootDirection = AvatarDirection::Wrap(sd + (pd - sd) * phase + person->AnimatorDisplacementDirection);
                }
            } else if ((controlState == 6 || controlState == 11) && sampleCount > 0 && playback.Clip->DurationMilliseconds > 0.f &&
                       subRoute.StartRootOriginX && subRoute.StartRootOriginY && subRoute.StartRootTargetX && subRoute.StartRootTargetY) {
                const float sx = *subRoute.StartRootOriginX, sy = *subRoute.StartRootOriginY;
                const float stx = *subRoute.StartRootTargetX, sty = *subRoute.StartRootTargetY;
                const float startScale = std::fabs(person->AnimatorWalkingScale);
                const float subFrame = std::min(static_cast<float>(sampleCount),
                                                subRoute.MotionPracticeFrame + static_cast<float>(sampleCount) *
                                                    (subTickAlpha * 42.f * startScale / playback.Clip->DurationMilliseconds));
                const float phase = std::clamp(subFrame / static_cast<float>(sampleCount), 0.f, 1.f);
                rootFtileX = sx + (stx - sx) * phase + person->AnimatorDisplacementX;
                rootFtileY = sy + (sty - sy) * phase + person->AnimatorDisplacementY;
            } else if ((controlState == 9 || controlState == 10) && subRoute.AnimatorFollowState == 1 && !subRoute.TransitionTargetX) {
                const bool hasTarget = subRoute.MotionTargetX != std::numeric_limits<int>::min() && subRoute.MotionTargetY != std::numeric_limits<int>::min();
                float stepX = person->AnimatorProjectedRootStepX;
                float stepY = person->AnimatorProjectedRootStepY;
                float stepSq = stepX * stepX + stepY * stepY;
                // `stepSq is <= 0.0001f or >= 16f && hasPrevRoot && prevRoot.ControlState is 9 or 10`
                if ((stepSq <= 0.0001f || stepSq >= 16.f) && hasPrevRoot && (prevRoot.ControlState == 9 || prevRoot.ControlState == 10)) {
                    stepX = lastRoot.RootX - prevRoot.RootX;
                    stepY = lastRoot.RootY - prevRoot.RootY;
                    stepSq = stepX * stepX + stepY * stepY;
                }
                if (stepSq > 0.0001f && stepSq < 16.f) {
                    const float speed = std::sqrt(stepSq);
                    float maxMove = speed * subTickAlpha;
                    if (hasTarget && subRoute.MotionTargetIsDestination) {
                        const float remX = static_cast<float>(subRoute.MotionTargetX) - lastRoot.RootX;
                        const float remY = static_cast<float>(subRoute.MotionTargetY) - lastRoot.RootY;
                        maxMove = std::min(maxMove, std::sqrt(remX * remX + remY * remY));
                    }
                    rootFtileX = lastRoot.RootX + (stepX / speed) * maxMove;
                    rootFtileY = lastRoot.RootY + (stepY / speed) * maxMove;
                } else if (hasTarget && playback.Clip->DurationMilliseconds > 0.f && playback.Clip->StandardDistance > 0.f) {
                    const float toTargetX = static_cast<float>(subRoute.MotionTargetX) - lastRoot.RootX;
                    const float toTargetY = static_cast<float>(subRoute.MotionTargetY) - lastRoot.RootY;
                    const float toTargetSq = toTargetX * toTargetX + toTargetY * toTargetY;
                    if (toTargetSq > 0.0001f) {
                        const float nominalStep = playback.Clip->StandardDistance * (16.f / 3.f) *
                                                  (42.f * std::fabs(playback.PracticeScale) / playback.Clip->DurationMilliseconds);
                        const float dist = std::sqrt(toTargetSq);
                        const float move = std::min(nominalStep * subTickAlpha, dist);
                        rootFtileX = lastRoot.RootX + (toTargetX / dist) * move;
                        rootFtileY = lastRoot.RootY + (toTargetY / dist) * move;
                    }
                }

                if (!inheritedRootDirection && hasPrevRoot && (prevRoot.ControlState == 9 || prevRoot.ControlState == 10) && !subRoute.EndFollowPending) {
                    const float angVel = AvatarDirection::ShortestDelta(prevRoot.RootDirection, lastRoot.RootDirection);
                    const float magnitude = std::fabs(angVel);
                    if (magnitude > 0.0001f && magnitude <= 0.35f) {
                        float delta = angVel * subTickAlpha;
                        if (stepSq > 0.0001f) {
                            const float targetHeading = AvatarDirection::Toward(stepX, stepY);
                            const float remaining = AvatarDirection::ShortestDelta(lastRoot.RootDirection, targetHeading);
                            if (angVel * remaining > 0.f && std::fabs(delta) > std::fabs(remaining)) delta = remaining;
                            else if (angVel * remaining <= 0.f) delta = 0.f;
                        }
                        rootDirection = AvatarDirection::Wrap(lastRoot.RootDirection + delta);
                    }
                }
            }
        }
    }
    float tileX = rootFtileX / 16.f;
    float tileY = rootFtileY / 16.f;
    const int levelDelta = LotGeometry::Elevation(level);
    float sampledElevation;
    if (!attachmentRoot) {
        const float fx0 = std::floor(rootFtileX);
        const float fy0 = std::floor(rootFtileY);
        const float tx = rootFtileX - fx0;
        const float ty = rootFtileY - fy0;
        const float e00 = elevation(fx0 / 16.f, fy0 / 16.f);
        const float e10 = elevation((fx0 + 1.f) / 16.f, fy0 / 16.f);
        const float e01 = elevation(fx0 / 16.f, (fy0 + 1.f) / 16.f);
        const float e11 = elevation((fx0 + 1.f) / 16.f, (fy0 + 1.f) / 16.f);
        const float e0 = e00 + (e10 - e00) * tx;
        const float e1 = e01 + (e11 - e01) * tx;
        sampledElevation = e0 + (e1 - e0) * ty;
    } else {
        const float sampleX = AvatarCoordinates::ElevationSample(rootFtileX);
        const float sampleY = AvatarCoordinates::ElevationSample(rootFtileY);
        sampledElevation = elevation(sampleX, sampleY);
    }
    float altitude = sampledElevation / 40.f + static_cast<float>(levelDelta) * EntityTransform::StoryHeight;
    if (attachmentRoot) {
        tileX = attachmentRoot->X;
        tileY = attachmentRoot->Y;
        altitude = attachmentRoot->Z;
    }
    rootState.AvatarRootPosition = Vector3{tileX, tileY, altitude};
    rootState.AvatarRootDirection = rootDirection;
    return {tileX, tileY, altitude, rootDirection};
}

std::optional<std::string> AvatarSceneGeometry::ResolveCategorySuit(const std::optional<std::vector<std::string>>& values, int index, char category,
                                                                    bool female, bool child, std::optional<int> fallbackIndex) {
    if (!values) return std::nullopt;
    const int count = static_cast<int>(values->size());
    std::string existing = count > index ? StripComment((*values)[static_cast<std::size_t>(index)]) : std::string();
    if (Base::EqualsOrdinalIgnoreCase(existing, "ADDED") || !FitsWearer(existing, category, female, child)) existing.clear();
    if (existing.empty() && fallbackIndex && count > *fallbackIndex) {
        existing = StripComment((*values)[static_cast<std::size_t>(*fallbackIndex)]);
        if (Base::EqualsOrdinalIgnoreCase(existing, "ADDED")) existing.clear();
    }
    if (!existing.empty()) return existing;
    if (count <= 14 || count <= 1) return std::nullopt;

    std::string avatarType = Lower(StripComment((*values)[1]));
    if (avatarType.size() <= 4) return std::nullopt;
    avatarType = avatarType.substr(4);
    const auto separator = avatarType.find('_');
    if (separator != std::string::npos) avatarType = avatarType.substr(0, separator);
    const std::string skin = Lower(StripComment((*values)[14]));
    if (avatarType.empty() || skin.empty()) return std::nullopt;
    std::vector<std::string> texturesByPrefix;
    for (const auto& file : textures_->Files()) texturesByPrefix.push_back(Lower(Base::Path::GetFileNameWithoutExtension(file.Name())));

    for (const auto& [name, source] : appearances_) {
        const std::string candidate = Lower(name);
        if (candidate.size() < 5 || candidate[0] != category || !IsDigit(candidate[1]) || !IsDigit(candidate[2]) || !IsDigit(candidate[3])) continue;
        const auto underscore = candidate.find('_');
        std::string candidateType = candidate.substr(4, (underscore == std::string::npos ? candidate.size() : underscore) - 4);
        if (candidateType.ends_with("lgt") || candidateType.ends_with("med") || candidateType.ends_with("drk"))
            candidateType = candidateType.substr(0, candidateType.size() - 3);
        if (candidateType != avatarType) continue;
        std::size_t idEnd = candidate.find('_');
        if (idEnd == std::string::npos) idEnd = candidate.size();
        const std::string prefix = candidate.substr(0, idEnd) + skin;
        for (const auto& item : texturesByPrefix)
            if (item.starts_with(prefix)) return candidate + ",BODY=" + item;
    }
    return std::nullopt;
}

bool AvatarSceneGeometry::FitsWearer(const std::string& suit, char category, bool female, bool child) {
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; };
    if (suit.size() < 6 || lower(suit[0]) != category || !IsDigit(suit[1]) || !IsDigit(suit[2]) || !IsDigit(suit[3])) return true;
    const char gender = lower(suit[4]);
    const char age = lower(suit[5]);
    return (gender == 'u' || gender == (female ? 'f' : 'm')) && age == (child ? 'c' : 'a');
}

std::optional<std::string> AvatarSceneGeometry::ResolveSimCategorySuit(XPerson* person, char categoryPrefix, int bodyStringIndex) {
    const char lowerCategory = categoryPrefix >= 'A' && categoryPrefix <= 'Z' ? static_cast<char>(categoryPrefix + 32) : categoryPrefix;
    const auto values = ReadBodyStrings(person);
    const bool child = PersonAgeCategory::IsChild(person);
    const bool female = (*person)[PersonData::Gender] != 0;
    if (const auto resolved = ResolveCategorySuit(values, bodyStringIndex, lowerCategory, female, child); resolved && !resolved->empty()) return resolved;
    const std::string prefix = child ? (female ? "fc" : "mc") : (female ? "fa" : "ma");
    std::string skin = "lgt";
    if (values && values->size() > 14) {
        const std::string& raw = (*values)[14];
        const auto semicolon = raw.find(';');
        skin = Lower(std::string(Base::Trim(std::string_view(raw).substr(0, semicolon))));
    }
    if (skin.empty()) skin = "lgt";
    std::vector<std::string> texturesByPrefix;
    for (const auto& file : textures_->Files()) texturesByPrefix.push_back(Lower(Base::Path::GetFileNameWithoutExtension(file.Name())));
    for (const auto& [name, source] : appearances_) {
        const std::string candidate = Lower(name);
        if (candidate.size() < 6 || candidate[0] != lowerCategory || !IsDigit(candidate[1]) || !IsDigit(candidate[2]) || !IsDigit(candidate[3])) continue;
        if (!candidate.substr(4).starts_with(prefix)) continue;
        const auto idEnd = candidate.find('_');
        const std::string baseId = idEnd == std::string::npos ? candidate : candidate.substr(0, idEnd);
        const std::string withSkin = baseId + skin;
        const std::string* texture = nullptr;
        for (const auto& item : texturesByPrefix)
            if (item.starts_with(withSkin)) {
                texture = &item;
                break;
            }
        if (texture == nullptr)
            for (const auto& item : texturesByPrefix)
                if (item.starts_with(baseId)) {
                    texture = &item;
                    break;
                }
        if (texture != nullptr) return candidate + ",BODY=" + *texture;
    }
    return std::nullopt;
}

// The templates name only the fields the C# record call sets; the rest stay empty.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"

AvatarSceneGeometry::OutfitTemplate AvatarSceneGeometry::RunwayTemplate(const std::string& name) {
    return OutfitTemplate{.BodyMesh = "Runway$gA$b_" + name,
                          .BodyTex = "Runway$gA$b$c_" + name,
                          .FallbackBodyMesh = "Runway$gAfit_" + name,
                          .FallbackBodyTex = "Runway$gAfit$c_" + name};
}

std::optional<AvatarSceneGeometry::OutfitTemplate> AvatarSceneGeometry::ResolveSpecialOutfitTemplate(int currentOutfit) {
    using T = OutfitTemplate;
    switch (currentOutfit) {
        case 19: return T{.BodyMesh = "superstar$gaFit_movieactor1", .BodyTex = "superstar$gaFit$c_movieactor1"};
        case 20: return T{.BodyMesh = "superstar$gaFit_movieactor2", .BodyTex = "superstar$gaFit$c_movieactor2"};
        case 21: return T{.BodyMesh = "superstar$gaFit_movieactor3", .BodyTex = "superstar$gaFit$c_movieactor3"};
        case 22: return T{.BodyMesh = "Superstar$gAfit_Doctor", .BodyTex = "Superstar$gAfit$c_Doctor"};
        case 23: return T{.BodyMesh = "Superstar$gAfit_Relative", .BodyTex = "Superstar$gAfit$c_Relative"};
        case 24: return T{.BodyMesh = "Runway$gAfit_Coffee", .BodyTex = "Runway$gAfit$c_Coffee"};
        case 25: return T{.BodyMesh = "Runway$gAfit_Floral", .BodyTex = "Runway$gAfit$c_Floral"};
        case 26: return T{.BodyMesh = "Runway$gAfit_Architectural", .BodyTex = "Runway$gAfit$c_Architectural"};
        case 27: return RunwayTemplate("Formal1");
        case 28: return RunwayTemplate("Formal2");
        case 29: return RunwayTemplate("Formal3");
        case 30: return RunwayTemplate("Lingerie1");
        case 31: return RunwayTemplate("Lingerie2");
        case 32: return RunwayTemplate("Lingerie3");
        case 33: return T{.BodyMesh = "Superstar$gAfit_JumpSuit", .BodyTex = "Superstar$gAfit$c_JumpSuit"};
        case 34: return T{.BodyMesh = "Superstar$gAfit_WetSuit", .BodyTex = "Superstar$gAfit$c_WetSuit"};
        case 35: return T{.BodyMesh = "Superstar$gAFit_BackupDancerDance", .BodyTex = "Superstar$gAFit$c_BackupDancerDance"};
        case 36: return T{.BodyMesh = "Superstar$gAfit_BackupDancerPop", .BodyTex = "Superstar$gAfit$c_BackupDancerPop"};
        case 37: return T{.BodyMesh = "Superstar$gAfit_BackupDancerRock", .BodyTex = "Superstar$gAfit$c_BackupDancerRock"};
        case 38: return T{.BodyMesh = "MagicMAFat_BeeKeeper", .BodyTex = "MagicMAFat_BeeKeeper", .HandTex = "HUA$h_BeeKeeper"};
        case 39:
            return T{.BodyMesh = "Magic$gAFit_BlueGenie", .BodyTex = "BMagic$gAFit_BlueGenie", .HeadMesh = "CMagic$gA_BlueGenie",
                     .HeadTex = "CMagic$gAFit_BlueGenie", .FallbackHeadMesh = "CMagic$gAFit_BlueGenie", .FallbackHeadTex = "CMagic$gA_BlueGenie",
                     .HandTex = "H$gA$h_BlueGenie"};
        case 40:
            return T{.BodyMesh = "MagicMAFit_Minotaur", .BodyTex = "BMagicMAFit_Minotaur", .HeadMesh = "CMagicMAFit_Minotaur",
                     .HeadTex = "CMagicMAFit_Minotaur", .HandTex = "HMA$h_Minotaur"};
        case 41: return T{.BodyMesh = "Magic$gAFit_Spookshow", .BodyTex = "Magic$gAFit$c_Spookshow"};
        case 42: return T{.BodyMesh = "Magic$gAFit_SideShow", .BodyTex = "Magic$gAFit$c_SideShow"};
        case 43:
            return T{.BodyMesh = "MagicFAFit_Vampire", .BodyTex = "MagicFAFit_Vampire", .HeadMesh = "CMagicFAFit_Vampire", .HeadTex = "CMagicFAFit_Vampire",
                     .FallbackHeadMesh = "CMagicFAFit_Vampire", .FallbackHeadTex = "CMagicFA$c_Vampiress", .HandTex = "HFA$h_Vampire",
                     .FallbackHandTex = "HUA$h_Vampiress"};
        case 44:
            return T{.BodyMesh = "Magic$gAFit_Werewolf", .BodyTex = "Magic$gAFit_Werewolf", .HeadMesh = "CMagic$gAFit_Werewolf",
                     .HeadTex = "CMagic$gAFit_Werewolf", .HandTex = "HMA$h_Werewolf"};
        case 45:
            return T{.BodyMesh = "MagicMAFit_Headless", .BodyTex = "MagicMAFit_Headless", .HeadMesh = "CMagicMA_Headless", .HeadTex = "CMagicMA_Headless",
                     .HandTex = "HUA$h_Headless"};
        case 46:
            return T{.BodyMesh = "MagicMAFat_Troll", .BodyTex = "MagicMAFat_Troll", .HeadMesh = "CMagicMAFat_Troll", .HeadTex = "CMagicMAFat_Troll",
                     .HandTex = "HUA$h_Troll"};
        case 47:
            return T{.BodyMesh = "MagicMAFat_Hunchback", .BodyTex = "MagicMAFat_Hunchback", .HeadMesh = "CMagicMAFat_Hunchback",
                     .HeadTex = "CMagicMAFat_Hunchback", .HandTex = "HUA$h_Hunchback"};
        case 48:
            return T{.BodyMesh = "Magic$gAFit_Sorcerer", .BodyTex = "Magic$gAFit_Sorcerer", .HeadMesh = "CMagic$gAFit_Sorcerer",
                     .HeadTex = "CMagic$gAFit_Sorcerer", .HandTex = "HMA$h_Sorcerer"};
        case 49:
            return T{.BodyMesh = "MagicFAFit_Witch", .BodyTex = "MagicFAFit_Witch", .HeadMesh = "CMagicFAFit_Witch", .HeadTex = "CMagicFAFit_Witch",
                     .HandTex = "HUA$h_Hunchback"};
        case 50:
            return T{.BodyMesh = "MagicFAFat_Ogress", .BodyTex = "BMagicFAFat_Ogress", .HeadMesh = "CMagicFAFat_Ogress", .HeadTex = "CMagicFAFat_Ogress",
                     .HandTex = "HFA$h_Ogress"};
        case 51:
            return T{.BodyMesh = "MagicFASkn_Crone", .BodyTex = "BMagicFASkn_Crone", .HeadMesh = "CMagicFASkn_Crone", .HeadTex = "CMagicFASkn_Crone",
                     .HandTex = "HFA$h_Crone"};
        case 52:
            return T{.BodyMesh = "MagicFASkn_Nymph", .BodyTex = "BMagicFASkn_Nymph", .HeadMesh = "CMagicFASkn_Nymph", .HeadTex = "CMagicFASkn_Nymph",
                     .HandTex = "HUA$h_Nymph"};
        case 53:
            return T{.BodyMesh = "MagicMCChd_Goblin", .BodyTex = "MagicMCChd_Goblin", .HeadMesh = "CMagicMCChd_Goblin", .HeadTex = "CMagicMCChd_Goblin",
                     .HandTex = "HUC$h_Goblin"};
        case 54:
            return T{.BodyMesh = "MagicFCChd_WizardGirl", .BodyTex = "MagicFCChd_WizardGirl", .HeadMesh = "CMagicFC_WizardGirl",
                     .HeadTex = "CMagicFC_WizardGirl", .HandTex = "HFC$h_WizardGirl"};
        case 57: return T{.HeadMesh = "CMagicMAFat_Donkey", .HeadTex = "CMagicMAFat_Donkey"};
        case 58:
            return T{.BodyMesh = "MagicMASkn_Vampire", .BodyTex = "MagicMASkn_Vampire", .HeadMesh = "CMagicMASkn_Vampire", .HeadTex = "CMagicMASkn_Vampire",
                     .HandTex = "HMA$h_Vampire"};
        case 59: return T{.BodyMesh = "MagicMAFit_PrinceCharming", .BodyTex = "MagicMAFitlgt_PrinceCharming"};
        case 60:
            return T{.BodyMesh = "MagicMCChd_Skeleton", .BodyTex = "MagicMCChd_Skeleton", .HeadMesh = "CMagicMCChd_Skeleton",
                     .HeadTex = "CMagicMCChd_Skeleton", .HandTex = "GUA$h_SkeletonChild"};
        default: return std::nullopt;
    }
}

#pragma GCC diagnostic pop

}  // namespace SimsSimulation
