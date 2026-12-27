// ObjectCatalog.cs, the catalog pages half.
#include <algorithm>
#include <array>
#include <bit>
#include <cstdio>
#include <cstdlib>

#include "Base/BinaryPrimitives.hpp"
#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/Path.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/InteractionTable.hpp"
#include "SimsEngine/Formats/LotObjects.hpp"
#include "SimsEngine/Formats/ResourceReader.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "SimsSimulation/CatalogBitmap.hpp"
#include "SimsSimulation/CatalogPictures.hpp"
#include "SimsSimulation/ObjectCatalog.hpp"

namespace SimsSimulation {

using Base::Json;
using namespace SimsEngine::Formats;
using SimsEngine::Content::BehaviorScope;
using SimsEngine::Content::GlobalLibrary;
using SimsEngine::Content::ObjectEntry;
using SimsEngine::Content::ObjectRegistry;
using SimsEngine::Content::ObjectScan;

namespace {

constexpr auto DTSubsortField = static_cast<ObjdField>(95);
constexpr auto VacationSubsortField = static_cast<ObjdField>(97);
constexpr auto CommunitySubsortField = static_cast<ObjdField>(99);
constexpr auto STSubsortField = static_cast<ObjdField>(103);
constexpr auto MTSubsortField = static_cast<ObjdField>(104);

// OBJD RoomSort bitmasks in UI room button order: Living, Dining, Bedroom, Study, Kitchen, Bathroom, Outside, Misc.
constexpr std::array<int, 8> RoomMasks = {0x08, 0x20, 0x02, 0x80, 0x01, 0x04, 0x10, 0x40};
// OBJD FunctionSubsort bitmasks per UI button: 0x90 = Other, 0xFF = All.
constexpr std::array<int, 8> FunctionSubsortMasks = {0x01, 0x02, 0x04, 0x08, 0x20, 0x40, 0x90, 0xff};

bool HasCatalogGraphics(const ObjectEntry& source) {
    const auto& definition = source.Definition;
    if (definition[ObjdField::NumGraphics] != 0) return true;
    const auto master = definition[ObjdField::MasterId];
    if (master == 0) return false;
    for (const IffChunk* chunk : source.File->OfType(ResourceType::Objd)) {
        try {
            const auto candidate = Objd::Read(*source.File, *chunk);
            if (candidate[ObjdField::MasterId] == master && candidate[ObjdField::SubIndex] != 0xFFFF &&
                candidate[ObjdField::NumGraphics] != 0)
                return true;
        } catch (const ResourceFormatException&) {
        }
    }
    return false;
}

std::vector<ObjectCatalogEntry> Entries(const ObjectRegistry& registry, std::uint8_t language, CatalogLotType lotType) {
    std::vector<ObjectCatalogEntry> items;
    for (const auto& [guid, entry] : registry.ByGuid())
        if (auto item = ObjectCatalog::TryGetEntry(entry, language, lotType)) items.push_back(std::move(*item));
    return items;
}

// OrderBy(Price).ThenBy(Name, Ordinal).ThenBy(Guid)
void SortForPage(std::vector<ObjectCatalogEntry>& items) {
    std::stable_sort(items.begin(), items.end(), [](const ObjectCatalogEntry& a, const ObjectCatalogEntry& b) {
        if (a.Price != b.Price) return a.Price < b.Price;
        if (const int names = Base::CompareOrdinal(a.Name, b.Name)) return names < 0;
        return a.Guid < b.Guid;
    });
}

std::optional<std::vector<std::string>> LoadCatalogRatingStrings(const std::optional<std::string>& game, std::uint8_t language) {
    if (!game || game->empty()) return std::nullopt;
    for (const auto& folder : {Base::Path::Combine(*game, "GameData"), *game}) {
        if (!Base::Directory::Exists(folder)) continue;
        std::optional<std::string> path;
        for (const auto& file : Base::Directory::EnumerateFiles(folder))
            if (Base::EqualsOrdinalIgnoreCase(Base::Path::GetFileName(file), "UIText.iff")) {
                path = file;
                break;
            }
        if (!path) continue;
        try {
            const auto iff = IffFile::Open(*path);
            if (const auto* chunk = iff.Find(ResourceType::Str, 0xa0)) return StringTable::Read(iff, *chunk).ForLanguage(language);
        } catch (const Base::IOException&) {
        } catch (const ResourceFormatException&) {
        }
    }
    return std::nullopt;
}

template <class F>
Json SafeCatalogImage(F&& loader) {
    try {
        return loader();
    } catch (const ResourceFormatException&) {
    } catch (const Base::InvalidDataException&) {
    } catch (const Base::ArgumentException&) {
    } catch (const Base::OverflowException&) {
    }
    return Json();
}

Objd ResolveMasterDefinition(const IffFile& file, const Objd& definition) {
    const auto master = definition[ObjdField::MasterId];
    if (master != 0 && definition[ObjdField::SubIndex] != 0xFFFF) {
        for (const IffChunk* chunk : file.OfType(ResourceType::Objd)) {
            try {
                const auto candidate = Objd::Read(file, *chunk);
                if (candidate[ObjdField::MasterId] == master && candidate[ObjdField::SubIndex] == 0xFFFF) return candidate;
            } catch (const ResourceFormatException&) {
            }
        }
    }
    return definition;
}

// The stored catalog bitmap of a chunk, or null when it is not one that can be shown.
Json StoreCatalogBitmap(const IffChunk& chunk, const std::string& session) {
    const auto bytes = chunk.Data();
    const auto data = bytes.Span();
    if (data.size() < 54 || data.size() > 4 * 1024 * 1024 || data[0] != 'B' || data[1] != 'M') return Json();
    const int width = Base::BinaryPrimitives::ReadInt32LittleEndian(data.subspan(18));
    const auto height = std::llabs(static_cast<long long>(Base::BinaryPrimitives::ReadInt32LittleEndian(data.subspan(22))));
    if (width <= 0 || width > 512 || height <= 0 || height > 512) return Json();
    return CatalogBitmap::Store(bytes.ToArray(), width == height * 2 ? 2 : 1, session);
}

Json Strings(const std::vector<std::string>& values) {
    Json array = Json::Array();
    for (const auto& value : values) array.Add(value);
    return array;
}

Json PageItems(const ObjectRegistry& registry, const std::vector<ObjectCatalogEntry>& items, int offset, int count, int category,
               std::uint8_t language, const std::string& session, const std::optional<std::string>& game) {
    const auto ratingStrings = LoadCatalogRatingStrings(game, language);
    const auto globals = !game || game->empty() ? nullptr : GlobalLibrary::Open(*game);
    Json page = Json::Array();
    for (std::size_t i = static_cast<std::size_t>(offset); i < items.size() && i < static_cast<std::size_t>(offset) + count; i++) {
        const auto& item = items[i];
        const auto icon = SafeCatalogImage([&] { return ObjectCatalog::PagePicture(*item.Source, false, session, game); });
        const auto preview = SafeCatalogImage([&] { return ObjectCatalog::PagePicture(*item.Source, true, session, game); });
        std::optional<BehaviorScope> scope;
        if (globals) scope = globals->ScopeOf(*item.Source);
        const auto ratings = ObjectCatalog::CatalogRatings(*item.Source, ratingStrings, language, scope ? &*scope : nullptr,
                                                           registry.FindAlternativeType(*item.Source));
        page.Add(Json::Object({{"guid", item.Guid},
                               {"name", item.Name},
                               {"description", item.Description},
                               {"price", item.Price},
                               {"category", category == -1 ? std::countr_zero(static_cast<std::uint32_t>(item.Categories)) : category},
                               {"icon", icon},
                               {"preview", preview},
                               {"ratings", Strings(ratings)}}));
    }
    return page;
}

Json Counts(const std::optional<std::array<int, 8>>& counts) {
    if (!counts) return Json();
    Json array = Json::Array();
    for (const int count : *counts) array.Add(count);
    return array;
}

Json Optional(const std::optional<int>& value) { return value ? Json(*value) : Json(); }

}  // namespace

std::optional<ObjectCatalogEntry> ObjectCatalog::TryGetEntry(const Entry& source, std::uint8_t language, CatalogLotType lotType) {
    const auto& definition = source->Definition;
    const int flags = definition[ObjdField::FunctionFlags];
    const int master = definition[ObjdField::MasterId];
    const int subIndex = definition[ObjdField::SubIndex];
    const auto objectClass = LotObjects::ClassOf(definition);
    const int buildMode = definition[ObjdField::RoomSort] == 0 ? definition[ObjdField::BuildModeType] : 0;
    // OBJD RoomSort == 0 with BuildModeType 1..7 maps build tools (portals, columns, pool gear) to categories 8..14.
    const bool buildTool = buildMode >= 1 && buildMode <= 7;
    const int dtSubsort = definition[DTSubsortField];
    const int vacationSubsort = definition[VacationSubsortField];
    const int communitySubsort = definition[CommunitySubsortField];
    const int stSubsort = definition[STSubsortField];
    const int mtSubsort = definition[MTSubsortField];

    int lotSubsort = 0;
    switch (lotType) {
        case CatalogLotType::Downtown: lotSubsort = dtSubsort; break;
        case CatalogLotType::Vacation: lotSubsort = vacationSubsort; break;
        case CatalogLotType::Community: lotSubsort = communitySubsort; break;
        case CatalogLotType::StudioTown: lotSubsort = stSubsort; break;
        case CatalogLotType::MagicTown: lotSubsort = mtSubsort; break;
        default: break;
    }

    const bool validSort = lotType == CatalogLotType::Residential ? definition[ObjdField::RoomSort] != 0 && (flags & 0xff) != 0
                                                                  : (lotSubsort & 0x8f) != 0 && (flags & 0xff) != 0;

    if (definition[ObjdField::Disabled] != 0 || !objectClass ||
        (*objectClass != ObjectClass::Object && *objectClass != ObjectClass::MultiTileObject && *objectClass != ObjectClass::Portal) ||
        (*objectClass == ObjectClass::Portal && !buildTool) || (master != 0 && subIndex != 0xFFFF) || (master == 0 && subIndex != 0) ||
        (definition[ObjdField::RoomSort] == 0 && definition[ObjdField::BuildModeType] != 0 && !buildTool) ||
        (!buildTool && !HasCatalogGraphics(*source)) || (!buildTool && !validSort))
        return std::nullopt;

    std::optional<std::string> catName, catDesc;
    try {
        catName = source->CatalogString(0, language);
        catDesc = source->CatalogString(1, language);
    } catch (const ResourceFormatException&) {
        catName.reset();
        catDesc.reset();
    }
    const int categories = buildTool ? 1 << (buildMode + 7) : flags & 0xff;
    return ObjectCatalogEntry{source,
                              source->Guid(),
                              categories,
                              definition[ObjdField::Price],
                              catName ? *catName : source->Chunk->Label.str(),
                              catDesc.value_or(""),
                              buildTool ? 0 : definition[ObjdField::RoomSort],
                              definition[ObjdField::FunctionSubsort],
                              dtSubsort,
                              vacationSubsort,
                              communitySubsort,
                              stSubsort,
                              mtSubsort};
}

Json ObjectCatalog::All(const ObjectRegistry& registry, std::uint8_t language) {
    auto items = Entries(registry, language, CatalogLotType::Residential);
    std::stable_sort(items.begin(), items.end(), [](const auto& a, const auto& b) { return a.Guid < b.Guid; });
    Json array = Json::Array();
    for (const auto& item : items)
        array.Add(Json::Object({{"guid", item.Guid},
                                {"name", item.Source->Chunk->Label.str()},
                                {"catalogName", item.Name},
                                {"price", item.Price},
                                {"category", std::countr_zero(static_cast<std::uint32_t>(item.Categories))},
                                {"soldHere", true}}));
    return array;
}

std::vector<SimsNative::Plugins::PluginCatalogObject> ObjectCatalog::BuildPluginCatalogObjects(const ObjectRegistry& registry,
                                                                                             std::uint8_t language,
                                                                                             CatalogLotType lotType,
                                                                                             const std::optional<std::string>& gameRoot) {
    std::optional<std::string> normalizedRoot;
    if (gameRoot && !gameRoot->empty()) {
        auto full = Base::GetFullPath(*gameRoot);
        while (!full.empty() && full.back() == '/') full.pop_back();
        normalizedRoot = full + "/";
    }
    std::vector<SimsNative::Plugins::PluginCatalogObject> results;
    constexpr int BuyModeCategoryMask = 0xff;
    for (const auto& [guid, entry] : registry.ByGuid()) {
        const auto item = TryGetEntry(entry, language, lotType);
        if (!item || (item->Categories & BuyModeCategoryMask) == 0) continue;
        const auto& source = entry->Source;
        auto relative = normalizedRoot && source.starts_with(*normalizedRoot) ? source.substr(normalizedRoot->size()) : source;
        std::replace(relative.begin(), relative.end(), '\\', '/');
        const bool isCustom = (entry->Scan == ObjectScan::Downloads || entry->Scan == ObjectScan::UserObjects) &&
                              Base::ToUpperInvariant(relative).find(".FAR#") == std::string::npos;
        results.push_back({item->Guid, item->Name, std::move(relative), item->Price, item->Categories, item->RoomSort, isCustom});
    }
    return results;
}

Json ObjectCatalog::Page(const ObjectRegistry& registry, std::uint8_t language, int category, int offset, int count,
                         const std::string& session, std::optional<int> room, std::optional<int> subsort,
                         const std::optional<std::string>& game, CatalogLotType lotType,
                         const std::unordered_set<std::uint32_t>* hiddenGuids) {
    const bool isResidential = lotType == CatalogLotType::Residential;
    if (category < -1 || category > 12 || (isResidential && category == -1 && !room) || (room && (*room < 0 || *room > 7)) ||
        (subsort && (*subsort < 0 || *subsort > 7)) ||
        (subsort && (room || (isResidential && (category < 0 || category > 7)))) || (category > 7 && room) || offset < 0 ||
        offset > 1'000'000 || count < 1 || count > 64)
        throw Base::ArgumentException("Invalid native residential catalog page");
    const int roomMask = room ? RoomMasks[*room] : 0;
    const int subsortMask = subsort ? FunctionSubsortMasks[*subsort] : 0;
    const auto matchesSubsort = [](const ObjectCatalogEntry& item, int mask) {
        const int value = item.FunctionSubsort;
        return (value & mask) != 0 || (mask == 0xff && value == 0);
    };
    const auto isVisible = [&](const ObjectCatalogEntry& item) {
        return hiddenGuids == nullptr || category > 7 || !hiddenGuids->contains(item.Guid);
    };
    const auto inCategory = [&](const ObjectCatalogEntry& item) { return category == -1 || (item.Categories & (1 << category)) != 0; };

    const auto entries = Entries(registry, language, lotType);  // once: the page and the counts share it
    std::vector<ObjectCatalogEntry> items;
    for (const auto& item : entries) {
        if (!isVisible(item)) continue;
        const bool matches = !room ? inCategory(item) && (!subsort || matchesSubsort(item, subsortMask))
                                   : (item.RoomSort & roomMask) != 0 && inCategory(item);
        if (matches) items.push_back(item);
    }
    SortForPage(items);
    std::optional<std::array<int, 8>> functionCounts, functionSubsortCounts;
    if (room) functionCounts.emplace().fill(0);
    if (!(room || category < 0 || category > 7)) functionSubsortCounts.emplace().fill(0);
    if (functionCounts) {
        for (const auto& item : entries) {
            if (!isVisible(item) || (item.RoomSort & roomMask) == 0) continue;
            for (int function = 0; function < 8; function++)
                if ((item.Categories & (1 << function)) != 0) (*functionCounts)[function]++;
        }
    }
    if (functionSubsortCounts) {
        for (const auto& item : entries) {
            if (!isVisible(item) || (item.Categories & (1 << category)) == 0) continue;
            for (std::size_t index = 0; index < FunctionSubsortMasks.size(); index++)
                if (matchesSubsort(item, FunctionSubsortMasks[index])) (*functionSubsortCounts)[index]++;
        }
    }
    auto page = PageItems(registry, items, offset, count, category, language, session, game);
    return Json::Object({{"schemaVersion", 1},
                         {"category", category},
                         {"room", Optional(room)},
                         {"functionCounts", Counts(functionCounts)},
                         {"subsort", Optional(subsort)},
                         {"functionSubsortCounts", Counts(functionSubsortCounts)},
                         {"offset", offset},
                         {"total", static_cast<int>(items.size())},
                         {"items", std::move(page)}});
}

Json ObjectCatalog::PageByGuids(const ObjectRegistry& registry, std::uint8_t language, const std::vector<std::uint32_t>& guids,
                                int offset, int count, const std::string& session, const std::optional<std::string>& game,
                                CatalogLotType lotType) {
    if (offset < 0 || offset > 1'000'000 || count < 1 || count > 64) throw Base::ArgumentException("Invalid plugin catalog page bounds");
    const std::unordered_set<std::uint32_t> guidSet(guids.begin(), guids.end());
    std::vector<ObjectCatalogEntry> items;
    for (const auto& [guid, entry] : registry.ByGuid()) {
        if (!guidSet.contains(entry->Guid())) continue;
        if (auto item = TryGetEntry(entry, language, lotType)) items.push_back(std::move(*item));
    }
    SortForPage(items);
    auto page = PageItems(registry, items, offset, count, -1, language, session, game);
    return Json::Object({{"schemaVersion", 1},
                         {"category", -1},
                         {"room", Json()},
                         {"functionCounts", Json()},
                         {"subsort", Json()},
                         {"functionSubsortCounts", Json()},
                         {"offset", offset},
                         {"total", static_cast<int>(items.size())},
                         {"items", std::move(page)}});
}

std::vector<std::string> ObjectCatalog::CatalogRatings(const ObjectEntry& item, const std::optional<std::vector<std::string>>& maybe,
                                                       std::uint8_t language, const BehaviorScope* scope, const Entry& masterFallback) {
    std::vector<std::string> lines;
    if (!maybe || maybe->size() < 14) return lines;
    const auto& strings = *maybe;
    const auto& fields = item.Definition.Fields();
    for (std::size_t i = 0; i < 7; i++) {
        const std::size_t wordIndex = 0x52 + i;
        const auto rating = wordIndex < fields.size() ? static_cast<std::int16_t>(fields[wordIndex]) : std::int16_t{0};
        if (rating != 0 && i < strings.size() && !strings[i].empty()) {
            auto line = strings[i];
            const auto number = std::to_string(rating);
            for (auto at = line.find("%d"); at != std::string::npos; at = line.find("%d", at + number.size())) line.replace(at, 2, number);
            lines.push_back(std::move(line));
        }
    }
    const int skillFlags = 0x59 < fields.size() ? fields[0x59] & 0xff : 0;
    for (int bit = 0; bit < 7; bit++) {
        const std::size_t stringIndex = 7 + bit;
        if ((skillFlags & (1 << bit)) != 0 && stringIndex < strings.size() && !strings[stringIndex].empty())
            lines.push_back(strings[stringIndex]);
    }
    try {
        if (!item.HasNoMasterInteractionTable()) {
            if (const auto table = item.FindInteractionTable(scope, language, masterFallback, false)) {
                std::vector<const Interaction*> nonDebug;
                for (const auto& entry : table->Interactions())
                    if ((entry.Flags & 0x80) == 0) nonDebug.push_back(&entry);
                const auto all = [&](std::uint32_t set, std::uint32_t clear) {
                    return std::all_of(nonDebug.begin(), nonDebug.end(),
                                       [&](const Interaction* e) { return (e->Flags & set) == set && (e->Flags & clear) == 0; });
                };
                if (!nonDebug.empty() && strings.size() >= 20) {
                    // UIText.iff STR# 160 indices: 14=adults, 15=children, 16=group, 17=pets, 18=dogs, 19=cats.
                    if (all(0x10, 0x600)) lines.push_back(strings[14]);
                    else if (all(0x40, 0x600)) lines.push_back(strings[15]);
                    else if (all(0x50, 0x200)) lines.push_back(strings[18]);
                    else if (all(0x50, 0x400)) lines.push_back(strings[19]);
                    else if (all(0x50, 0)) lines.push_back(strings[17]);
                }
                if (strings.size() > 16 && std::any_of(nonDebug.begin(), nonDebug.end(), [&](const Interaction* e) {
                        return e->JoiningIndex >= 0 &&
                               std::any_of(table->Interactions().begin(), table->Interactions().end(),
                                           [&](const Interaction& c) { return c.TtaIndex == e->JoiningIndex; });
                    }))
                    lines.push_back(strings[16]);
            }
        }
    } catch (const Base::NotSupportedException&) {
    } catch (const ResourceFormatException&) {
    }
    std::erase_if(lines, [](const std::string& line) { return line.empty(); });
    return lines;
}

Json ObjectCatalog::CatalogIcon(const ObjectEntry& item, const std::string& session) {
    const IffFile& file = *item.File;
    const auto masterDef = ResolveMasterDefinition(file, item.Definition);
    const std::uint16_t masterCatalogId = masterDef[ObjdField::CatalogStringsId];
    const std::uint16_t itemCatalogId = item.Definition[ObjdField::CatalogStringsId];
    std::vector<std::uint16_t> candidates;
    if (masterCatalogId != 0) candidates.push_back(masterCatalogId);
    if (itemCatalogId != 0 && itemCatalogId != masterCatalogId) candidates.push_back(itemCatalogId);
    if (candidates.empty()) candidates.push_back(2000);
    for (const auto candidateId : candidates) {
        if (const auto* chunk = file.Find(ResourceType::Parse("BMP_"), candidateId)) {
            auto stored = StoreCatalogBitmap(*chunk, session);
            if (!stored.IsNull()) return stored;
        }
    }
    std::vector<const IffChunk*> catalogBmps;
    for (const IffChunk* chunk : file.OfType(ResourceType::Parse("BMP_")))
        if (chunk->Id >= 2000 && chunk->Id < 3000) catalogBmps.push_back(chunk);
    if (catalogBmps.size() == 1) {
        int rootObjds = 0;
        for (const IffChunk* chunk : file.OfType(ResourceType::Objd)) {
            try {
                const auto def = Objd::Read(file, *chunk);
                if ((def[ObjdField::MasterId] == 0 && def[ObjdField::SubIndex] == 0) ||
                    (def[ObjdField::MasterId] != 0 && def[ObjdField::SubIndex] == 0xFFFF))
                    rootObjds++;
            } catch (const ResourceFormatException&) {
            }
        }
        if (rootObjds <= 1) {
            auto stored = StoreCatalogBitmap(*catalogBmps[0], session);
            if (!stored.IsNull()) return stored;
        }
    }
    const auto rendered = RenderedCatalogIcon(item);
    return rendered ? CatalogBitmap::Store(*rendered, 2, session) : Json();
}

Json ObjectCatalog::CatalogPreview(const ObjectEntry& item, const std::string& session) {
    const auto rendered = RenderedPreview(item);
    return rendered ? CatalogBitmap::Store(*rendered, 1, session) : CatalogIcon(item, session);
}

Json ObjectCatalog::PagePicture(const ObjectEntry& item, bool preview, const std::string& session,
                                const std::optional<std::string>& game) {
    char key[12];
    std::snprintf(key, sizeof key, "o%08x%c", static_cast<unsigned>(item.Guid()), preview ? 'p' : 'i');
    return CatalogPictures::Get(game, key, [&] { return preview ? CatalogPreview(item, session) : CatalogIcon(item, session); });
}

}  // namespace SimsSimulation
