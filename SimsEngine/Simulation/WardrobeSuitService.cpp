#include "SimsEngine/Simulation/WardrobeSuitService.hpp"

#include <algorithm>
#include <filesystem>
#include <mutex>

#include "Base/Exceptions.hpp"
#include "Base/Number.hpp"
#include "Base/Path.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Content/CharacterSearchPath.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/CharacterData.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/MeshFile.hpp"
#include "SimsEngine/Formats/ResourceReader.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "SimsEngine/Simulation/FanRainwear.hpp"
#include "SimsEngine/Simulation/InteractionBehaviorScope.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"

namespace SimsEngine::Simulation {

namespace {

using NameSet = Base::HashSet<std::string, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual>;
using NameMap = Base::Dictionary<std::string, std::string, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual>;

std::mutex PendingLock;

// ToLowerInvariant for the ASCII names that appear in character resources.
std::string Lower(std::string_view text) {
    std::string result(text);
    for (auto& c : result)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
    return result;
}

std::string TrimmedString(const std::optional<std::string>& value) {
    return value ? std::string(Base::Trim(*value)) : std::string();
}

bool StartsWithIgnoreCase(std::string_view text, std::string_view prefix) {
    return text.size() >= prefix.size() && Base::EqualsOrdinalIgnoreCase(text.substr(0, prefix.size()), prefix);
}

bool EndsWithIgnoreCase(std::string_view text, std::string_view end) {
    return text.size() >= end.size() && Base::EqualsOrdinalIgnoreCase(text.substr(text.size() - end.size()), end);
}

std::ptrdiff_t IndexOfIgnoreCase(std::string_view text, std::string_view part, std::size_t from = 0) {
    for (auto at = from; at + part.size() <= text.size(); at++)
        if (Base::EqualsOrdinalIgnoreCase(text.substr(at, part.size()), part)) return static_cast<std::ptrdiff_t>(at);
    return -1;
}

bool ContainsIgnoreCase(std::string_view text, std::string_view part) { return IndexOfIgnoreCase(text, part) >= 0; }

bool IsFolderUsable(const std::string& root) {
    std::error_code error;
    return std::filesystem::is_directory(root, error);
}

}  // namespace

const std::array<char, 6> WardrobeSuitService::CategoryCodes = {'b', 'f', 's', 'l', 'w', 'h'};

std::map<std::weak_ptr<Content::ObjectRegistry>, WardrobeSuitService::CachePointer,
         std::owner_less<std::weak_ptr<Content::ObjectRegistry>>>
    WardrobeSuitService::Catalogs;
std::map<std::weak_ptr<Content::ObjectRegistry>, Base::HashSet<std::uint32_t>,
         std::owner_less<std::weak_ptr<Content::ObjectRegistry>>>
    WardrobeSuitService::PendingPortraitRefreshes;

struct WardrobeSuitService::CatalogCache {
    std::vector<std::string> Appearances;
    NameSet AppearanceSet;
    std::vector<std::string> Textures;
    NameMap TextureSet;  // maps any casing to the stored spelling, like HashSet.TryGetValue
    NameMap PrimaryMeshByAppearance;
    Content::CharacterSearchPath::Pointer SkinsPath;
    Content::CharacterSearchPath::Pointer AnimPath;
    NameSet AccessorySuits;
};

class WardrobeSuitService::FanCatalogView : public FanRainwear::ICatalog {
public:
    explicit FanCatalogView(CachePointer cache) : cache_(std::move(cache)) {}
    bool HasSuit(const std::string& name) const override {
        return cache_->AppearanceSet.Contains(name) || cache_->AccessorySuits.Contains(name);
    }
    bool HasTexture(const std::string& name) const override { return cache_->TextureSet.ContainsKey(name); }

private:
    CachePointer cache_;
};

std::shared_ptr<const FanRainwear::ICatalog> WardrobeSuitService::FanCatalog(const Registry& registry) {
    auto cache = GetCatalog(registry);
    return cache ? std::make_shared<FanCatalogView>(std::move(cache)) : nullptr;
}

bool WardrobeSuitService::HasCatalog(const Registry& registry) { return GetCatalog(registry) != nullptr; }

std::vector<std::string> WardrobeSuitService::AppearanceNames(const Registry& registry) {
    const auto catalog = GetCatalog(registry);
    return catalog ? catalog->Appearances : std::vector<std::string>();
}

InteractionBehaviorRuntimeContext* WardrobeSuitService::BeginPersonScope(SimulationWorld& world, XPerson* person,
                                                                         InteractionBehaviorScope& scope) {
    auto& context = scope.RuntimeContext;
    const auto entry = ResolvePersonEntry(world.ObjectRegistry, person);
    PopulateContextFromEntry(world.ObjectRegistry, entry.get(), world.Language, context, true);
    if (!entry && person->SavedCharacter && !person->SavedCharacter->Parts.empty() &&
        !person->SavedCharacter->Parts[0].first.empty()) {
        const auto body = StripAprSuffix(person->SavedCharacter->Parts[0].first);
        const auto& tex = person->SavedCharacter->Parts[0].second;
        context.SetString(0x02, tex.empty() ? body : body + "," + tex);
    }
    return &context;
}

void WardrobeSuitService::PopulateContextFromEntry(const Registry& registry, const Content::ObjectEntry* entry,
                                                   std::uint8_t language, InteractionBehaviorRuntimeContext& context,
                                                   bool persistInitializedDefaults) {
    context.ClearStrings();
    if (!entry) return;
    const auto stringsId = entry->Definition[Formats::ObjdField::BodyStringsId];
    const auto* chunk = stringsId == 0 ? nullptr : entry->File->Find(Formats::ResourceType::Str, stringsId);
    const auto values = chunk ? Formats::StringTable::Read(*entry->File, *chunk).ForLanguage(language)
                              : std::vector<std::string>();
    const int count = std::max(35, static_cast<int>(values.size()));
    for (int i = 1; i <= count; i++)
        context.SetString(i, i <= static_cast<int>(values.size()) ? values[i - 1] : std::string());

    const auto body2 = TrimmedString(context.StringAt(0x02));
    const int genderMode = ResolveGenderMode(context, nullptr);
    if (body2.empty() || genderMode < 0 || genderMode > 1) return;
    const auto catalog = GetCatalog(registry);
    if (!catalog) return;

    const bool isChild = ResolveIsChild(context, nullptr);
    const auto skin = NormalizeSkin(context.StringAt(0x0f));
    const auto build = ExtractAdultBuild(body2);
    const auto isEmpty = [&context](int index) {
        const auto value = context.StringAt(index);
        return !value || value->empty();
    };
    bool dirty = false;
    if (isChild) {
        if (isEmpty(0x1f)) {
            context.SetString(0x1f, "ADDED");
            dirty = true;
        }
        if (isEmpty(0x23)) {
            context.SetString(0x23, "ADDED");
            dirty = true;
        }
    } else {
        if (isEmpty(0x1f)) {
            context.SetString(0x1f, FindFirstCategorySuit(*catalog, 'f', genderMode, false, build, skin).value_or("ADDED"));
            dirty = true;
        }
        if (isEmpty(0x23)) {
            context.SetString(0x23, FindFirstCategorySuit(*catalog, 'h', genderMode, false, build, skin).value_or("ADDED"));
            dirty = true;
        }
    }
    if (isEmpty(0x22)) {
        context.SetString(0x22, FindFirstCategorySuit(*catalog, 'w', genderMode, isChild, build, skin).value_or("ADDED"));
        dirty = true;
    }
    if (dirty && persistInitializedDefaults && registry) PersistContextToEntry(registry, *entry, language, context);
}

void WardrobeSuitService::EndPersonScope(SimulationWorld& world, XPerson* person, InteractionBehaviorScope& scope,
                                         bool commit) {
    if (!commit || !scope.QueryContext) return;
    const auto& registry = world.ObjectRegistry;
    const auto entry = person ? ResolvePersonEntry(registry, person) : nullptr;
    CommitContext(registry, entry.get(), world.Language, *scope.QueryContext, person);
}

std::shared_ptr<const Formats::IffFile> WardrobeSuitService::CommitContextToFile(
    const Registry& registry, const std::shared_ptr<const Formats::IffFile>& file, std::uint16_t bodyStringsId,
    std::uint8_t language, const InteractionBehaviorRuntimeContext& context) {
    if (const auto catalog = GetCatalog(registry)) {
        // SyncDependentBodyStrings mutates the context, as the C# does through its reference.
        SyncDependentBodyStrings(*catalog, const_cast<InteractionBehaviorRuntimeContext&>(context));
    }
    const auto values = ExtractOneBasedStrings(context);
    if (bodyStringsId == 0) return file;
    const auto* existingChunk = file->Find(Formats::ResourceType::Str, bodyStringsId);
    if (existingChunk) {
        const auto encoded = Formats::StringTable::Read(*file, *existingChunk).WriteLanguageValues(values, language);
        return std::make_shared<const Formats::IffFile>(
            file->WithChunkDataResized(Formats::ResourceType::Str, bodyStringsId, encoded));
    }
    const auto encoded = Formats::StringTable::CreateLanguageValues(values, language);
    return std::make_shared<const Formats::IffFile>(
        file->WithAddedChunk(Formats::ResourceType::Str, bodyStringsId, encoded));
}

void WardrobeSuitService::CommitContext(const Registry& registry, const Content::ObjectEntry* entry,
                                        std::uint8_t language, const InteractionBehaviorRuntimeContext& context,
                                        XPerson* person) {
    if (const auto catalog = GetCatalog(registry))
        SyncDependentBodyStrings(*catalog, const_cast<InteractionBehaviorRuntimeContext&>(context));
    if (registry && entry) {
        PersistContextToEntry(registry, *entry, language, context);
        if (entry->Scan == Content::ObjectScan::People) RecordPendingPortraitRefresh(registry, entry->Guid());
    }
    if (person) RefreshPersonCharacterFromContext(person, context);
}

void WardrobeSuitService::RecordPendingPortraitRefresh(const Registry& registry, std::uint32_t guid) {
    const std::lock_guard lock(PendingLock);
    PendingPortraitRefreshes[registry].Add(guid);
}

std::vector<std::uint32_t> WardrobeSuitService::DrainPendingPortraitGuids(const Registry& registry) {
    if (!registry) return {};
    const std::lock_guard lock(PendingLock);
    const auto found = PendingPortraitRefreshes.find(registry);
    if (found == PendingPortraitRefreshes.end() || found->second.Count() == 0) return {};
    std::vector<std::uint32_t> guids;
    for (const auto guid : found->second) guids.push_back(guid);
    found->second.Clear();
    return guids;
}

std::shared_ptr<const InteractionBehaviorActionList> WardrobeSuitService::GetActionList(
    SimulationWorld& world, XPerson* person, InteractionBehaviorRuntimeContext* context, int listIndex,
    bool headsList) {
    const auto& registry = world.ObjectRegistry;
    const auto catalog = GetCatalog(registry);
    if (!catalog) {
        if (!headsList && person && person->SavedCharacter) {
            std::vector<std::shared_ptr<const InteractionBehaviorAction>> fallbackSuits;
            for (const auto& part : person->SavedCharacter->ExtraParts)
                if (!part.first.empty())
                    fallbackSuits.push_back(std::make_shared<InteractionBehaviorAction>(std::string(), part.first));
            if (!fallbackSuits.empty())
                return std::make_shared<InteractionBehaviorActionList>(std::move(fallbackSuits));
        }
        return nullptr;
    }
    if (!headsList && static_cast<std::uint32_t>(listIndex) >= CategoryCodes.size()) return nullptr;

    InteractionBehaviorRuntimeContext local;
    InteractionBehaviorRuntimeContext* effectiveContext;
    if (context && context->StringCount() > 0) {
        effectiveContext = context;
    } else {
        effectiveContext = &local;
        if (person)
            PopulateContextFromEntry(registry, ResolvePersonEntry(registry, person).get(), world.Language, local,
                                     false);
    }
    const int genderMode = ResolveGenderMode(*effectiveContext, person);
    const bool isChild = ResolveIsChild(*effectiveContext, person);
    const auto skin = NormalizeSkin(effectiveContext->StringAt(0x0f));
    if (headsList)
        return std::make_shared<InteractionBehaviorActionList>(BuildHeadActions(*catalog, genderMode, isChild, skin));

    const auto category = CategoryCodes[listIndex];
    const auto choices = BuildCategoryChoices(*catalog, category, genderMode, isChild, skin);
    std::vector<std::shared_ptr<const InteractionBehaviorAction>> actions;
    actions.reserve(choices.size());
    for (const auto& choice : choices)
        actions.push_back(std::make_shared<InteractionBehaviorAction>(choice.Appearance, "BODY=" + choice.BodyTexture));
    return std::make_shared<InteractionBehaviorActionList>(std::move(actions));
}

std::vector<WardrobeSuitService::SuitChoice> WardrobeSuitService::GetChoices(
    const Registry& registry, std::uint8_t language, XPerson* subject, bool pet, int outfitType,
    const std::optional<std::string>& gameRootFallback) {
    const auto catalog = GetCatalog(registry, gameRootFallback);
    if (!catalog) return {};
    if (!pet && static_cast<std::uint32_t>(outfitType) >= CategoryCodes.size()) return {};
    InteractionBehaviorRuntimeContext context;
    PopulateContextFromEntry(registry, ResolvePersonEntry(registry, subject).get(), language, context, false);
    int genderMode = ResolveGenderMode(context, subject);
    if (pet && (genderMode < 2 || genderMode > 5)) {
        const auto gender = (*subject)[PersonData::Gender];
        genderMode = (gender & 2) != 0 ? 2 : (gender & 4) != 0 ? 4 : genderMode;
    }
    const bool isChild = !pet && ResolveIsChild(context, subject);
    const auto skin = pet ? std::string() : NormalizeSkin(context.StringAt(0x0f));
    const char category = pet ? 'b' : CategoryCodes[outfitType];
    return BuildCategoryChoices(*catalog, category, genderMode, isChild, skin);
}

int WardrobeSuitService::ResolvePersonGenderMode(const Registry& registry, std::uint8_t language, XPerson* person) {
    InteractionBehaviorRuntimeContext context;
    PopulateContextFromEntry(registry, ResolvePersonEntry(registry, person).get(), language, context, false);
    return ResolveGenderMode(context, person);
}

std::vector<std::shared_ptr<const InteractionBehaviorAction>> WardrobeSuitService::BuildHeadActions(
    const CatalogCache& catalog, int genderMode, bool isChild, const std::string& skin) {
    std::vector<std::shared_ptr<const InteractionBehaviorAction>> result;
    if (genderMode < 0 || genderMode > 1 || skin.empty()) return result;
    const char expectedGender = genderMode == 0 ? 'm' : 'f';
    const char expectedAge = isChild ? 'c' : 'a';
    for (const auto& appearance : catalog.Appearances) {
        if (appearance.size() < 6) continue;
        if (FoldAscii(appearance[0]) != 'c') continue;
        if (FoldAscii(appearance[1]) == 't') continue;
        const char g = FoldAscii(appearance[4]);
        if (g != expectedGender && g != 'u') continue;
        if (FoldAscii(appearance[5]) != expectedAge) continue;
        const auto prefix = ExtractBasePrefix(appearance, 6);
        bool matched = false;
        for (const auto& texture : catalog.Textures) {
            if (ContainsInOrder(texture, prefix, skin)) {
                matched = true;
                result.push_back(std::make_shared<InteractionBehaviorAction>(appearance, "BODY=" + texture));
            }
        }
        if (!matched)
            if (const auto fallback = ResolveToneNeutralTexture(catalog, appearance, prefix))
                result.push_back(std::make_shared<InteractionBehaviorAction>(appearance, "BODY=" + *fallback));
    }
    return result;
}

std::vector<WardrobeSuitService::SuitChoice> WardrobeSuitService::BuildCategoryChoices(
    const CatalogCache& catalog, char category, int genderMode, bool isChild, const std::string& skin) {
    std::vector<SuitChoice> result;
    if (genderMode >= 2 && genderMode <= 5) {
        if (category != 'b') return result;
        const std::string_view species = genderMode < 4 ? "dog" : "cat";
        for (const auto& appearance : catalog.Appearances) {
            if (appearance.size() < 7 || FoldAscii(appearance[0]) != 'b') continue;
            if (!Base::EqualsOrdinalIgnoreCase(std::string_view(appearance).substr(4, 3), species)) continue;
            const auto texPrefix = appearance.substr(0, 7);
            for (const auto& texture : catalog.Textures)
                if (StartsWithIgnoreCase(texture, texPrefix)) result.push_back({appearance, texture, std::string()});
        }
        return result;
    }
    if (genderMode < 0 || genderMode > 1 || skin.empty()) return result;
    const char expectedGender = genderMode == 0 ? 'm' : 'f';
    const char expectedAge = isChild ? 'c' : 'a';
    for (const auto& appearance : catalog.Appearances) {
        if (appearance.size() < 9 || FoldAscii(appearance[0]) != category) continue;
        const char g = FoldAscii(appearance[4]);
        if (g != expectedGender && g != 'u') continue;
        if (FoldAscii(appearance[5]) != expectedAge) continue;
        const auto prefix = ExtractBasePrefix(appearance, 9);
        const auto handGroup = ResolveHandSuffix(catalog, appearance, skin);
        bool matched = false;
        for (const auto& texture : catalog.Textures) {
            if (ContainsInOrder(texture, prefix, skin)) {
                matched = true;
                result.push_back({appearance, texture, handGroup});
            }
        }
        if (!matched)
            if (const auto fallback = ResolveToneNeutralTexture(catalog, appearance, prefix))
                result.push_back({appearance, *fallback, handGroup});
    }
    return result;
}

std::string WardrobeSuitService::ExtractBasePrefix(const std::string& appearance, int minChars) {
    const auto sep = appearance.find_first_of("_-");
    std::string head = sep != std::string::npos ? appearance.substr(0, sep) : appearance;
    if (EndsWithIgnoreCase(head, "lgt") || EndsWithIgnoreCase(head, "med") || EndsWithIgnoreCase(head, "drk"))
        head.resize(head.size() - 3);
    return static_cast<int>(head.size()) >= minChars ? head.substr(0, minChars) : head;
}

bool WardrobeSuitService::ContainsInOrder(const std::string& value, const std::string& first,
                                          const std::string& second) {
    const auto idx1 = IndexOfIgnoreCase(value, first);
    if (idx1 < 0) return false;
    return IndexOfIgnoreCase(value, second, static_cast<std::size_t>(idx1) + first.size()) >= 0;
}

std::optional<std::string> WardrobeSuitService::ResolveToneNeutralTexture(const CatalogCache& catalog,
                                                                          const std::string& appearance,
                                                                          const std::string& prefix) {
    for (const auto& texture : catalog.Textures)
        if (ContainsInOrder(texture, prefix, "lgt") || ContainsInOrder(texture, prefix, "med") ||
            ContainsInOrder(texture, prefix, "drk"))
            return std::nullopt;

    if (const auto* meshName = catalog.PrimaryMeshByAppearance.Find(appearance)) {
        const auto stem = Base::Path::GetFileName(std::string(Base::Trim(*meshName)));
        const auto findMesh = [](const Content::CharacterSearchPath& path,
                                 const std::string& s) -> const Content::CharacterFile* {
            const Content::CharacterFile* file = Base::Path::HasExtension(s) ? path.Find(s) : nullptr;
            if (!file) file = path.Find(s + ".skn");
            if (!file) file = path.Find(s + ".bmf");
            return file;
        };
        const auto* meshFile = findMesh(*catalog.SkinsPath, stem);
        if (!meshFile) meshFile = findMesh(*catalog.AnimPath, stem);
        if (meshFile) {
            try {
                const auto bytes = meshFile->Read();
                const auto mesh = Base::EqualsOrdinalIgnoreCase(meshFile->Extension(), ".bmf")
                                      ? Formats::Mesh::ReadBinary(bytes, meshFile->Source())
                                      : Formats::Mesh::ReadText(bytes, meshFile->Source());
                const auto candidate =
                    Base::Path::GetFileNameWithoutExtension(std::string(Base::Trim(mesh.Texture)));
                if (!candidate.empty() && !Base::EqualsOrdinalIgnoreCase(candidate, "x") &&
                    !Base::EqualsOrdinalIgnoreCase(candidate, "none") && !ContainsIgnoreCase(candidate, "lgt") &&
                    !ContainsIgnoreCase(candidate, "med") && !ContainsIgnoreCase(candidate, "drk")) {
                    if (const auto* resolved = catalog.TextureSet.Find(candidate)) return *resolved;
                }
            } catch (const Formats::ResourceFormatException&) {
            } catch (const Base::InvalidDataException&) {
            } catch (const Base::ArgumentException&) {
            }
        }
    }
    const auto* exact = catalog.TextureSet.Find(appearance);
    return exact ? std::optional<std::string>(*exact) : std::nullopt;
}

void WardrobeSuitService::SyncDependentBodyStrings(const CatalogCache& catalog,
                                                   InteractionBehaviorRuntimeContext& context) {
    const int genderMode = ResolveGenderMode(context, nullptr);
    if (genderMode >= 2 && genderMode <= 5) {
        context.SetString(0x03, "NONE");
        for (int idx = 0x10; idx <= 0x23; idx++) context.SetString(idx, "NONE");
        return;
    }
    if (genderMode < 0 || genderMode > 1) return;

    const bool isChild = ResolveIsChild(context, nullptr);
    const auto skin = NormalizeSkin(context.StringAt(0x0f));
    if (skin.empty()) return;

    const auto everyday = TrimmedString(context.StringAt(0x02));
    const auto bodyAppearance = ExtractAppearanceName(everyday);
    if (bodyAppearance.empty()) return;

    const char genderChar = genderMode == 0 ? 'm' : 'f';
    const char handMeshGender = isChild ? 'u' : genderChar;
    const auto handTextureSuffix = ResolveHandSuffix(catalog, bodyAppearance, skin);
    const auto openTex = ResolveHandTextureName(catalog, "huao", handTextureSuffix, skin);
    const auto pointTex = ResolveHandTextureName(catalog, "huap", handTextureSuffix, skin);
    const auto fistTex = ResolveHandTextureName(catalog, "huac", handTextureSuffix, skin);
    const auto hand = [&](char side, char kind, const std::string& texture) {
        return std::string("H") + handMeshGender + side + kind + ",HAND=" + texture;
    };
    context.SetString(0x12, hand('L', 'O', openTex));
    context.SetString(0x13, hand('R', 'O', openTex));
    context.SetString(0x14, hand('L', 'P', pointTex));
    context.SetString(0x15, hand('R', 'P', pointTex));
    context.SetString(0x16, hand('L', 'C', fistTex));
    context.SetString(0x17, hand('R', 'C', fistTex));

    const auto isEmpty = [&context](int index) {
        const auto value = context.StringAt(index);
        return !value || value->empty();
    };
    if (isChild) {
        const bool hasNude = catalog.AppearanceSet.Contains("nuchd_01");
        auto nudeTex = FindMatchingTexture(catalog, "nuchd" + skin + "_");
        if (!nudeTex) nudeTex = FindMatchingTexture(catalog, "nuchd" + skin);
        if (hasNude && nudeTex) context.SetString(0x10, "nuchd_01,BODY=" + *nudeTex);
        auto undiesTex = FindMatchingTexture(catalog, std::string("u") + genderChar + "chd" + skin + "_");
        if (!undiesTex) undiesTex = FindMatchingTexture(catalog, "uuchd" + skin + "_");
        if (hasNude && undiesTex) context.SetString(0x11, "nuchd_01,BODY=" + *undiesTex);
        if (isEmpty(0x1f)) context.SetString(0x1f, "ADDED");
        if (isEmpty(0x23)) context.SetString(0x23, "ADDED");
        if (isEmpty(0x22))
            context.SetString(0x22, FindFirstCategorySuit(catalog, 'w', genderMode, true, std::string(), skin)
                                        .value_or("ADDED"));
        return;
    }

    const auto build = ExtractAdultBuild(everyday);
    if (build.size() == 3) {
        const std::string nudeCandidate =
            Base::EqualsOrdinalIgnoreCase(build, "skn") ? std::string("nuskn_01")
                                                        : std::string("n") + genderChar + build + "_01";
        const std::string nudePrefix = std::string("n") + genderChar + build + skin;
        auto nudeTex = FindMatchingTexture(catalog, nudePrefix + "_");
        if (!nudeTex) nudeTex = FindMatchingTexture(catalog, nudePrefix);
        if (catalog.AppearanceSet.Contains(nudeCandidate) && nudeTex)
            context.SetString(0x10, nudeCandidate + ",BODY=" + *nudeTex);
        const auto undiesTex = FindMatchingTexture(catalog, std::string("u") + genderChar + build + skin + "_");
        if (catalog.AppearanceSet.Contains(nudeCandidate) && undiesTex)
            context.SetString(0x11, nudeCandidate + ",BODY=" + *undiesTex);
        SyncAdultCategorySlot(catalog, context, 0x1f, 'f', genderMode, build, skin, true);
        SyncAdultCategorySlot(catalog, context, 0x20, 's', genderMode, build, skin, false);
        SyncAdultCategorySlot(catalog, context, 0x21, 'l', genderMode, build, skin, false);
        SyncAdultCategorySlot(catalog, context, 0x22, 'w', genderMode, build, skin, true);
        SyncAdultCategorySlot(catalog, context, 0x23, 'h', genderMode, build, skin, true);
    }
}

void WardrobeSuitService::SyncAdultCategorySlot(const CatalogCache& catalog, InteractionBehaviorRuntimeContext& context,
                                                int oneBasedSlot, char category, int genderMode,
                                                const std::string& build, const std::string& skin,
                                                bool fallbackAdded) {
    const auto current = TrimmedString(context.StringAt(oneBasedSlot));
    if (current.empty()) {
        if (const auto initial = FindFirstCategorySuit(catalog, category, genderMode, false, build, skin))
            context.SetString(oneBasedSlot, *initial);
        else if (fallbackAdded)
            context.SetString(oneBasedSlot, "ADDED");
        return;
    }
    if (Base::EqualsOrdinalIgnoreCase(current, "ADDED") || Base::EqualsOrdinalIgnoreCase(current, "NONE")) return;

    // Outfits from another adult body build remain valid; only replace on gender, age, or skin mismatch.
    const auto app = ExtractAppearanceName(current);
    if (app.size() < 9) return;
    const char expectedGender = genderMode == 0 ? 'm' : 'f';
    const char g = FoldAscii(app[4]);
    const auto comma = current.find(',');
    const auto binding = comma != std::string::npos ? current.substr(comma + 1) : std::string();
    const bool skinMismatch = !binding.empty() && !ContainsIgnoreCase(binding, skin);
    if ((g != expectedGender && g != 'u') || FoldAscii(app[5]) != 'a' || skinMismatch) {
        const auto replacement = FindFirstCategorySuit(catalog, category, genderMode, false, build, skin);
        context.SetString(oneBasedSlot, replacement.value_or(fallbackAdded ? "ADDED" : ""));
    }
}

std::optional<std::string> WardrobeSuitService::FindFirstCategorySuit(const CatalogCache& catalog, char category,
                                                                      int genderMode, bool isChild,
                                                                      const std::string& build,
                                                                      const std::string& skin) {
    if (genderMode < 0 || genderMode > 1 || skin.empty()) return std::nullopt;
    const char expectedGender = genderMode == 0 ? 'm' : 'f';
    const char expectedAge = isChild ? 'c' : 'a';
    for (const auto& appearance : catalog.Appearances) {
        if (appearance.size() < 9 || FoldAscii(appearance[0]) != category) continue;
        const char g = FoldAscii(appearance[4]);
        if (g != expectedGender && g != 'u') continue;
        if (FoldAscii(appearance[5]) != expectedAge) continue;
        if (!isChild && build.size() == 3 &&
            !Base::EqualsOrdinalIgnoreCase(std::string_view(appearance).substr(6, 3), build))
            continue;
        const auto texPrefix = appearance.substr(0, 9) + skin;
        if (const auto tex = FindMatchingTexture(catalog, texPrefix)) return appearance + ",BODY=" + *tex;
    }
    if (!isChild && build.size() == 3) return FindFirstCategorySuit(catalog, category, genderMode, false, std::string(), skin);
    return std::nullopt;
}

std::optional<std::string> WardrobeSuitService::FindMatchingTexture(const CatalogCache& catalog,
                                                                    const std::string& prefix) {
    for (const auto& texture : catalog.Textures)
        if (StartsWithIgnoreCase(texture, prefix)) return texture;
    return std::nullopt;
}

std::string WardrobeSuitService::ResolveHandSuffix(const CatalogCache& catalog, const std::string& appearance,
                                                   const std::string& skin) {
    const auto underscore = appearance.find('_');
    if (underscore != std::string::npos && underscore + 1 < appearance.size()) {
        const auto rawWithUnderscore = appearance.substr(underscore);
        const auto rawWithoutUnderscore = appearance.substr(underscore + 1);
        if (catalog.TextureSet.ContainsKey("huao" + rawWithUnderscore)) return rawWithUnderscore;
        if (catalog.TextureSet.ContainsKey("huao" + rawWithoutUnderscore)) return rawWithoutUnderscore;
    }
    return skin;
}

std::string WardrobeSuitService::ResolveHandTextureName(const CatalogCache& catalog, const std::string& prefix4,
                                                        const std::string& suffix, const std::string& skin) {
    if (!suffix.empty() && catalog.TextureSet.ContainsKey(prefix4 + suffix)) return Lower(prefix4 + suffix);
    return Lower(prefix4 + skin);
}

void WardrobeSuitService::PersistContextToEntry(const Registry& registry, const Content::ObjectEntry& entry,
                                                std::uint8_t language,
                                                const InteractionBehaviorRuntimeContext& context) {
    const auto stringsId = entry.Definition[Formats::ObjdField::BodyStringsId];
    if (stringsId == 0) return;
    const auto updatedFile = CommitContextToFile(registry, entry.File, stringsId, language, context);
    registry->ReplaceEntryFile(entry.Guid(), updatedFile);
}

std::vector<std::string> WardrobeSuitService::ExtractOneBasedStrings(const InteractionBehaviorRuntimeContext& context) {
    const int count = std::max(35, context.StringCount());
    std::vector<std::string> values;
    values.reserve(count);
    for (int i = 1; i <= count; i++) values.push_back(context.StringAt(i).value_or(""));
    return values;
}

void WardrobeSuitService::RefreshPersonCharacterFromContext(XPerson* person,
                                                            const InteractionBehaviorRuntimeContext& context) {
    const auto bodySpec = TrimmedString(context.StringAt(0x02));
    if (bodySpec.empty()) return;
    const auto headSpec = TrimmedString(context.StringAt(0x03));
    const auto leftHandSpec = TrimmedString(context.StringAt(0x12));
    const auto rightHandSpec = TrimmedString(context.StringAt(0x13));
    const int genderMode = ResolveGenderMode(context, person);
    if (genderMode >= 0) person->AnimatorBodyStringMode = static_cast<std::int16_t>(genderMode);

    Formats::PersonCharacter character;
    if (person->SavedCharacter) {
        character = *person->SavedCharacter;
    } else {
        character.Parts.assign(5, {std::string(), std::string()});
        character.Names = {std::string(), std::string(), std::string()};
        character.Value0x190 = 3;
        character.Values.assign(9, 0.0f);
    }
    auto parts = character.Parts.size() >= 5
                     ? character.Parts
                     : std::vector<Formats::PersonCharacter::Pair>(5, {std::string(), std::string()});
    const auto pair = [](const std::string& specification) {
        const auto parsed = ParsePartPair(specification);
        return Formats::PersonCharacter::Pair{parsed.First, parsed.Second};
    };
    const auto isNone = [](const std::string& value) { return Base::EqualsOrdinalIgnoreCase(value, "NONE"); };
    parts[0] = pair(bodySpec);
    const bool pet = genderMode >= 2 && genderMode <= 5;
    if (pet) {
        parts[2] = {std::string(), std::string()};
        parts[3] = {std::string(), std::string()};
        parts[4] = {std::string(), std::string()};
    } else {
        if (!leftHandSpec.empty() && !isNone(leftHandSpec)) parts[2] = pair(leftHandSpec);
        if (!rightHandSpec.empty() && !isNone(rightHandSpec)) parts[3] = pair(rightHandSpec);
        if (!headSpec.empty() && !isNone(headSpec)) parts[4] = pair(headSpec);
    }
    character.Parts = parts;
    person->SavedCharacter = character;

    if (person->PresentationCharacter && ((*person)[PersonData::CurrentOutfit] == 0 || pet)) {
        auto presentation = *person->PresentationCharacter;
        auto presParts = presentation.Parts.size() >= 5 ? presentation.Parts : parts;
        presParts[0] = parts[0];
        presParts[2] = parts[2];
        presParts[3] = parts[3];
        if (!parts[4].first.empty() || pet) presParts[4] = parts[4];
        presentation.Parts = std::move(presParts);
        person->PresentationCharacter = std::move(presentation);
    }
}

WardrobeSuitService::PartPair WardrobeSuitService::ParsePartPair(const std::string& specification) {
    const auto comma = specification.find(',');
    const std::string appearance(
        Base::Trim(comma != std::string::npos ? specification.substr(0, comma) : specification));
    const std::string binding(comma != std::string::npos ? Base::Trim(specification.substr(comma + 1)) : "");
    return {appearance, binding};
}

std::string WardrobeSuitService::StripAprSuffix(const std::string& value) {
    return EndsWithIgnoreCase(value, ".apr") ? value.substr(0, value.size() - 4) : value;
}

std::string WardrobeSuitService::ExtractAppearanceName(const std::string& bodyString) {
    const auto comma = bodyString.find(',');
    const std::string app(Base::Trim(comma != std::string::npos ? bodyString.substr(0, comma) : bodyString));
    return StripAprSuffix(app);
}

std::string WardrobeSuitService::ExtractAdultBuild(const std::string& bodyString) {
    const auto app = ExtractAppearanceName(bodyString);
    if (app.size() < 9 || FoldAscii(app[5]) != 'a') return {};
    const auto build = Lower(app.substr(6, 3));
    return build == "skn" || build == "fit" || build == "fat" ? build : std::string();
}

int WardrobeSuitService::ResolveGenderMode(const InteractionBehaviorRuntimeContext& context, XPerson* person) {
    const auto raw = Lower(TrimmedString(context.StringAt(0x0d)));
    int mapped = -1;
    if (raw == "male") mapped = 0;
    else if (raw == "female") mapped = 1;
    else if (raw == "dogmale") mapped = 2;
    else if (raw == "dogfemale") mapped = 3;
    else if (raw == "catmale") mapped = 4;
    else if (raw == "catfemale") mapped = 5;
    if (mapped >= 0) return mapped;
    if (!person) return -1;
    const int mode = person->AnimatorBodyStringMode;
    const auto gender = (*person)[PersonData::Gender];
    if (mode >= 0 && mode <= 5 && (mode > 0 || gender == 0)) {
        if ((gender & 2) != 0) return (gender & 1) != 0 ? 3 : 2;
        if ((gender & 4) != 0) return (gender & 1) != 0 ? 5 : 4;
        if (mode > 0) return mode;
        return gender != 0 ? 1 : 0;
    }
    if ((gender & 2) != 0) return (gender & 1) != 0 ? 3 : 2;
    if ((gender & 4) != 0) return (gender & 1) != 0 ? 5 : 4;
    return gender != 0 ? 1 : 0;
}

bool WardrobeSuitService::ResolveIsChild(const InteractionBehaviorRuntimeContext& context, XPerson* person) {
    const auto rawAge = TrimmedString(context.StringAt(0x0e));
    if (const auto parsedAge = Base::TryParseInt32(rawAge); parsedAge && *parsedAge > 0) return *parsedAge < 18;
    const auto typeToken = TrimmedString(context.StringAt(0x01));
    if (Base::EqualsOrdinalIgnoreCase(typeToken, "child")) return true;
    if (Base::EqualsOrdinalIgnoreCase(typeToken, "adult")) return false;
    if (!person) return false;
    const auto age = (*person)[PersonData::PersonAge];
    return age > 0 && age < 18;
}

std::string WardrobeSuitService::NormalizeSkin(const std::optional<std::string>& rawSkin) {
    return Lower(TrimmedString(rawSkin));
}

std::shared_ptr<const Content::ObjectEntry> WardrobeSuitService::ResolvePersonEntry(const Registry& registry,
                                                                                    XPerson* person) {
    if (registry && person->TypeRecord) return registry->Find(static_cast<std::uint32_t>(person->TypeRecord->Key));
    return nullptr;
}

WardrobeSuitService::CachePointer WardrobeSuitService::GetCatalog(
    const Registry& registry, const std::optional<std::string>& gameRootFallback) {
    if (!registry) return nullptr;
    const auto gameRoot = registry->GameRoot() ? registry->GameRoot() : gameRootFallback;
    if (!gameRoot || gameRoot->empty() || !IsFolderUsable(*gameRoot)) return nullptr;
    const auto found = Catalogs.find(registry);
    if (found != Catalogs.end()) return found->second;
    auto built = BuildCatalog(registry->GameRoot() ? *registry->GameRoot() : *gameRoot, registry);
    Catalogs[registry] = built;
    return built;
}

WardrobeSuitService::CachePointer WardrobeSuitService::BuildCatalog(const std::string& gameRoot,
                                                                    const Registry& registry) {
    auto catalog = std::make_shared<CatalogCache>();
    catalog->SkinsPath = Content::CharacterSearchPath::Skins(gameRoot, registry.get());
    catalog->AnimPath = Content::CharacterSearchPath::Animation(gameRoot, registry.get());

    std::vector<const Content::CharacterFile*> files;
    for (const auto& file : catalog->SkinsPath->Files()) files.push_back(&file);
    for (const auto& file : catalog->AnimPath->Files()) files.push_back(&file);
    for (const auto* file : files) {
        const bool isCmx = Base::EqualsOrdinalIgnoreCase(file->Extension(), ".cmx");
        const bool isBcf = !isCmx && Base::EqualsOrdinalIgnoreCase(file->Extension(), ".bcf");
        if (!isCmx && !isBcf) continue;
        Formats::CharacterData data;
        try {
            const auto bytes = file->Read();
            data = isCmx ? Formats::CharacterData::ReadText(bytes, file->Source())
                         : Formats::CharacterData::ReadBinary(bytes, file->Source());
        } catch (const Formats::ResourceFormatException&) {
            continue;
        } catch (const Base::InvalidDataException&) {
            continue;
        } catch (const Base::ArgumentException&) {
            continue;
        } catch (const Base::FormatException&) {
            continue;
        }
        for (const auto& appearance : data.Appearances) {
            const std::string name(Base::Trim(appearance.Name));
            if (StartsWithIgnoreCase(name, "suit-")) catalog->AccessorySuits.Add(name);
            if (name.empty() || StartsWithIgnoreCase(name, "suit-")) continue;
            if (!catalog->AppearanceSet.Add(name)) continue;
            catalog->Appearances.push_back(name);
            const Formats::Binding* primary = nullptr;
            const auto firstBinding = [&appearance](auto predicate) -> const Formats::Binding* {
                for (const auto& binding : appearance.Bindings)
                    if (predicate(binding)) return &binding;
                return nullptr;
            };
            if (FoldAscii(name[0]) == 'c') {
                primary = firstBinding([](const Formats::Binding& b) { return ContainsIgnoreCase(b.Mesh, "HEAD-HEAD"); });
                if (!primary)
                    primary = firstBinding([](const Formats::Binding& b) { return Base::EqualsOrdinalIgnoreCase(b.Bone, "HEAD"); });
            } else {
                primary = firstBinding([](const Formats::Binding& b) { return ContainsIgnoreCase(b.Mesh, "BODY"); });
                if (!primary)
                    primary = firstBinding([](const Formats::Binding& b) { return Base::EqualsOrdinalIgnoreCase(b.Bone, "PELVIS"); });
            }
            if (primary && !Base::Trim(primary->Mesh).empty())
                catalog->PrimaryMeshByAppearance.Set(name, std::string(Base::Trim(primary->Mesh)));
        }
    }

    const auto texturesPath = Content::CharacterSearchPath::Textures(gameRoot, registry.get());
    for (const auto& file : texturesPath->Files()) {
        if (!Base::EqualsOrdinalIgnoreCase(file.Extension(), ".bmp") &&
            !Base::EqualsOrdinalIgnoreCase(file.Extension(), ".tga"))
            continue;
        const auto baseName = Base::Path::GetFileNameWithoutExtension(file.Name());
        if (!baseName.empty() && catalog->TextureSet.TryAdd(baseName, baseName)) catalog->Textures.push_back(baseName);
    }
    return catalog;
}

char WardrobeSuitService::FoldAscii(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c; }

}  // namespace SimsEngine::Simulation
