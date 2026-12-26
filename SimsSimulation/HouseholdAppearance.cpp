#include "SimsSimulation/HouseholdAppearance.hpp"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <mutex>
#include <utility>

#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/Number.hpp"
#include "Base/Path.hpp"
#include "SimsEngine/Formats/CharacterData.hpp"
#include "SimsEngine/Formats/MeshFile.hpp"
#include "SimsEngine/World/MaterialFiles.hpp"

using SimsEngine::Content::CharacterFile;
using SimsEngine::Content::CharacterSearchPath;
using SimsEngine::Content::ObjectRegistry;
using SimsEngine::Formats::CharacterData;
using SimsEngine::Formats::Mesh;
using SimsEngine::Formats::StringTable;
using SimsEngine::World::MaterialFiles::ToLowerInvariant;

namespace SimsSimulation {

namespace {

using NameSet = Base::HashSet<std::string, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual>;

struct LoadedCatalog {
    std::map<std::pair<std::string, std::string>, std::vector<std::string>> Collections;  // (Collection, SimType)
    std::vector<std::string> Textures;
    HouseholdAppearance::TextureSet TextureSet;
    Base::Dictionary<std::string, std::string, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual> PrimaryMeshByAppearance;
    CharacterSearchPath::Pointer SkinsPath;
    CharacterSearchPath::Pointer AnimationPath;
};

std::mutex CacheLock;
Base::Dictionary<std::string, std::shared_ptr<const LoadedCatalog>, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual> Cache;

bool EndsWith(const std::string& value, std::string_view suffix) { return value.ends_with(suffix); }
bool EndsWithIgnoreCase(const std::string& value, std::string_view suffix) {
    return value.size() >= suffix.size() &&
           Base::EqualsOrdinalIgnoreCase(std::string_view(value).substr(value.size() - suffix.size()), suffix);
}
bool ContainsIgnoreCase(const std::string& value, std::string_view needle) {
    return ToLowerInvariant(value).find(ToLowerInvariant(needle)) != std::string::npos;
}
bool IsAsciiLetterOrDigit(char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
bool IsOneOf(std::string_view value, std::initializer_list<std::string_view> options) {
    return std::find(options.begin(), options.end(), value) != options.end();
}

std::string ExtractBodyType(const std::string& item) {
    const auto separator = item.find_first_of("_-");
    const auto head = ToLowerInvariant(
        HouseholdAppearance::StripSkinToneSuffix(separator == std::string::npos ? item : item.substr(0, separator)));
    if (head.size() >= 9 && IsOneOf(std::string_view(head).substr(6, 3), {"fit", "fat", "skn", "chd"})) return head.substr(6, 3);
    if (head.size() >= 3 && IsOneOf(std::string_view(head).substr(head.size() - 3), {"fit", "fat", "skn", "chd"}))
        return head.substr(head.size() - 3);
    if (head.size() >= 6) return head[5] == 'c' ? "chd" : "fit";
    return "";
}

std::string ExtractID(const std::string& item) {
    const auto separator = item.find_first_of("_-");
    return HouseholdAppearance::StripSkinToneSuffix(separator == std::string::npos ? item : item.substr(0, separator));
}

std::string InferAdultBodyType(const std::optional<std::string>& resolvedBody) {
    if (!resolvedBody || Base::Trim(*resolvedBody).empty()) return "fit";
    const auto comma = resolvedBody->find(',');
    std::string suit(Base::Trim(comma != std::string::npos ? resolvedBody->substr(0, comma) : *resolvedBody));
    if (EndsWithIgnoreCase(suit, ".apr")) suit.resize(suit.size() - 4);
    const auto underscore = suit.find('_');
    auto prefix = ToLowerInvariant(underscore != std::string::npos ? suit.substr(0, underscore) : suit);
    if (EndsWith(prefix, "lgt") || EndsWith(prefix, "med") || EndsWith(prefix, "drk")) prefix.resize(prefix.size() - 3);
    if (prefix.find("fat") != std::string::npos) return "fat";
    if (prefix.find("skn") != std::string::npos) return "skn";
    return "fit";
}

bool HasExplicitToneTag(const std::string& name) {
    return ContainsIgnoreCase(name, "lgt") || ContainsIgnoreCase(name, "med") || ContainsIgnoreCase(name, "drk");
}

std::shared_ptr<const LoadedCatalog> Load(const std::string& game, const ObjectRegistry* registry) {
    const std::string fullGame = Base::Trim(game).empty() ? std::string() : Base::GetFullPath(game);
    const std::uint8_t editionMask =
        registry != nullptr ? registry->GameEditionMask()
                            : (fullGame.empty() ? std::uint8_t{0} : CharacterSearchPath::DetectEditionMask(fullGame));
    const char* disabled = std::getenv("SIMS_DISABLED_DOWNLOADS");
    const char digits[] = "0123456789ABCDEF";
    const std::string mask{digits[editionMask >> 4], digits[editionMask & 15]};
    const auto cacheKey = fullGame + "|" + mask + "|" +
                          std::to_string(registry != nullptr ? static_cast<int>(registry->Folders().size()) : -1) + "|" +
                          std::to_string(registry != nullptr ? static_cast<int>(registry->Archives().size()) : -1) + "|" +
                          (disabled != nullptr ? disabled : "");
    std::scoped_lock guard(CacheLock);
    if (const auto* cached = Cache.Find(cacheKey)) return *cached;

    auto loaded = std::make_shared<LoadedCatalog>();
    loaded->SkinsPath = CharacterSearchPath::Skins(game, registry);
    loaded->AnimationPath = CharacterSearchPath::Animation(game, registry);
    NameSet seen;

    const auto add = [&](const std::string& collection, const std::string& simType, const std::string& appearance) {
        auto& appearances = loaded->Collections[{collection, simType}];
        if (std::none_of(appearances.begin(), appearances.end(),
                         [&](const std::string& existing) { return Base::EqualsOrdinalIgnoreCase(existing, appearance); }))
            appearances.push_back(appearance);
    };

    for (const auto* path : {loaded->SkinsPath.get(), loaded->AnimationPath.get()}) {
        for (const CharacterFile& file : path->Files()) {
            const auto extension = file.Extension();
            const bool isCmx = Base::EqualsOrdinalIgnoreCase(extension, ".cmx");
            const bool isBcf = !isCmx && Base::EqualsOrdinalIgnoreCase(extension, ".bcf");
            if (!isCmx && !isBcf) continue;

            std::optional<CharacterData> data;
            try {
                const auto bytes = file.Read();
                data = isCmx ? CharacterData::ReadText(bytes, file.Source()) : CharacterData::ReadBinary(bytes, file.Source());
            } catch (const SimsEngine::Formats::ResourceFormatException&) {
                continue;
            } catch (const Base::InvalidDataException&) {
                continue;
            } catch (const Base::ArgumentException&) {
                continue;
            } catch (const Base::FormatException&) {
                continue;
            }

            for (const auto& appearance : data->Appearances) {
                const auto item = ToLowerInvariant(Base::Trim(appearance.Name));
                if (Base::Utf16Length(item) < 6 || (item[0] != 'b' && item[0] != 'c') || !IsAsciiLetterOrDigit(item[1]) ||
                    !IsAsciiLetterOrDigit(item[2]) || !IsAsciiLetterOrDigit(item[3]) ||
                    (item[4] != 'm' && item[4] != 'f' && item[4] != 'u') || (item[5] != 'a' && item[5] != 'c') || !seen.Add(item))
                    continue;

                const auto* primaryBinding = [&]() -> const SimsEngine::Formats::Binding* {
                    const char* meshMarker = item[0] == 'c' ? "HEAD-HEAD" : "BODY";
                    const char* bone = item[0] == 'c' ? "HEAD" : "PELVIS";
                    for (const auto& binding : appearance.Bindings)
                        if (ContainsIgnoreCase(binding.Mesh, meshMarker)) return &binding;
                    for (const auto& binding : appearance.Bindings)
                        if (Base::EqualsOrdinalIgnoreCase(binding.Bone, bone)) return &binding;
                    return nullptr;
                }();
                if (primaryBinding != nullptr && !Base::Trim(primaryBinding->Mesh).empty())
                    loaded->PrimaryMeshByAppearance.Set(item, std::string(Base::Trim(primaryBinding->Mesh)));

                const auto baseSimType = item.substr(4, 2);
                if (item[0] == 'c') {
                    add("c", baseSimType, item);
                    continue;
                }

                const auto separator = item.find_first_of("_-");
                const auto end = separator == std::string::npos ? item.size() : separator;
                if (end < 4) throw Base::ArgumentOutOfRangeException("Appearance name separator precedes the sim type");
                const auto type = HouseholdAppearance::StripSkinToneSuffix(item.substr(4, end - 4));
                add("b", type, item);
                if (EndsWith(type, "fat") || EndsWith(type, "fit") || EndsWith(type, "skn")) {
                    add("b", type.substr(0, type.size() - 3), item);
                } else if (item.size() >= 9 && IsOneOf(std::string_view(item).substr(6, 3), {"fat", "fit", "skn", "chd"})) {
                    add("b", item.substr(4, 5), item);
                    if (item.substr(6, 3) != "chd") add("b", baseSimType, item);
                }
            }
        }
    }

    for (const CharacterFile& file : CharacterSearchPath::Textures(game, registry)->Files()) {
        const auto extension = file.Extension();
        if (!Base::EqualsOrdinalIgnoreCase(extension, ".bmp") && !Base::EqualsOrdinalIgnoreCase(extension, ".tga")) continue;
        const auto name = Base::Path::GetFileNameWithoutExtension(file.Name());
        if (loaded->TextureSet.TryAdd(name, name)) loaded->Textures.push_back(name);
    }

    Cache.Set(cacheKey, loaded);
    return loaded;
}

std::vector<AppearanceChoice> MakeChoicesFrom(const std::string& item, const std::string& skin,
                                              const std::vector<std::string>& textures, bool body, const LoadedCatalog* loaded) {
    std::vector<AppearanceChoice> choices;
    const auto prefix = ExtractID(item);
    const auto bodyType = body ? ExtractBodyType(item) : std::string();
    if (body && bodyType.empty()) return choices;

    const auto add = [&](const std::string& texture) {
        const auto id = item + "|" + texture;
        if (!body) choices.push_back({id, texture, "", item + ",HEAD-HEAD=" + texture});
        else choices.push_back({id, texture, bodyType, item + ",BODY=" + texture});
    };
    for (const auto& texture : textures)
        if (HouseholdAppearance::ContainsRequiredStringsInOrder(texture, prefix, skin)) add(texture);
    if (!choices.empty()) return choices;

    // If any tone-specific texture exists for another skin tone, this suit is explicitly tone-restricted.
    for (const auto& name : textures)
        if (HouseholdAppearance::ContainsRequiredStringsInOrder(name, prefix, "lgt") ||
            HouseholdAppearance::ContainsRequiredStringsInOrder(name, prefix, "med") ||
            HouseholdAppearance::ContainsRequiredStringsInOrder(name, prefix, "drk"))
            return choices;

    std::optional<std::string> fallbackTexture;
    if (loaded != nullptr) {
        if (const auto* meshName = loaded->PrimaryMeshByAppearance.Find(item))
            fallbackTexture = HouseholdAppearance::TryReadEmbeddedMeshTexture(*loaded->SkinsPath, loaded->AnimationPath.get(), *meshName,
                                                                              loaded->TextureSet);
    }
    if (!fallbackTexture) {
        if (const auto* exact = loaded != nullptr ? loaded->TextureSet.Find(item) : nullptr) {
            fallbackTexture = *exact;
        } else {
            for (const auto& name : textures) {
                if (!Base::EqualsOrdinalIgnoreCase(name, item)) continue;
                fallbackTexture = name;
                break;
            }
        }
    }
    if (fallbackTexture && !fallbackTexture->empty()) add(*fallbackTexture);
    return choices;
}

}  // namespace

AppearanceCatalog HouseholdAppearance::Catalog(const std::string& game, const ObjectRegistry* registry, const std::string& gender,
                                               const std::string& age, const std::string& skin) {
    if (gender != "m" && gender != "f") throw Base::ArgumentException("Gender must be m or f (Parameter 'gender')");
    if (age != "adult" && age != "child") throw Base::ArgumentException("Age must be adult or child (Parameter 'age')");
    if (skin != "lgt" && skin != "med" && skin != "drk") throw Base::ArgumentException("Skin must be lgt, med or drk (Parameter 'skin')");

    const bool child = age == "child";
    const auto simType = gender + (child ? "c" : "a");
    const auto bodyAvatarType = simType + (child ? "chd" : "");

    const auto loaded = Load(game, registry);

    const auto appearancesOf = [&](const std::string& collection, const std::vector<std::string>& simTypes) {
        NameSet seenAppearances;
        std::vector<std::string> items;
        for (const auto& type : simTypes) {
            const auto found = loaded->Collections.find({collection, type});
            if (found == loaded->Collections.end()) continue;
            for (const auto& item : found->second)
                if (seenAppearances.Add(item)) items.push_back(item);
        }
        return items;
    };

    const auto headsList = child ? appearancesOf("c", {simType, "uc"}) : appearancesOf("c", {simType, "ua"});
    const auto bodiesList =
        child ? appearancesOf("b", {bodyAvatarType, simType, "ucchd", "uc"}) : appearancesOf("b", {bodyAvatarType, "ua"});

    const auto choicesOf = [&](const std::vector<std::string>& items, bool body) {
        NameSet ids;
        std::vector<AppearanceChoice> choices;
        for (const auto& item : items) {
            if (!body && !IsHeadSuitEligible(item)) continue;
            for (auto& choice : MakeChoicesFrom(item, skin, loaded->Textures, body, loaded.get()))
                if (ids.Add(choice.Id)) choices.push_back(std::move(choice));
        }
        return choices;
    };
    auto heads = choicesOf(headsList, false);
    auto bodies = choicesOf(bodiesList, true);

    if (heads.empty() || bodies.empty())
        throw Base::InvalidOperationException("No installed head or clothing choices are available for " + gender + "/" + age + "/" +
                                              skin);

    return {gender, age, skin, std::move(heads), std::move(bodies)};
}

Base::Bytes HouseholdAppearance::BuildCharacterBodyStrings(const StringTable* templateTable, const std::string& game,
                                                           const ObjectRegistry* registry, bool isChild, bool isFemale,
                                                           const std::optional<std::string>& bodyChoice,
                                                           const std::optional<std::string>& headChoice, const std::string& skin) {
    const auto requestedSkin = ToLowerInvariant(Base::Trim(skin));
    const std::string normalizedSkin = requestedSkin == "med" || requestedSkin == "drk" ? requestedSkin : "lgt";
    const std::string genderCode = isFemale ? "f" : "m";
    const std::string ageCode = isChild ? "child" : "adult";
    std::optional<AppearanceCatalog> catalog;
    if (!Base::Trim(game).empty() && Base::Directory::Exists(game)) {
        try {
            catalog = Catalog(game, registry, genderCode, ageCode, normalizedSkin);
        } catch (const Base::InvalidOperationException&) {
        } catch (const Base::IOException&) {
        }
    }

    auto values = templateTable != nullptr ? templateTable->ForLanguage(1) : std::vector<std::string>{};
    while (values.size() < 28) values.emplace_back();
    for (std::size_t i = 30; i < values.size(); i++) values[i].clear();

    auto resolvedBody = ResolveSuit(bodyChoice, catalog ? &catalog->Bodies : nullptr, "BODY");
    auto resolvedHead = ResolveSuit(headChoice, catalog ? &catalog->Heads : nullptr, "HEAD-HEAD");
    if (!resolvedBody || Base::Trim(*resolvedBody).empty()) resolvedBody = values[1];
    if (!resolvedHead || Base::Trim(*resolvedHead).empty()) resolvedHead = values[2];

    const std::string genderChar = isFemale ? "f" : "m";
    const std::string handCode = isChild ? "u" : genderChar;
    const std::string bodyType = isChild ? "chd" : InferAdultBodyType(resolvedBody);

    const auto setOneBased = [&](int oneBasedIndex, std::string value) { values[oneBasedIndex - 1] = std::move(value); };

    setOneBased(1, isChild ? "child" : "adult");
    if (!resolvedBody->empty()) setOneBased(2, *resolvedBody);
    if (!resolvedHead->empty()) setOneBased(3, *resolvedHead);
    setOneBased(13, isFemale ? "female" : "male");
    setOneBased(14, isChild ? "9" : "27");
    setOneBased(15, normalizedSkin);
    const std::string nudeMesh = isChild ? "nuchd_01" : bodyType == "skn" ? "nuskn_01" : "n" + genderChar + bodyType + "_01";
    setOneBased(16, isChild ? nudeMesh + ",BODY=nuchd" + normalizedSkin + "_01"
                            : nudeMesh + ",BODY=n" + genderChar + bodyType + normalizedSkin + "_01");
    setOneBased(17, nudeMesh + ",BODY=u" + genderChar + bodyType + normalizedSkin + "_" + (isFemale ? "undies01" : "briefs01"));
    setOneBased(18, "H" + handCode + "LO,HAND=huao" + normalizedSkin);
    setOneBased(19, "H" + handCode + "RO,HAND=huao" + normalizedSkin);
    setOneBased(20, "H" + handCode + "LP,HAND=huap" + normalizedSkin);
    setOneBased(21, "H" + handCode + "RP,HAND=huap" + normalizedSkin);
    setOneBased(22, "H" + handCode + "LC,HAND=huac" + normalizedSkin);
    setOneBased(23, "H" + handCode + "RC,HAND=huac" + normalizedSkin);
    setOneBased(28, isChild ? std::string(",BODY=") : "f" + genderChar + bodyType + "_01,BODY=f" + genderChar + bodyType + normalizedSkin + "_01");

    return templateTable != nullptr ? templateTable->WriteLanguageValues(values, 1) : StringTable::CreateLanguageValues(values, 1);
}

std::optional<std::string> HouseholdAppearance::ResolveSuit(const std::optional<std::string>& choice,
                                                            const std::vector<AppearanceChoice>* catalogChoices,
                                                            const std::string& bindingKey) {
    if (!choice || Base::Trim(*choice).empty()) {
        if (catalogChoices == nullptr || catalogChoices->empty()) return std::nullopt;
        return catalogChoices->front().Replacement;
    }

    const std::string trimmed(Base::Trim(*choice));
    if (catalogChoices != nullptr)
        for (const auto& item : *catalogChoices)
            if (Base::EqualsOrdinalIgnoreCase(item.Id, trimmed)) return item.Replacement;

    const auto pipe = trimmed.find('|');
    if (pipe != std::string::npos && pipe > 0 && pipe < trimmed.size() - 1)
        return trimmed.substr(0, pipe) + "," + bindingKey + "=" + trimmed.substr(pipe + 1);

    return trimmed;
}

std::vector<AppearanceChoice> HouseholdAppearance::MakeChoices(const std::string& item, const std::string& skin,
                                                               const std::vector<std::string>& textures, bool body) {
    return MakeChoicesFrom(item, skin, textures, body, nullptr);
}

std::optional<std::string> HouseholdAppearance::TryReadEmbeddedMeshTexture(const CharacterSearchPath& skinsPath,
                                                                           const CharacterSearchPath* animationPath,
                                                                           const std::string& meshName, const TextureSet& textureSet) {
    const auto stem = Base::Path::GetFileName(std::string(Base::Trim(meshName)));
    const auto findMesh = [&](const CharacterSearchPath& path) {
        const CharacterFile* found = Base::Path::HasExtension(stem) ? path.Find(stem) : nullptr;
        if (found == nullptr) found = path.Find(stem + ".skn");
        if (found == nullptr) found = path.Find(stem + ".bmf");
        return found;
    };
    const CharacterFile* meshFile = findMesh(skinsPath);
    if (meshFile == nullptr && animationPath != nullptr) meshFile = findMesh(*animationPath);
    if (meshFile == nullptr) return std::nullopt;

    try {
        const auto bytes = meshFile->Read();
        const auto mesh = Base::EqualsOrdinalIgnoreCase(meshFile->Extension(), ".bmf") ? Mesh::ReadBinary(bytes, meshFile->Source())
                                                                                       : Mesh::ReadText(bytes, meshFile->Source());
        const auto candidate = Base::Path::GetFileNameWithoutExtension(std::string(Base::Trim(mesh.Texture)));
        if (candidate.empty() || Base::EqualsOrdinalIgnoreCase(candidate, "x") || Base::EqualsOrdinalIgnoreCase(candidate, "none"))
            return std::nullopt;
        if (HasExplicitToneTag(candidate)) return std::nullopt;
        const auto* canonical = textureSet.Find(candidate);
        if (canonical == nullptr) return std::nullopt;
        return *canonical;
    } catch (const SimsEngine::Formats::ResourceFormatException&) {
        return std::nullopt;
    } catch (const Base::InvalidDataException&) {
        return std::nullopt;
    } catch (const Base::ArgumentException&) {
        return std::nullopt;
    }
}

std::string HouseholdAppearance::StripSkinToneSuffix(const std::string& value) {
    if (EndsWithIgnoreCase(value, "lgt") || EndsWithIgnoreCase(value, "med") || EndsWithIgnoreCase(value, "drk"))
        return value.substr(0, value.size() - 3);
    return value;
}

bool HouseholdAppearance::ContainsRequiredStringsInOrder(const std::string& value, const std::string& first, const std::string& second) {
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c; };
    const auto find = [&](const std::string& required, std::size_t start) -> std::ptrdiff_t {
        for (std::size_t index = start; index + required.size() <= value.size(); index++) {
            bool matched = true;
            for (std::size_t offset = 0; offset < required.size(); offset++) {
                if (lower(value[index + offset]) == lower(required[offset])) continue;
                matched = false;
                break;
            }
            if (matched) return static_cast<std::ptrdiff_t>(index);
        }
        return -1;
    };
    const auto firstIndex = find(first, 0);
    if (firstIndex < 0) return false;
    return find(second, static_cast<std::size_t>(firstIndex) + first.size()) >= 0;
}

}  // namespace SimsSimulation
