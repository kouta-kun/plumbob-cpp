#pragma once

// ObjectCatalog.cs: the buy-mode catalog pages and the object rendering behind their pictures. The page half is in
// ObjectCatalog.cpp and the rendering half in ObjectCatalog.Render.cpp.
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_set>
#include <vector>

#include "Base/Json.hpp"
#include "Base/Memory.hpp"
#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsPluginApi/PluginApi.hpp"

namespace SimsSimulation {

enum class CatalogLotType {
    Residential = 0,
    Downtown = 1,
    Vacation = 2,
    Community = 3,
    StudioTown = 4,
    MagicTown = 5,
};

struct ObjectCatalogEntry {
    SimsEngine::Content::ObjectRegistry::Entry Source;
    std::uint32_t Guid = 0;
    int Categories = 0;
    int Price = 0;
    std::string Name;
    std::string Description;
    int RoomSort = 0, FunctionSubsort = 0, DTSubsort = 0, VacationSubsort = 0, CommunitySubsort = 0, STSubsort = 0, MTSubsort = 0;
};

struct ObjectCatalog {
    using Entry = SimsEngine::Content::ObjectRegistry::Entry;
    using Image = std::tuple<int, int, Base::Bytes>;  // (Width, Height, Rgba or Canvas)

    static std::optional<ObjectCatalogEntry> TryGetEntry(const Entry& source, std::uint8_t language,
                                                         CatalogLotType lotType = CatalogLotType::Residential);
    static Base::Json All(const SimsEngine::Content::ObjectRegistry& registry, std::uint8_t language);
    static std::vector<SimsNative::Plugins::PluginCatalogObject> BuildPluginCatalogObjects(
        const SimsEngine::Content::ObjectRegistry& registry, std::uint8_t language,
        CatalogLotType lotType = CatalogLotType::Residential, const std::optional<std::string>& gameRoot = std::nullopt);
    static Base::Json Page(const SimsEngine::Content::ObjectRegistry& registry, std::uint8_t language, int category, int offset,
                           int count, const std::string& session, std::optional<int> room = std::nullopt,
                           std::optional<int> subsort = std::nullopt, const std::optional<std::string>& game = std::nullopt,
                           CatalogLotType lotType = CatalogLotType::Residential,
                           const std::unordered_set<std::uint32_t>* hiddenGuids = nullptr);
    static Base::Json PageByGuids(const SimsEngine::Content::ObjectRegistry& registry, std::uint8_t language,
                                  const std::vector<std::uint32_t>& guids, int offset, int count, const std::string& session,
                                  const std::optional<std::string>& game = std::nullopt,
                                  CatalogLotType lotType = CatalogLotType::Residential);
    static std::vector<std::string> CatalogRatings(const SimsEngine::Content::ObjectEntry& item,
                                                   const std::optional<std::vector<std::string>>& strings, std::uint8_t language = 1,
                                                   const SimsEngine::Content::BehaviorScope* scope = nullptr,
                                                   const Entry& masterFallback = nullptr);
    // Both write the picture into the session directory and return { file, columns, rows }, or null.
    static Base::Json CatalogIcon(const SimsEngine::Content::ObjectEntry& item, const std::string& session);
    static Base::Json CatalogPreview(const SimsEngine::Content::ObjectEntry& item, const std::string& session);

    // CatalogIcon or CatalogPreview as the catalog pages want them: the picture made ahead, where the game folder has one
    // (CatalogPictures).
    static Base::Json PagePicture(const SimsEngine::Content::ObjectEntry& item, bool preview, const std::string& session,
                                  const std::optional<std::string>& game);

    static std::optional<Image> GenerateProductSpeechIcon(const SimsEngine::Content::ObjectEntry& item, int size = 16);
    static Image FitSpeechImage(int width, int height, const Base::Bytes& rgba, int size);
    static std::optional<Base::Bytes> RenderedIcon(const SimsEngine::Content::ObjectEntry& item);
    static std::optional<Base::Bytes> RenderedCatalogIcon(const SimsEngine::Content::ObjectEntry& item);
    static std::optional<Base::Bytes> RenderedPreview(const SimsEngine::Content::ObjectEntry& item);
    static std::optional<Base::Bytes> RenderedDialogPreview(const SimsEngine::Content::ObjectEntry& item);
    static std::optional<Image> RenderWallObject(const SimsEngine::Content::ObjectEntry& item);
};

}  // namespace SimsSimulation
