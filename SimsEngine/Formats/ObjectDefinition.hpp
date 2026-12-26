#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"

namespace SimsEngine::Formats {

// 16-bit OBJD field indices matching string table 204 labels.
enum class ObjdField {
    Version1 = 0,
    Version2 = 1,
    InitialStackSize = 2,
    BaseGraphic = 3,
    NumGraphics = 4,
    TreeTableId = 7,
    InteractionGroup = 8,
    Type = 9,
    UsesFnTable = 22,
    MasterId = 10,
    SubIndex = 11,
    AnimTableId = 13,
    Guid1 = 14,
    Guid2 = 15,
    Disabled = 16,
    Price = 18,
    BodyStringsId = 19,
    SlotsId = 20,
    SalePrice = 34,
    InitialDepreciation = 35,
    DailyDepreciation = 36,
    SelfDepreciating = 37,
    DepreciationLimit = 38,
    RoomSort = 39,
    FunctionSort = 40,
    FunctionFlags = FunctionSort,
    CatalogStringsId = 41,
    IsGlobalSimObject = 42,
    WallStyle = 46,
    ObjectVersion = 49,
    MotiveEffectsId = 51,
    CatalogPopupId = 54,
    LevelOffset = 56,
    Shadow = 57,
    ShadowBrightness = 79,
    NumAttributes = 58,
    FrontDirection = 61,
    MtLeadObject = 63,
    DynamicSpritesBaseId = 64,
    NumDynamicSprites = 65,
    ChairEntryFlags = 66,
    TileWidth = 67,
    InhibitSuitCopying = 68,
    BuildModeType = 69,
    OriginalGuid1 = 70,
    OriginalGuid2 = 71,
    SuitGuid1 = 72,
    SuitGuid2 = 73,
    FootprintMask = 77,
    NumTypeAttributes = 90,
    TypeAttributesGuid1 = 92,
    TypeAttributesGuid2 = 93,
    FunctionSubsort = 94,
    VitaBoyFlags = 102,
    ThumbnailGraphic = 75,
};

class Objd {
public:
    static Objd Read(const IffFile& file, const IffChunk& chunk);

    const std::vector<std::uint16_t>& Fields() const { return *fields_; }
    std::uint16_t operator[](ObjdField field) const {
        return static_cast<int>(field) < static_cast<int>(fields_->size()) ? (*fields_)[static_cast<int>(field)] : 0;
    }

    std::uint32_t Version() const { return Pair(ObjdField::Version1, ObjdField::Version2); }
    std::uint32_t Guid() const { return Pair(ObjdField::Guid1, ObjdField::Guid2); }
    std::uint32_t TypeAttributesGuid() const {
        const auto proxy = Pair(ObjdField::TypeAttributesGuid1, ObjdField::TypeAttributesGuid2);
        return proxy != 0 ? proxy : Guid();
    }
    std::int16_t ThumbnailGraphicIndex() const { return static_cast<std::int16_t>((*this)[ObjdField::ThumbnailGraphic]); }
    int ThumbnailDirectionIndex() const {
        return (static_cast<std::int16_t>((*this)[ObjdField::FrontDirection]) + 4) & 7;
    }

private:
    explicit Objd(std::vector<std::uint16_t> fields)
        : fields_(std::make_shared<const std::vector<std::uint16_t>>(std::move(fields))) {}
    std::uint32_t Pair(ObjdField low, ObjdField high) const {
        return (*this)[low] | std::uint32_t{(*this)[high]} << 16;
    }
    // Never changed once read, so copies share it (the registry's archive cache and its entries hold the same ones).
    std::shared_ptr<const std::vector<std::uint16_t>> fields_;
};

struct Objf {
    using Function = std::pair<std::uint16_t, std::uint16_t>;  // (Guard, Action)

    std::vector<Function> Functions;

    static std::vector<std::uint16_t> DefaultActionFunctions(const Objd& definition);
    static std::vector<Function> FunctionEntries(const IffFile& file, const IffChunk& objdChunk, const Objd& definition);
    static std::vector<std::uint16_t> ActionFunctions(const IffFile& file, const IffChunk& objdChunk,
                                                      const Objd& definition);
    static Objf Read(const IffFile& file, const IffChunk& chunk);
};

struct Glob {
    std::string Name;

    static Glob Read(const IffFile& file, const IffChunk& chunk);
};

}  // namespace SimsEngine::Formats
