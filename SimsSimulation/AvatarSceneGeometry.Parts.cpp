// AvatarSceneGeometry.cs, slice 4: ResolveEffectiveParts, which picks the body, hand and head appearances a Sim wears.
#include <algorithm>

#include "Base/Exceptions.hpp"
#include "Base/Number.hpp"
#include "SimsEngine/Simulation/FanSeasons.hpp"
#include "SimsEngine/World/MaterialFiles.hpp"
#include "SimsSimulation/AvatarSceneGeometry.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Content;
using namespace SimsEngine::Formats;
using namespace SimsEngine::Simulation;

namespace {

using Pair = std::pair<std::string, std::string>;

std::string Lower(const std::string& text) { return SimsEngine::World::MaterialFiles::ToLowerInvariant(text); }
bool IsBlank(const std::string& text) { return Base::Trim(text).empty(); }
bool EndsWithIgnoreCase(const std::string& text, const std::string& suffix) {
    return text.size() >= suffix.size() && Base::EqualsOrdinalIgnoreCase(std::string_view(text).substr(text.size() - suffix.size()), suffix);
}
bool ContainsIgnoreCase(const std::string& text, const std::string& part) {
    return Base::ToUpperInvariant(text).find(Base::ToUpperInvariant(part)) != std::string::npos;
}

char ResolveHandPoseChar(int gesture, const std::string& appearanceName, const std::function<std::string(const std::string&)>& normalize) {
    if (gesture == 1) return 'P';
    if (gesture == 2) return 'C';
    std::string normalized = normalize(appearanceName);
    if (normalized.ends_with(".apr")) normalized.resize(normalized.size() - 4);
    if (!normalized.empty()) {
        const char c = normalized.back();
        const char last = c >= 'a' && c <= 'z' ? static_cast<char>(c - 32) : c;
        if (last == 'O' || last == 'P' || last == 'C') return last;
    }
    return 'O';
}

std::string InferBodyFit(const std::string& source) {
    const auto comma = source.find(',');
    std::string stem = std::string(Base::Trim(std::string_view(source).substr(0, comma)));
    const auto underscore = stem.find('_');
    if (underscore != std::string::npos) stem.resize(underscore);
    if (EndsWithIgnoreCase(stem, "fat")) return "fat";
    if (EndsWithIgnoreCase(stem, "skn")) return "skn";
    return "fit";
}

std::string ExpandSuitTemplate(const std::string& tmpl, bool female, bool child, const std::string& fit, const std::string& simSkin, char handPose) {
    if (tmpl.find('$') == std::string::npos) return tmpl;
    const std::string g = female ? "f" : "m";
    const std::string a = child ? "c" : "a";
    const std::string h(1, handPose);
    std::string sb;
    for (std::size_t i = 0; i < tmpl.size(); i++) {
        if (tmpl[i] == '$' && i + 1 < tmpl.size()) {
            const char next = tmpl[i + 1];
            const char lower = next >= 'A' && next <= 'Z' ? static_cast<char>(next + 32) : next;
            switch (lower) {
                case 'g': sb += g; i++; continue;
                case 'a': sb += a; i++; continue;
                case 'b': sb += fit; i++; continue;
                case 'c': sb += simSkin; i++; continue;
                case 'h': sb += h; i++; continue;
                default: break;
            }
        }
        sb.push_back(tmpl[i]);
    }
    return sb;
}

bool IsUnsetPart(const std::string& name) { return IsBlank(name) || Base::EqualsOrdinalIgnoreCase(Base::Trim(name), "NONE"); }

std::string BodyString(const std::optional<std::vector<std::string>>& table, int index) {
    if (!table || static_cast<int>(table->size()) <= index) return "";
    const std::string& raw = (*table)[static_cast<std::size_t>(index)];
    const auto semicolon = raw.find(';');
    return std::string(Base::Trim(std::string_view(raw).substr(0, semicolon)));
}

Pair ParseSuitSpecification(const std::string& specification) {
    const auto comma = specification.find(',');
    std::string appearance(Base::Trim(std::string_view(specification).substr(0, comma)));
    if (!Base::EqualsOrdinalIgnoreCase(appearance, "NONE") && !EndsWithIgnoreCase(appearance, ".apr")) appearance += ".apr";
    const std::string binding = comma != std::string::npos ? std::string(Base::Trim(std::string_view(specification).substr(comma + 1))) : std::string();
    return {appearance, binding};
}

Pair ResolveGesturePart(const std::optional<std::vector<std::string>>& table, int index, const Pair& fallback) {
    const std::string raw = BodyString(table, index);
    return !raw.empty() ? ParseSuitSpecification(raw) : fallback;
}

}  // namespace

