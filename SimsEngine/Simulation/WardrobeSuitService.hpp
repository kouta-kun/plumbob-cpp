#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/FanRainwear.hpp"
#include <map>

namespace SimsEngine::Simulation {

class WardrobeSuitService {
public:
    using Registry = std::shared_ptr<Content::ObjectRegistry>;

    struct SuitChoice {
        std::string Appearance;
        std::string BodyTexture;
        std::string HandTexture;
        friend bool operator==(const SuitChoice&, const SuitChoice&) = default;
    };

private:
    struct CatalogCache;  // defined in WardrobeSuitService.cpp
    class FanCatalogView;  // defined in WardrobeSuitService.cpp
    using CachePointer = std::shared_ptr<CatalogCache>;

    static const std::array<char, 6> CategoryCodes;
    // ConditionalWeakTable
    static std::map<std::weak_ptr<Content::ObjectRegistry>, CachePointer,
                    std::owner_less<std::weak_ptr<Content::ObjectRegistry>>>
        Catalogs;
    static std::map<std::weak_ptr<Content::ObjectRegistry>, Base::HashSet<std::uint32_t>,
                    std::owner_less<std::weak_ptr<Content::ObjectRegistry>>>
        PendingPortraitRefreshes;

public:
    static std::shared_ptr<const FanRainwear::ICatalog> FanCatalog(const Registry& registry);
    static bool HasCatalog(const Registry& registry);
    static std::vector<std::string> AppearanceNames(const Registry& registry);
    static InteractionBehaviorRuntimeContext* BeginPersonScope(SimulationWorld& world, XPerson* person,
                                                               InteractionBehaviorScope& scope);
    static void PopulateContextFromEntry(const Registry& registry, const Content::ObjectEntry* entry,
                                         std::uint8_t language, InteractionBehaviorRuntimeContext& context,
                                         bool persistInitializedDefaults);
    static void EndPersonScope(SimulationWorld& world, XPerson* person, InteractionBehaviorScope& scope, bool commit);
    static std::shared_ptr<const Formats::IffFile> CommitContextToFile(
        const Registry& registry, const std::shared_ptr<const Formats::IffFile>& file, std::uint16_t bodyStringsId,
        std::uint8_t language, const InteractionBehaviorRuntimeContext& context);
    static void CommitContext(const Registry& registry, const Content::ObjectEntry* entry, std::uint8_t language,
                              const InteractionBehaviorRuntimeContext& context, XPerson* person);

private:
    static void RecordPendingPortraitRefresh(const Registry& registry, std::uint32_t guid);

public:
    static std::vector<std::uint32_t> DrainPendingPortraitGuids(const Registry& registry);
    static std::shared_ptr<const InteractionBehaviorActionList> GetActionList(
        SimulationWorld& world, XPerson* person, InteractionBehaviorRuntimeContext* context, int listIndex,
        bool headsList = false);
    static std::vector<SuitChoice> GetChoices(const Registry& registry, std::uint8_t language, XPerson* subject,
                                              bool pet, int outfitType,
                                              const std::optional<std::string>& gameRootFallback = std::nullopt);
    static int ResolvePersonGenderMode(const Registry& registry, std::uint8_t language, XPerson* person);

private:
    static std::vector<std::shared_ptr<const InteractionBehaviorAction>> BuildHeadActions(
        const CatalogCache& catalog, int genderMode, bool isChild, const std::string& skin);
    static std::vector<SuitChoice> BuildCategoryChoices(const CatalogCache& catalog, char category, int genderMode,
                                                        bool isChild, const std::string& skin);
    static std::string ExtractBasePrefix(const std::string& appearance, int minChars);
    static bool ContainsInOrder(const std::string& value, const std::string& first, const std::string& second);
    static std::optional<std::string> ResolveToneNeutralTexture(const CatalogCache& catalog,
                                                                const std::string& appearance,
                                                                const std::string& prefix);
    static void SyncDependentBodyStrings(const CatalogCache& catalog, InteractionBehaviorRuntimeContext& context);
    static void SyncAdultCategorySlot(const CatalogCache& catalog, InteractionBehaviorRuntimeContext& context,
                                      int oneBasedSlot, char category, int genderMode, const std::string& build,
                                      const std::string& skin, bool fallbackAdded);
    static std::optional<std::string> FindFirstCategorySuit(const CatalogCache& catalog, char category, int genderMode,
                                                            bool isChild, const std::string& build,
                                                            const std::string& skin);
    static std::optional<std::string> FindMatchingTexture(const CatalogCache& catalog, const std::string& prefix);
    static std::string ResolveHandSuffix(const CatalogCache& catalog, const std::string& appearance,
                                         const std::string& skin);
    static std::string ResolveHandTextureName(const CatalogCache& catalog, const std::string& prefix4,
                                              const std::string& suffix, const std::string& skin);
    static void PersistContextToEntry(const Registry& registry, const Content::ObjectEntry& entry,
                                      std::uint8_t language, const InteractionBehaviorRuntimeContext& context);
    static std::vector<std::string> ExtractOneBasedStrings(const InteractionBehaviorRuntimeContext& context);
    static void RefreshPersonCharacterFromContext(XPerson* person, const InteractionBehaviorRuntimeContext& context);
    struct PartPair {
        std::string First;
        std::string Second;
    };
    static PartPair ParsePartPair(const std::string& specification);
    static std::string StripAprSuffix(const std::string& value);
    static std::string ExtractAppearanceName(const std::string& bodyString);
    static std::string ExtractAdultBuild(const std::string& bodyString);
    static int ResolveGenderMode(const InteractionBehaviorRuntimeContext& context, XPerson* person);
    static bool ResolveIsChild(const InteractionBehaviorRuntimeContext& context, XPerson* person);
    static std::string NormalizeSkin(const std::optional<std::string>& rawSkin);
    static std::shared_ptr<const Content::ObjectEntry> ResolvePersonEntry(const Registry& registry, XPerson* person);
    static CachePointer GetCatalog(const Registry& registry,
                                   const std::optional<std::string>& gameRootFallback = std::nullopt);
    static CachePointer BuildCatalog(const std::string& gameRoot, const Registry& registry);
    static char FoldAscii(char c);
};

}  // namespace SimsEngine::Simulation
