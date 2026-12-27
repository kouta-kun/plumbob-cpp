// CatalogAndPlacementModels.cs
#include "Base/FloatClass.hpp"
#include "SimsSDL/Core/CatalogAndPlacementModels.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <set>

#include "Base/Text.hpp"

namespace SimsSDL {
namespace {

using Base::Json;
using Image = GameplayPanelState::Image;

[[noreturn]] void Bad(std::string_view name) {
    throw Base::JsonException("Invalid catalog or placement JSON: " + std::string(name));
}

// An optional member: absent and null are the same.
const Json* Present(const Json& json, std::string_view name) {
    const auto* member = json.Find(name);
    return member == nullptr || member->IsNull() ? nullptr : member;
}

const Json& Required(const Json& json, std::string_view name) {
    const auto* member = Present(json, name);
    if (member == nullptr) Bad(name);
    return *member;
}

int Int(const Json& json, std::string_view name) {
    const auto value = json.TryInt32();
    if (!value) Bad(name);
    return *value;
}
std::uint32_t UInt(const Json& json, std::string_view name) {
    const auto value = json.TryUInt32();
    if (!value) Bad(name);
    return *value;
}
std::uint16_t UShort(const Json& json, std::string_view name) {
    const auto value = json.TryUInt16();
    if (!value) Bad(name);
    return *value;
}
float Single(const Json& json, std::string_view name) {
    const auto value = json.TrySingle();
    if (!value) Bad(name);
    return *value;
}
bool Bool(const Json& json, std::string_view name) {
    if (!json.IsBool()) Bad(name);
    return json.GetBoolean();
}
std::string String(const Json& json, std::string_view name) {
    if (!json.IsString()) Bad(name);
    return json.GetString();
}
const std::vector<Json>& Array(const Json& json, std::string_view name) {
    if (!json.IsArray()) Bad(name);
    return json.Items();
}
const Json& Object(const Json& json, std::string_view name) {
    if (!json.IsObject()) Bad(name);
    return json;
}

std::optional<int> OptionalInt(const Json& json, std::string_view name) {
    if (const auto* member = Present(json, name)) return Int(*member, name);
    return std::nullopt;
}
std::optional<std::string> OptionalString(const Json& json, std::string_view name) {
    if (const auto* member = Present(json, name)) return String(*member, name);
    return std::nullopt;
}
std::optional<std::vector<int>> OptionalInts(const Json& json, std::string_view name) {
    const auto* member = Present(json, name);
    if (member == nullptr) return std::nullopt;
    std::vector<int> result;
    for (const auto& item : Array(*member, name)) result.push_back(Int(item, name));
    return result;
}
std::optional<Image> OptionalImage(const Json& json, std::string_view name) {
    const auto* member = Present(json, name);
    if (member == nullptr) return std::nullopt;
    Object(*member, name);
    return Image{String(Required(*member, "file"), name), Int(Required(*member, "columns"), name),
                 Int(Required(*member, "rows"), name)};
}

std::optional<int> Next(std::size_t items, int visibleCapacity, int offset, int total) {
    const int count = std::min(static_cast<int>(items), std::max(0, visibleCapacity));
    if (count > 0 && offset + count < total) return offset + count;
    return std::nullopt;
}

bool BadCounts(const std::vector<int>& counts) {
    return counts.size() != 8 || std::any_of(counts.begin(), counts.end(), [](int c) { return c < 0; });
}

bool Direction(int direction) { return direction == 1 || direction == 4 || direction == 16 || direction == 64; }

bool StoryLevel(int level) { return level >= 1 && level <= LotScene::MaxSupportedStories + 1; }

}  // namespace

BuyCatalogPage BuyCatalogPage::FromJson(const Base::Json& json) {
    if (json.IsNull()) throw ContentError("Buy catalog JSON decoded to null");
    Object(json, "page");
    BuyCatalogPage page;
    page.SchemaVersion = Int(Required(json, "schemaVersion"), "schemaVersion");
    page.Category = Int(Required(json, "category"), "category");
    page.Room = OptionalInt(json, "room");
    page.FunctionCounts = OptionalInts(json, "functionCounts");
    page.Subsort = OptionalInt(json, "subsort");
    page.FunctionSubsortCounts = OptionalInts(json, "functionSubsortCounts");
    page.Offset = Int(Required(json, "offset"), "offset");
    page.Total = Int(Required(json, "total"), "total");
    for (const auto& entry : Array(Required(json, "items"), "items")) {
        Object(entry, "items");
        auto& item = page.Items.emplace_back();
        item.Guid = UInt(Required(entry, "guid"), "guid");
        item.Name = String(Required(entry, "name"), "name");
        item.Description = String(Required(entry, "description"), "description");
        item.Price = Int(Required(entry, "price"), "price");
        item.Category = Int(Required(entry, "category"), "category");
        item.Icon = OptionalImage(entry, "icon");
        item.Preview = OptionalImage(entry, "preview");
        if (const auto* ratings = Present(entry, "ratings")) {
            auto& list = item.Ratings.emplace();
            for (const auto& rating : Array(*ratings, "ratings")) list.push_back(String(rating, "ratings"));
        }
    }
    return page;
}

std::optional<int> BuyCatalogPage::NextOffset(int visibleCapacity) const {
    return Next(Items.size(), visibleCapacity, Offset, Total);
}

bool BuyCatalogPage::Ordered(const Item& previous, const Item& item) {
    if (previous.Price != item.Price) return previous.Price < item.Price;
    if (previous.Name != item.Name) return Base::CompareOrdinal(previous.Name, item.Name) < 0;
    return previous.Guid < item.Guid;
}

void BuyCatalogPage::Validate(bool buildObjects, bool pluginCollection) const {
    const bool validCategory = buildObjects       ? Category >= 8 && Category <= 12
                               : pluginCollection ? Category >= -1 && Category <= 7
                               : !Room            ? Category >= 0 && Category <= 7
                                                  : Category >= -1 && Category <= 7;

    const int count = static_cast<int>(Items.size());
    if (SchemaVersion != 1 || !validCategory || (Room && (*Room < 0 || *Room > 7)) ||
        (Subsort && (*Subsort < 0 || *Subsort > 7 || Room || Category < 0)) ||
        (FunctionCounts && BadCounts(*FunctionCounts)) ||
        (FunctionSubsortCounts && (BadCounts(*FunctionSubsortCounts) || Room || Category < 0)) || Offset < 0 ||
        Offset > 1'000'000 || Total < 0 || Total > 1'000'000 || count > 64 || count > std::max(0, Total - Offset) ||
        (count == 0 && Offset < Total))
        throw ContentError("Invalid buy catalog page");

    std::set<std::uint32_t> guids;
    for (const auto& item : Items)
        if (!guids.insert(item.Guid).second) throw ContentError("Invalid buy catalog page");

    const Item* previous = nullptr;
    for (const auto& item : Items) {
        if (item.Guid == 0 || (Category != -1 && item.Category != Category) || item.Price < 0 ||
            Base::Utf16Length(item.Name) > 512 || Base::Utf16Length(item.Description) > 4096)
            throw ContentError("Invalid buy catalog item");

        if (previous != nullptr && !Ordered(*previous, item)) throw ContentError("Buy catalog items are out of order");

        if (item.Icon) item.Icon->Validate();
        if (item.Preview) item.Preview->Validate();
        previous = &item;
    }
}

BuildCatalogPage BuildCatalogPage::FromJson(const Base::Json& json) {
    if (json.IsNull()) throw ContentError("Build catalog JSON decoded to null");
    Object(json, "page");
    BuildCatalogPage page;
    page.SchemaVersion = Int(Required(json, "schemaVersion"), "schemaVersion");
    constexpr std::array<std::string_view, 6> kinds{"floor", "wall", "wallStyle", "water", "roof", "foundation"};
    const auto kind = String(Required(json, "kind"), "kind");
    const auto found = std::find(kinds.begin(), kinds.end(), kind);
    if (found == kinds.end()) Bad("kind");
    page.Kind = static_cast<CatalogKind>(found - kinds.begin());
    page.Offset = Int(Required(json, "offset"), "offset");
    page.Total = Int(Required(json, "total"), "total");
    for (const auto& entry : Array(Required(json, "items"), "items")) {
        Object(entry, "items");
        auto& item = page.Items.emplace_back();
        item.Id = UShort(Required(entry, "id"), "id");
        item.Name = String(Required(entry, "name"), "name");
        item.Description = String(Required(entry, "description"), "description");
        item.Price = Int(Required(entry, "price"), "price");
        item.File = String(Required(entry, "file"), "file");
        if (const auto* pattern = Present(entry, "pattern")) item.Pattern = UShort(*pattern, "pattern");
        if (const auto* guid = Present(entry, "guid")) item.Guid = UInt(*guid, "guid");
        item.Icon = OptionalImage(entry, "icon");
        item.Preview = OptionalImage(entry, "preview");
    }
    return page;
}

std::optional<int> BuildCatalogPage::NextOffset(int visibleCapacity) const {
    return Next(Items.size(), visibleCapacity, Offset, Total);
}

void BuildCatalogPage::Validate() const {
    const int count = static_cast<int>(Items.size());
    if (SchemaVersion != 1 || Offset < 0 || Offset > 1'000'000 || Total < 0 || Total > 1'000'000 || count > 64 ||
        count > std::max(0, Total - Offset) || (count == 0 && Offset < Total))
        throw ContentError("Invalid build catalog page");

    std::set<BuildCatalogPage::Target> targets;
    for (const auto& item : Items)
        if (!targets.insert(item.Target()).second) throw ContentError("Invalid build catalog page");

    const Item* previous = nullptr;
    for (const auto& item : Items) {
        if (Kind == CatalogKind::WallStyle && !item.Guid && (!item.Pattern || *item.Pattern >= 65534))
            throw ContentError("Wall style has no valid pattern");

        bool validIdentity = false;
        if (item.Guid)
            validIdentity =
                (Kind == CatalogKind::Water || Kind == CatalogKind::WallStyle) && item.Id == 0 && *item.Guid != 0;
        else if (Kind == CatalogKind::Water)
            validIdentity = item.Id >= 65534;
        else if (Kind == CatalogKind::Roof)
            validIdentity = item.Id <= 65533;
        else
            validIdentity = item.Id >= 1 && item.Id <= 65533;

        if (!validIdentity || item.Price < 0 || Base::Utf16Length(item.Name) > 512 ||
            Base::Utf16Length(item.Description) > 4096 || Base::Utf16Length(item.File) > 1024)
            throw ContentError("Invalid build catalog pattern");

        if (previous != nullptr && Kind != CatalogKind::WallStyle &&
            (item.Price < previous->Price ||
             (item.Price == previous->Price && item.SortKey() <= previous->SortKey())))
            throw ContentError("Build catalog patterns are out of order");

        if (item.Icon) item.Icon->Validate();
        if (item.Preview) item.Preview->Validate();
        previous = &item;
    }
}

void BuySelection::ChooseCatalog(std::uint32_t guid) {
    if (guid == 0) return;
    target_ = SelectionTarget::Catalog(guid);
    direction_ = 1;
}

void BuySelection::ChooseObject(const EditableLotObject& lotObject) {
    if (lotObject.Id <= 0 || lotObject.Guid == 0 || !StoryLevel(lotObject.Level) ||
        !SimsSDL::Direction(lotObject.Direction) || (!lotObject.Movable && !lotObject.Sellable))
        return;

    direction_ = lotObject.Direction;
    target_ = SelectionTarget::Placed(lotObject);
}

// False without a selection, and for a placed object that cannot be moved.
bool BuySelection::Turnable() const {
    return target_ && !(target_->IsPlaced && target_->PlacedObject && !target_->PlacedObject->Movable);
}

void BuySelection::SetDirection(int direction) {
    if (!Turnable() || !SimsSDL::Direction(direction)) return;
    direction_ = direction;
}

void BuySelection::Rotate(int steps) {
    if (!Turnable()) return;

    constexpr std::array<int, 4> directions{1, 4, 16, 64};
    const auto found = std::find(directions.begin(), directions.end(), direction_);
    const int index = found == directions.end() ? 0 : static_cast<int>(found - directions.begin());
    direction_ = directions[static_cast<std::size_t>(((index + steps % 4) + 4) % 4)];
}

bool BuySelection::Face(int dx, int dy) {
    if (!Turnable() || (dx == 0 && dy == 0)) return false;

    const int facing = std::llabs(dx) > std::llabs(dy) ? (dx > 0 ? 4 : 64) : (dy > 0 ? 16 : 1);
    const bool changed = facing != direction_;
    direction_ = facing;
    return changed;
}

void BuySelection::Reconcile(const std::vector<EditableLotObject>& objects) {
    if (!target_ || !target_->IsPlaced || !target_->PlacedObject) return;
    const EditableLotObject& held = *target_->PlacedObject;

    const auto current = std::find_if(objects.begin(), objects.end(), [&](const EditableLotObject& o) {
        return o.Id == held.Id && o.Guid == held.Guid;
    });
    if (current == objects.end() || !StoryLevel(current->Level) || current->Level != held.Level ||
        (!current->Movable && !current->Sellable)) {
        Cancel();
        return;
    }

    target_ = SelectionTarget::Placed(*current);
}

PlacementPreview::GhostData PlacementPreview::GhostData::FromJson(const Base::Json& json) {
    Object(json, "ghost");
    GhostData ghost;
    ghost.X = Single(Required(json, "x"), "x");
    ghost.Y = Single(Required(json, "y"), "y");
    ghost.Scene = LotScene::FromElement(Required(json, "scene"));
    return ghost;
}

void PlacementPreview::GhostData::Validate(bool wallSurface) const {
    if (!Base::IsFinite(X) || !Base::IsFinite(Y) || std::fabs(X) > 65536.0f || std::fabs(Y) > 65536.0f ||
        Scene.Sprites.size() > 2048 || Scene.Textures.size() > 4096 || Scene.Meshes || Scene.HasTerrain())
        throw ContentError("Invalid placement ghost");

    if (wallSurface)
        Scene.ValidateWallSurface();
    else
        Scene.Validate();
}

PlacementPreview PlacementPreview::FromJson(const Base::Json& json) {
    if (json.IsNull()) throw ContentError("Placement preview JSON decoded to null");
    Object(json, "preview");
    PlacementPreview preview;
    if (const auto* ghost = Present(json, "ghost")) preview.Ghost = GhostData::FromJson(*ghost);
    preview.SchemaVersion = Int(Required(json, "schemaVersion"), "schemaVersion");
    preview.Valid = Bool(Required(json, "valid"), "valid");
    preview.Status = String(Required(json, "status"), "status");
    preview.Direction = OptionalInt(json, "direction");
    for (const auto& entry : Array(Required(json, "tiles"), "tiles")) {
        Object(entry, "tiles");
        preview.Tiles.push_back({Int(Required(entry, "x"), "x"), Int(Required(entry, "y"), "y"),
                                 Int(Required(entry, "level"), "level")});
    }
    return preview;
}

std::vector<LotScene::TerrainVertex> PlacementPreview::Geometry(const LotScene& scene) const {
    const auto* terrain = scene.ConstructionVertices();
    if (SchemaVersion != 1 || Base::Utf16Length(Status) > 128 || Tiles.empty() || Tiles.size() > 128 ||
        !scene.LotWidth || !scene.LotHeight || terrain == nullptr ||
        static_cast<long long>(terrain->size()) != static_cast<long long>(*scene.LotWidth) * *scene.LotHeight * 6)
        throw ContentError("Invalid placement preview");
    const int width = *scene.LotWidth, height = *scene.LotHeight;

    if (Ghost) Ghost->Validate();

    std::vector<LotScene::TerrainVertex> result;
    result.reserve(Tiles.size() * 6);
    for (const auto& tile : Tiles) {
        if (tile.X < -128 || tile.X > 255 || tile.Y < -128 || tile.Y > 255 || !StoryLevel(tile.Level))
            throw ContentError("Placement footprint exceeds limits");

        if (tile.Level == scene.SelectedLevel() && tile.X >= 0 && tile.X < width && tile.Y >= 0 && tile.Y < height) {
            const auto start = static_cast<std::size_t>((tile.Y * width + tile.X) * 6);
            for (std::size_t i = 0; i < 6; i++) result.push_back((*terrain)[start + i]);
        }
    }
    return result;
}

std::vector<PlacementPreview::TileDiamond> PlacementPreview::TileDiamonds(const LotScene& scene) const {
    if (SchemaVersion != 1 || Base::Utf16Length(Status) > 128 || Tiles.empty() || Tiles.size() > 128 ||
        !scene.LotWidth || !scene.LotHeight)
        throw ContentError("Invalid placement preview");
    const int width = *scene.LotWidth, height = *scene.LotHeight;
    const auto expected = static_cast<long long>(width) * height * 6;
    const auto fits = [&](const LotScene::TerrainList* terrain) {
        return terrain != nullptr && static_cast<long long>(terrain->size()) == expected;
    };

    // The ground if it covers the lot, else the floor being built on.
    const bool onGround = static_cast<long long>(scene.TerrainCount()) == expected;
    const LotScene::TerrainList* construction = onGround ? nullptr : scene.ConstructionVertices();
    const int baseLevel = onGround ? 1 : scene.SelectedLevel();
    if (!onGround && !fits(construction)) throw ContentError("Invalid placement preview");

    if (Ghost) Ghost->Validate();

    std::vector<TileDiamond> result;
    result.reserve(Tiles.size());
    for (const auto& tile : Tiles) {
        if (tile.X < -128 || tile.X > 255 || tile.Y < -128 || tile.Y > 255 || !StoryLevel(tile.Level))
            throw ContentError("Placement footprint exceeds limits");

        if (tile.X >= 0 && tile.X < width && tile.Y >= 0 && tile.Y < height) {
            const auto start = static_cast<std::size_t>((tile.Y * width + tile.X) * 6);
            const float lift =
                static_cast<float>(LotScene::Elevation(tile.Level) - LotScene::Elevation(baseLevel)) *
                StoryLiftPerLevel;
            const auto corner = [&](std::size_t i) {
                const auto vertex = onGround ? scene.TerrainAt(start + i) : (*construction)[start + i];
                return Base::Vector2{vertex.X, vertex.Y - lift};
            };
            const TileDiamond diamond{corner(0), corner(1), corner(2), corner(4), tile.Level};
            if (Base::DistanceSquared(diamond.Top, diamond.Bottom) > 1.0f) result.push_back(diamond);
        }
    }
    return result;
}

BuyCatalogPluginViewsResponse BuyCatalogPluginViewsResponse::FromJson(const Base::Json& json) {
    Object(json, "response");
    BuyCatalogPluginViewsResponse response;
    for (const auto& entry : Array(Required(json, "views"), "views")) {
        Object(entry, "views");
        auto& view = response.Views.emplace_back();
        view.PackId = String(Required(entry, "packId"), "packId");
        view.TabId = String(Required(entry, "tabId"), "tabId");
        view.TabLabel = String(Required(entry, "tabLabel"), "tabLabel");
        view.Hotkey = OptionalString(entry, "hotkey");
        view.HideMatchedFromStandardCatalog =
            Bool(Required(entry, "hideMatchedFromStandardCatalog"), "hideMatchedFromStandardCatalog");
        for (const auto& item : Array(Required(entry, "collections"), "collections")) {
            Object(item, "collections");
            view.Collections.push_back({String(Required(item, "id"), "id"), String(Required(item, "label"), "label"),
                                        OptionalString(item, "tooltip"), Int(Required(item, "count"), "count")});
        }
    }
    return response;
}

}  // namespace SimsSDL
