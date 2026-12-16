#pragma once

// NeighborhoodExport.cs: the neighborhood map's manifest and art, and the lookups it shares with the editor.
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "Base/Collections.hpp"
#include "Base/Json.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/CareerCatalog.hpp"
#include "SimsEngine/Formats/Family.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/Neighbors.hpp"

namespace SimsSimulation {

struct NeighborhoodExport {
    using NeighborsByGuid = Base::Dictionary<std::uint32_t, SimsEngine::Formats::Neighbor>;
    using IffCache = Base::Dictionary<std::string, std::shared_ptr<const SimsEngine::Formats::IffFile>>;
    static constexpr std::uint32_t MagiCoinTokenGuid = 0x99E81BECu;

    struct MemberProfile {
        std::string Name;
        std::optional<std::string> Gender, Species, Age;
        std::optional<int> Neat, Outgoing, Active, Playful, Nice, Cooking, Mechanical, Charisma, Body, Logic, Creativity;
        std::optional<std::string> Career, Job;
        std::optional<int> Performance, Salary, Zodiac;
        std::optional<std::string> Description, PerformanceLabel;
        Base::Json ToJson() const;
    };
    struct FamilyChoice {
        int Id = 0;
        std::string Name;
        int Budget = 0, NetWorth = 0, Friends = 0;
        std::vector<std::string> Members;
        std::vector<MemberProfile> MemberProfiles;
        std::vector<std::optional<Base::Bytes>> MemberThumbnails;
        int MagiCoins = 0;
        Base::Json ToJson() const;
    };
    struct RolloverHouseInfo {
        int HouseNumber = 0;
        bool TutorialHouse = false;
        bool LotHasHouse = false;
        int Price = 0;
        int FamilyId = -1;
        bool IsCommunity = false;
        int ArchitectureValue = 0;
    };

    static std::optional<std::string> GameRoot();
    static void SetGameRoot(const std::optional<std::string>& value);
    static bool UnleashedInstalled();
    static std::optional<std::string> ResolveUserFile(const std::string& userPath, const std::optional<std::string>& gameRoot,
                                                      const std::string& relativePath);
    static std::optional<std::string> ResolveHouseDescriptionFile(const std::string& userPath, const std::optional<std::string>& gameRoot,
                                                                  int house, IffCache* iffCache = nullptr);
    static std::optional<std::vector<std::string>> ReadHouseDescriptionStrings(const std::string& userPath,
                                                                              const std::optional<std::string>& gameRoot, int house,
                                                                              std::uint8_t language, IffCache* iffCache = nullptr);
    static Base::Dictionary<std::int16_t, std::int16_t> ReadZoningDictionary(const std::string& userPath,
                                                                             const std::optional<std::string>& gameRoot);
    static int RecountFamilyFriends(const SimsEngine::Formats::Family& family, const std::vector<SimsEngine::Formats::Neighbor>& neighbors,
                                    int threshold = 50);
    static bool IsMagiCoinItem(const SimsEngine::Formats::NeighborhoodData::InventoryItem& item);
    static int GetMagicoinsForFamily(const SimsEngine::Formats::Family& family,
                                     const std::vector<SimsEngine::Formats::Neighbor>& neighbors,
                                     const SimsEngine::Formats::NeighborhoodData* ngbhData);
    static bool IsPetsOnly(const SimsEngine::Formats::Family& family, const NeighborsByGuid& neighborsByGuid);
    static Base::Json Export(const std::string& session, int mode, const std::string& profile, std::uint8_t language = 1,
                             std::optional<std::string> gameRoot = std::nullopt, bool includeRenderScenes = false,
                             const std::shared_ptr<SimsEngine::Content::ObjectRegistry>& existingRegistry = nullptr);
    static int SlotForMode(int mode);
    static int DefaultFallbackForMode(int mode);
    static int LoadTravelFilterForMode(const std::string& userPath, int mode, std::uint8_t language);
    static int SumFamilyMagiCoins(const SimsEngine::Formats::Family& family, const NeighborsByGuid& neighborsByGuid,
                                  const SimsEngine::Formats::NeighborhoodData* ngbhData);
    static Base::Dictionary<std::uint16_t, std::string> ReadFamilyStrings(const SimsEngine::Formats::IffFile& nghFile,
                                                                          std::uint8_t language);
    static std::vector<FamilyChoice> UnhousedFamilies(const std::string& userPath, const std::string& gameRoot, std::uint8_t language = 1,
                                                      std::shared_ptr<SimsEngine::Content::ObjectRegistry> existingRegistry = nullptr,
                                                      std::shared_ptr<SimsEngine::Formats::CareerCatalog> existingCareers = nullptr);
    static int RolloverStatusCode(const RolloverHouseInfo& house, int mode, int familyBudget = 0, int familyMagiCoins = 0);
    static int RolloverStatusCode(int mode, int zoning, bool tutorialHouse, int familyId, bool lotHasHouse, int price,
                                  int familyBudget = 0, int houseNumber = 0, int familyMagiCoins = 0);
};

}  // namespace SimsSimulation
