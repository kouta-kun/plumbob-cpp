#pragma once

// CatalogAndPlacementModels.cs: the catalog pages, the buy selection and the placement preview.
// PlacementTooltip is in its own files. PanelDescription belongs to the plugin panels, which are not ported.
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Base/Json.hpp"
#include "Base/Numerics.hpp"
#include "SimsSDL/Core/GameplayPanel.hpp"
#include "SimsSDL/Core/LotScene.hpp"

namespace SimsSDL {

// The FromJson functions throw Base::JsonException on a missing or mistyped member. Validate() is a separate step,
// as in the C#.
struct BuyCatalogPage {
    struct Item {
        std::uint32_t Guid = 0;
        std::string Name;
        std::string Description;
        int Price = 0;
        int Category = 0;
        std::optional<GameplayPanelState::Image> Icon, Preview;
        std::optional<std::vector<std::string>> Ratings;
    };

    int SchemaVersion = 0;
    int Category = 0;
    std::optional<int> Room;
    std::optional<std::vector<int>> FunctionCounts;
    std::optional<int> Subsort;
    std::optional<std::vector<int>> FunctionSubsortCounts;
    int Offset = 0;
    int Total = 0;
    std::vector<Item> Items;

    static BuyCatalogPage FromJson(const Base::Json& json);
    static BuyCatalogPage Parse(std::string_view json) { return FromJson(Base::Json::Parse(json)); }

    std::optional<int> NextOffset(int visibleCapacity) const;
    void Validate(bool buildObjects = false, bool pluginCollection = false) const;

private:
    static bool Ordered(const Item& previous, const Item& item);
};

struct BuildCatalogPage {
    enum class CatalogKind { Floor, Wall, WallStyle, Water, Roof, Foundation };

    struct Target {
        bool IsObject = false;
        std::uint32_t Value = 0;

        bool IsPattern() const { return !IsObject; }
        std::uint16_t PatternId() const { return static_cast<std::uint16_t>(Value); }
        std::uint32_t ObjectGuid() const { return Value; }

        static Target Pattern(std::uint16_t id) { return {false, id}; }
        static Target Object(std::uint32_t guid) { return {true, guid}; }

        friend auto operator<=>(const Target&, const Target&) = default;
    };

    struct Item {
        std::uint16_t Id = 0;
        std::string Name;
        std::string Description;
        int Price = 0;
        std::string File;
        std::optional<std::uint16_t> Pattern;
        std::optional<std::uint32_t> Guid;

        BuildCatalogPage::Target Target() const {
            return Guid ? BuildCatalogPage::Target::Object(*Guid) : BuildCatalogPage::Target::Pattern(Id);
        }
        std::uint64_t SortKey() const { return Guid ? *Guid + std::uint64_t{65536} : Id; }

        std::optional<GameplayPanelState::Image> Icon, Preview;
    };

    int SchemaVersion = 0;
    CatalogKind Kind = CatalogKind::Floor;
    int Offset = 0;
    int Total = 0;
    std::vector<Item> Items;

    static BuildCatalogPage FromJson(const Base::Json& json);
    static BuildCatalogPage Parse(std::string_view json) { return FromJson(Base::Json::Parse(json)); }

    std::optional<int> NextOffset(int visibleCapacity) const;
    void Validate() const;
};

struct EditableLotObject {
    int Id = 0;
    std::uint32_t Guid = 0;
    int Level = 0;
    int Direction = 0;
    bool Movable = false;
    bool Sellable = false;
    std::optional<int> CatalogCategory;
    std::optional<int> MultiTileMasterID;

    friend bool operator==(const EditableLotObject&, const EditableLotObject&) = default;
};

class BuySelection {
public:
    struct SelectionTarget {
        bool IsPlaced = false;
        std::uint32_t CatalogGuid = 0;
        std::optional<EditableLotObject> PlacedObject;

        bool IsCatalog() const { return !IsPlaced; }

        static SelectionTarget Catalog(std::uint32_t guid) { return {false, guid, std::nullopt}; }
        static SelectionTarget Placed(const EditableLotObject& obj) { return {true, obj.Guid, obj}; }

        friend bool operator==(const SelectionTarget&, const SelectionTarget&) = default;
    };

    const std::optional<SelectionTarget>& Target() const { return target_; }
    int Direction() const { return direction_; }

    void ChooseCatalog(std::uint32_t guid);
    void ChooseObject(const EditableLotObject& lotObject);
    void SetDirection(int direction);
    void Rotate(int steps = 1);
    // Maxis direction bitmasks: 1 = north (-y), 4 = east (+x), 16 = south (+y), 64 = west (-x).
    bool Face(int dx, int dy);
    void Cancel() { target_.reset(); }
    void Reconcile(const std::vector<EditableLotObject>& objects);

private:
    bool Turnable() const;

    std::optional<SelectionTarget> target_;
    int direction_ = 1;
};

struct PlacementPreview {
    struct Tile {
        int X = 0, Y = 0, Level = 0;
        friend bool operator==(const Tile&, const Tile&) = default;
    };

    struct GhostData {
        float X = 0, Y = 0;
        LotScene Scene;

        static GhostData FromJson(const Base::Json& json);
        static GhostData Parse(std::string_view json) { return FromJson(Base::Json::Parse(json)); }

        void Validate(bool wallSurface = false) const;
    };

    std::optional<GhostData> Ghost;
    int SchemaVersion = 0;
    bool Valid = false;
    std::string Status;
    std::optional<int> Direction;
    std::vector<Tile> Tiles;

    static PlacementPreview FromJson(const Base::Json& json);
    static PlacementPreview Parse(std::string_view json) { return FromJson(Base::Json::Parse(json)); }

    std::vector<LotScene::TerrainVertex> Geometry(const LotScene& scene) const;

    // Matches EntityTransform.StoryHeight * 40.
    static constexpr float StoryLiftPerLevel = 2.95f * 40.0f;

    struct TileDiamond {
        Base::Vector2 Top, Right, Bottom, Left;
        int Level = 0;
    };

    std::vector<TileDiamond> TileDiamonds(const LotScene& scene) const;
};

struct BuyCatalogPluginCollection {
    std::string Id;
    std::string Label;
    std::optional<std::string> Tooltip;
    int Count = 0;
};

struct BuyCatalogPluginView {
    std::string PackId;
    std::string TabId;
    std::string TabLabel;
    std::optional<std::string> Hotkey;
    bool HideMatchedFromStandardCatalog = false;
    std::vector<BuyCatalogPluginCollection> Collections;
};

struct BuyCatalogPluginViewsResponse {
    std::vector<BuyCatalogPluginView> Views;

    static BuyCatalogPluginViewsResponse FromJson(const Base::Json& json);
    static BuyCatalogPluginViewsResponse Parse(std::string_view json) { return FromJson(Base::Json::Parse(json)); }
};

}  // namespace SimsSDL