bool AvatarSceneGeometry::FanSeasonsInstalled() {
    if (!fanSeasonsInstalled_) fanSeasonsInstalled_ = FanSeasons::IsInstalled(registry_);
    return *fanSeasonsInstalled_;
}

AvatarSceneGeometry::EffectiveParts AvatarSceneGeometry::ResolveEffectivePartsForTest(XPerson* person, const ISimulationCareerHost* careerHost) {
    const std::optional<PersonCharacter>& character = person->PresentationCharacter ? person->PresentationCharacter : person->SavedCharacter;
    std::vector<Pair> effectiveParts;
    if (character) effectiveParts = character->Parts;
    while (effectiveParts.size() < 5) effectiveParts.emplace_back("NONE", "");
    return ResolveEffectiveParts(person, effectiveParts, careerHost);
}

AvatarSceneGeometry::EffectiveParts AvatarSceneGeometry::ResolveEffectiveParts(XPerson* person, const std::vector<Pair>& parts,
                                                                               const ISimulationCareerHost* careerHost) {
    if (parts.size() < 5) throw Base::IndexOutOfRangeException("Index was out of range. Must be non-negative and less than the size of the collection.");
    Pair body = parts[0];
    Pair leftHand = parts[2];
    Pair rightHand = parts[3];
    Pair head = parts[4];

    const auto values = ReadBodyStrings(person);
    ObjectRegistry::Entry objectEntry;
    if (person->TypeRecord) objectEntry = registry_->Find(static_cast<std::uint32_t>(person->TypeRecord->Key));
    // VitaBoyFlags bit 0x8: single-suit actors index outfits directly in body strings.
    if (objectEntry && (objectEntry->Definition[ObjdField::VitaBoyFlags] & 8) != 0) {
        if (IsUnsetPart(body.first)) {
            const std::string fallbackPetBody = BodyString(values, 1);
            if (!fallbackPetBody.empty() && !Base::EqualsOrdinalIgnoreCase(fallbackPetBody, "ADDED")) body = ParseSuitSpecification(fallbackPetBody);
        }
        const int petOutfit = (*person)[PersonData::CurrentOutfit];
        if (!person->PresentationCharacter && petOutfit > 0) {
            const std::string petSuit = BodyString(values, petOutfit);
            if (!petSuit.empty() && !Base::EqualsOrdinalIgnoreCase(petSuit, "ADDED")) body = ParseSuitSpecification(petSuit);
        }
        return {body, leftHand, rightHand, head};
    }

    const std::string defaultLeftHand = BodyString(values, 17);
    const std::string defaultRightHand = BodyString(values, 18);
    if (!person->PresentationCharacter) {
        if (IsUnsetPart(body.first)) {
            const std::string fallbackBody = BodyString(values, 1);
            if (!fallbackBody.empty()) body = ParseSuitSpecification(fallbackBody);
        }
        if (IsUnsetPart(head.first)) {
            const std::string fallbackHead = BodyString(values, 2);
            if (!fallbackHead.empty()) head = ParseSuitSpecification(fallbackHead);
        }
        // Restore idle hands from body strings 17-18 for gesture 0 in case saved state omitted them while carrying.
        if (!defaultLeftHand.empty()) leftHand = ParseSuitSpecification(defaultLeftHand);
        if (!defaultRightHand.empty()) rightHand = ParseSuitSpecification(defaultRightHand);
    }

    const int currentOutfit = (person->AnimatorBodyStringMode & 6) != 0 ? 0 : static_cast<int>((*person)[PersonData::CurrentOutfit]);
    if (currentOutfit != 0 && (!person->PresentationCharacter || currentOutfit == 1 || currentOutfit == 2 || currentOutfit == 4 ||
                               currentOutfit == 5 || currentOutfit == 17 || currentOutfit == 18)) {
        if (!defaultLeftHand.empty()) leftHand = ParseSuitSpecification(defaultLeftHand);
        if (!defaultRightHand.empty()) rightHand = ParseSuitSpecification(defaultRightHand);
    }

    const int leftGesture = (*person)[PersonData::HandGestureLeft];
    const int rightGesture = (*person)[PersonData::HandGestureRight];
    const bool leftHiddenByGesture3 = leftGesture == 3;
    const bool rightHiddenByGesture3 = rightGesture == 3;
    switch (leftGesture) {
        case 1: leftHand = ResolveGesturePart(values, 19, leftHand); break;
        case 2: leftHand = ResolveGesturePart(values, 21, leftHand); break;
        case 3: leftHand = Pair("NONE", ""); break;
        case 4: leftHand = ResolveGesturePart(values, 25, leftHand); break;
        default: break;
    }
    switch (rightGesture) {
        case 1: rightHand = ResolveGesturePart(values, 20, rightHand); break;
        case 2: rightHand = ResolveGesturePart(values, 22, rightHand); break;
        case 3: rightHand = Pair("NONE", ""); break;
        case 4: rightHand = ResolveGesturePart(values, 26, rightHand); break;
        default: break;
    }

    const std::string genderString = BodyString(values, 12);
    const bool isFemale = Base::EqualsOrdinalIgnoreCase(genderString, "female")   ? true
                          : Base::EqualsOrdinalIgnoreCase(genderString, "male")   ? false
                                                                                   : ((*person)[PersonData::Gender] & 1) != 0;
    const auto parsedAge = Base::TryParseInt32(BodyString(values, 13), true);
    const int age = parsedAge ? *parsedAge : static_cast<int>((*person)[PersonData::PersonAge]);
    const bool isChild = age > 0 && age < 18;
    const std::string rawSkin = Lower(BodyString(values, 14));
    std::string skin;
    if (rawSkin == "lgt" || rawSkin == "med" || rawSkin == "drk") skin = rawSkin;
    else {
        const int skinColor = (*person)[PersonData::SkinColor];
        skin = skinColor == 2 ? "drk" : skinColor == 3 ? "med" : "lgt";
    }
    std::string bodySourceName = BodyString(values, 1);
    if (bodySourceName.empty()) bodySourceName = body.first;
    const std::string bodyFit = InferBodyFit(bodySourceName);

    const std::function<std::string(const std::string&)> normalize = [](const std::string& name) { return NormalizeAppearance(name); };

    const auto resolveSuitAppearance = [&](const std::string& tmpl) -> std::optional<std::string> {
        const std::string expanded = ExpandSuitTemplate(tmpl, isFemale, isChild, bodyFit, skin, 'O');
        const std::string normalized = NormalizeAppearance(expanded);
        if (appearances_.ContainsKey(normalized)) return EndsWithIgnoreCase(normalized, ".apr") ? normalized : normalized + ".apr";
        const std::string stemQuery = EndsWithIgnoreCase(expanded, ".apr") ? expanded.substr(0, expanded.size() - 4) : expanded;
        if (stemQuery.empty()) return std::nullopt;
        for (const auto& [key, source] : appearances_) {
            if (ContainsIgnoreCase(key, stemQuery)) {
                const std::string matched = NormalizeAppearance(key);
                return EndsWithIgnoreCase(matched, ".apr") ? matched : matched + ".apr";
            }
        }
        return std::nullopt;
    };
    const auto resolveSuitTexture = [&](const std::string& tmpl) -> std::optional<std::string> {
        std::string expanded = ExpandSuitTemplate(tmpl, isFemale, isChild, bodyFit, skin, 'O');
        if (EndsWithIgnoreCase(expanded, ".bmp")) expanded.resize(expanded.size() - 4);
        if (!textureStemByLower_) textureStemByLower_.emplace(BuildTextureStemMap());
        if (const auto* resolved = textureStemByLower_->Find(Lower(expanded))) return *resolved;
        if (expanded.empty()) return std::nullopt;
        for (const auto& [lower, stem] : *textureStemByLower_)
            if (ContainsIgnoreCase(stem, expanded)) return stem;
        return std::nullopt;
    };
    const auto applyBody = [&](const std::string& meshTemplate, const std::string& texTemplate) {
        const auto apr = resolveSuitAppearance(meshTemplate);
        if (!apr) return false;
        auto tex = resolveSuitTexture(texTemplate);
        if (!tex) tex = resolveSuitTexture(meshTemplate);
        body = Pair(*apr, tex ? "BODY=" + *tex : "");
        return true;
    };
    const auto applyHead = [&](const std::string& meshTemplate, const std::string& texTemplate) {
        const auto apr = resolveSuitAppearance(meshTemplate);
        if (!apr) return false;
        auto tex = resolveSuitTexture(texTemplate);
        if (!tex) tex = resolveSuitTexture(meshTemplate);
        head = Pair(*apr, tex ? "HEAD=" + *tex : "");
        return true;
    };
    const auto applyHandTemplate = [&](const Pair& handPair, int gesture, bool hiddenByGesture3, const std::string& tmpl,
                                       const std::optional<std::string>& fallbackTemplate) -> Pair {
        if (hiddenByGesture3 || IsUnsetPart(handPair.first)) return handPair;
        const char pose = ResolveHandPoseChar(gesture, handPair.first, normalize);
        auto tex = resolveSuitTexture(ExpandSuitTemplate(tmpl, isFemale, isChild, bodyFit, skin, pose));
        if (!tex && fallbackTemplate) tex = resolveSuitTexture(ExpandSuitTemplate(*fallbackTemplate, isFemale, isChild, bodyFit, skin, pose));
        return tex ? Pair(handPair.first, "HAND=" + *tex) : handPair;
    };
    const auto applyHands = [&](const std::string& tmpl, const std::optional<std::string>& fallbackTemplate = std::nullopt) {
        leftHand = applyHandTemplate(leftHand, leftGesture, leftHiddenByGesture3, tmpl, fallbackTemplate);
        rightHand = applyHandTemplate(rightHand, rightGesture, rightHiddenByGesture3, tmpl, fallbackTemplate);
    };
    const auto applySpecialTemplate = [&]() {
        const auto spec = ResolveSpecialOutfitTemplate(currentOutfit);
        if (!spec) return;
        if (spec->BodyMesh && !applyBody(*spec->BodyMesh, spec->BodyTex ? *spec->BodyTex : *spec->BodyMesh) && spec->FallbackBodyMesh)
            applyBody(*spec->FallbackBodyMesh, spec->FallbackBodyTex ? *spec->FallbackBodyTex : *spec->FallbackBodyMesh);
        if (spec->HeadMesh && !applyHead(*spec->HeadMesh, spec->HeadTex ? *spec->HeadTex : *spec->HeadMesh) && spec->FallbackHeadMesh)
            applyHead(*spec->FallbackHeadMesh, spec->FallbackHeadTex ? *spec->FallbackHeadTex : *spec->FallbackHeadMesh);
        if (spec->HandTex) applyHands(*spec->HandTex, spec->FallbackHandTex);
    };
    const auto isAdded = [](const std::string& text) { return Base::EqualsOrdinalIgnoreCase(text, "ADDED"); };

    if (currentOutfit != 0) {
        switch (currentOutfit) {
            case 1:
                if (const auto formal = ResolveCategorySuit(values, 15, 'f', isFemale, isChild); formal && !formal->empty())
                    body = ParseSuitSpecification(*formal);
                break;
            case 2:
                if (const auto swim = ResolveCategorySuit(values, 31, 's', isFemale, isChild, 16); swim && !swim->empty())
                    body = ParseSuitSpecification(*swim);
                break;
            case 3: {
                const std::int16_t careerLevel = isChild ? std::int16_t{0} : (*person)[PersonData::JobPromotionLevel];
                std::string careerMesh, careerSkin;
                if (careerHost != nullptr &&
                    careerHost->TryGetCareerUniform((*person)[PersonData::JobType], careerLevel, isFemale, careerMesh, careerSkin)) {
                    const std::string tex = IsBlank(careerSkin) ? careerMesh : careerSkin;
                    if (!IsBlank(careerMesh) && !Base::EqualsOrdinalIgnoreCase(careerMesh, "none")) {
                        applyBody(careerMesh, tex);
                    } else if (!IsBlank(tex) && !Base::EqualsOrdinalIgnoreCase(tex, "none")) {
                        applyBody(tex, tex);
                    }
                }
                break;
            }
            case 4: {
                const std::string nudeBody = BodyString(values, 27);
                const std::string nudeLeft = BodyString(values, 28);
                const std::string nudeRight = BodyString(values, 29);
                const std::string nudeOverride = BodyString(values, 30);
                if (isChild) {
                    if (!nudeBody.empty() && !isAdded(nudeBody)) body = ParseSuitSpecification(nudeBody);
                } else if (!nudeOverride.empty() && !isAdded(nudeOverride) && FitsWearer(nudeOverride, 'f', isFemale, isChild)) {
                    body = ParseSuitSpecification(nudeOverride);
                } else {
                    if (!nudeBody.empty() && !isAdded(nudeBody)) body = ParseSuitSpecification(nudeBody);
                    if (!leftHiddenByGesture3 && !nudeLeft.empty() && !isAdded(nudeLeft)) leftHand = ParseSuitSpecification(nudeLeft);
                    if (!rightHiddenByGesture3 && !nudeRight.empty() && !isAdded(nudeRight)) rightHand = ParseSuitSpecification(nudeRight);
                }
                break;
            }
            case 5: {
                const std::string explicitPajama = BodyString(values, 32);
                if (!explicitPajama.empty() && !isAdded(explicitPajama) && FitsWearer(explicitPajama, 'l', isFemale, isChild)) {
                    body = ParseSuitSpecification(explicitPajama);
                } else {
                    bool applied;
                    if (isChild) applied = applyBody("pjs$gchd", "pajama$g$c") || applyBody("pjs$gchd", "pjs$g$c");
                    else applied = applyBody("pajama$g$b", "pajama$g$c");
                    if (!applied) {
                        if (const auto pajamas = ResolveCategorySuit(values, 32, 'l', isFemale, isChild); pajamas && !pajamas->empty())
                            body = ParseSuitSpecification(*pajamas);
                    }
                }
                break;
            }
            case 6:
            case 7: {
                const bool neg = currentOutfit == 7;
                applyBody(isChild ? "skeletonchd_01" : "skeleton_01", neg ? "skeleneg_01" : "skeleton_01");
                applyHead(isChild ? "c_kidskull" : "c_skeleton", neg ? "c_skeleneg" : "c_skeleton");
                applyHands(neg ? "_GUAO_sneg" : "_GUAO_skel");
                break;
            }
            case 8: case 9: case 10: case 11: case 12: case 13: case 14: case 15: case 16: {
                static const char* const styles[] = {"toga", "cow", "luau", "rave", "cost", "nice", "swim", "pj"};
                const std::string style = currentOutfit >= 8 && currentOutfit <= 15 ? styles[currentOutfit - 8] : "disco";
                const std::string ageCode = isChild ? "c" : "afit";
                const int variant = std::clamp(static_cast<int>((*person)[PersonData::CostumeTrunkOffsetHouseParty]), 0, isChild ? 1 : 9) + 1;
                const std::string number = (variant < 10 ? "0" : "") + std::to_string(variant);
                if (!applyBody("ct-" + style + "-$g" + ageCode + "-" + number, "ct-" + style + "-$g" + ageCode + "$c-" + number) && variant != 1)
                    applyBody("ct-" + style + "-$g" + ageCode + "-01", "ct-" + style + "-$g" + ageCode + "$c-01");
                break;
            }
            case 17:
                if (const auto winter = ResolveCategorySuit(values, 33, 'w', isFemale, isChild); winter && !winter->empty())
                    body = ParseSuitSpecification(*winter);
                break;
            case 18:
                if (const auto highFashion = ResolveCategorySuit(values, 34, 'h', isFemale, isChild); highFashion && !highFashion->empty())
                    body = ParseSuitSpecification(*highFashion);
                break;
            case FanRainwear::Outfit:
                if (FanSeasonsInstalled()) {
                    FanRainwear::Wearer wearer;
                    wearer.Guid = person->TypeRecord ? static_cast<std::uint32_t>(person->TypeRecord->Key) : 0u;
                    wearer.Child = isChild;
                    wearer.Female = isFemale;
                    wearer.Body = bodyFit;
                    wearer.Skin = skin;
                    wearer.OwnedCode = person->PersonData[FanRainwear::CoatField];
                    wearer.TryOnOffset = (*person)[PersonData::CostumeTrunkOffsetHouseParty];
                    if (!fanRainwearCatalog_)
                        fanRainwearCatalog_ = std::make_shared<FanRainwear::Catalog>(
                            [this](const std::string& name) { return appearances_.ContainsKey(NormalizeAppearance(name)); },
                            [this](const std::string& name) {
                                if (!textureStemByLower_) textureStemByLower_.emplace(BuildTextureStemMap());
                                return textureStemByLower_->ContainsKey(Lower(name));
                            });
                    if (const auto coat = FanRainwear::Resolve(wearer, *fanRainwearCatalog_)) applyBody(coat->Suit, coat->Texture);
                } else {
                    applySpecialTemplate();
                }
                break;
            case 55:
            case 56: {
                const int stage = currentOutfit == 56 ? static_cast<int>((*person)[PersonData::CostumeTrunkOffsetHouseParty]) : 0;
                const char* stageMesh = stage == 1 ? "MagicMAFit_MummyTorso" : stage == 2 ? "MagicMAFit_MummyLegs" : stage == 3 ? "MagicMAFit_MummyArms" : "MagicMAFit_MummyFull";
                if (!applyBody(stageMesh, "MagicMAFit_Mummy") && stage != 0) applyBody("MagicMAFit_MummyFull", "MagicMAFit_Mummy");
                applyHands("HUA$h_Mummy");
                applyHead("CMagicMA_Mummy", "CMagicMA_Mummy");
                break;
            }
            default: applySpecialTemplate(); break;
        }
    }

    if (IsUnsetPart(body.first)) {
        const std::string fallbackBody = BodyString(values, 1);
        if (!fallbackBody.empty() && !isAdded(fallbackBody)) body = ParseSuitSpecification(fallbackBody);
    }

    return {body, leftHand, rightHand, head};
}

}  // namespace SimsSimulation
