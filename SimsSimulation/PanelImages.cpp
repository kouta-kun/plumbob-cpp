#include "SimsSimulation/PanelImages.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "Base/BinaryPrimitives.hpp"
#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/Number.hpp"
#include "Base/Path.hpp"
#include "Base/Sha256.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Formats/Palette.hpp"
#include "SimsEngine/Formats/ResourceReader.hpp"
#include "SimsEngine/Formats/Sprite.hpp"
#include "SimsSimulation/BitmapCodec.hpp"
#include "SimsSimulation/ObjectCatalog.hpp"

namespace SimsSimulation {

using Base::Json;
using namespace SimsEngine::Formats;
using namespace SimsEngine::Simulation;
using SimsEngine::Content::BehaviorScope;
using SimsEngine::Content::ObjectScan;

namespace {

const ResourceType Bmp = ResourceType::Parse("BMP_");

const std::map<std::uint16_t, std::string> DefaultUiGraphicsPaths = {
    {107, "CPanel/Buttons/UnknownFace.bmp"},
    {598, "CPanel/CatalogUnknown.bmp"},
    {1103, "CPanel/Buttons/CamFrameLarge.bmp"},
    {1104, "CPanel/Buttons/CamFrameCust.bmp"},
    {2008, "CPanel/Buttons/Objects.bmp"},
    {2009, "CPanel/Buttons/Options.bmp"},
    {2010, "CPanel/Buttons/People.bmp"},
    {2011, "CPanel/Buttons/RotRight.bmp"},
    {2026, "CPanel/Buttons/pause.bmp"},
    {4301, "cpanel/Catalog/ThumbTemplate1Frame.BMP"},
    {4302, "CPanel/People/PeopleTemplate.bmp"},
    {4500, "CPanel/Buttons/Mood.bmp"},
    {9005, "Other/TragedyMask.bmp"},
};

std::shared_ptr<const IffFile> PrivateFile(const std::shared_ptr<TypeRecord>& type) {
    if (!type) return nullptr;
    const auto* scope = dynamic_cast<const BehaviorScope*>(type->BehaviorScope.get());
    return scope != nullptr ? scope->Private : nullptr;
}

std::uint16_t MasterFrom(const IffFile& file, std::uint16_t id, std::uint16_t masterId, std::uint16_t subIndex) {
    if (masterId != 0 && subIndex != 0xFFFF) {
        for (const IffChunk* chunk : file.OfType(ResourceType::Objd)) {
            try {
                const auto master = Objd::Read(file, *chunk);
                if (master[ObjdField::MasterId] == masterId && master[ObjdField::SubIndex] == 0xFFFF)
                    return master[ObjdField::CatalogStringsId];
            } catch (const ResourceFormatException&) {
            }
        }
    }
    return id;
}

std::uint16_t MasterCatalogStringsId(const IffFile& file, const Objd& definition) {
    return MasterFrom(file, definition[ObjdField::CatalogStringsId], definition[ObjdField::MasterId], definition[ObjdField::SubIndex]);
}

std::uint16_t MasterCatalogStringsId(const IffFile& file, const std::vector<std::int16_t>& definition) {
    const auto word = [&](ObjdField field) {
        const auto index = static_cast<std::size_t>(field);
        return index < definition.size() ? static_cast<std::uint16_t>(definition[index]) : std::uint16_t{0};
    };
    return MasterFrom(file, word(ObjdField::CatalogStringsId), word(ObjdField::MasterId), word(ObjdField::SubIndex));
}

int ReadInt32(const Base::Bytes& data, std::size_t offset) {
    return Base::BinaryPrimitives::ReadInt32LittleEndian(Base::ByteSpan(data).subspan(offset));
}

bool StartsWithIgnoreCase(std::string_view value, std::string_view prefix) {
    return value.size() >= prefix.size() && Base::EqualsOrdinalIgnoreCase(value.substr(0, prefix.size()), prefix);
}

bool EndsWithIgnoreCase(std::string_view value, std::string_view suffix) {
    return value.size() >= suffix.size() && Base::EqualsOrdinalIgnoreCase(value.substr(value.size() - suffix.size()), suffix);
}

// uint.TryParse with NumberStyles.HexNumber
std::optional<std::uint32_t> TryParseHex(std::string_view text) {
    text = Base::Trim(text);
    if (text.empty()) return std::nullopt;
    std::uint64_t value = 0;
    for (const char c : text) {
        const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (digit < 0) return std::nullopt;
        value = value * 16 + static_cast<unsigned>(digit);
        if (value > 0xFFFFFFFFULL) return std::nullopt;
    }
    return static_cast<std::uint32_t>(value);
}

// uint.TryParse with NumberStyles.Integer
std::optional<std::uint32_t> TryParseUnsigned(std::string_view text) {
    text = Base::Trim(text);
    const bool negative = !text.empty() && text[0] == '-';
    if (!text.empty() && (text[0] == '+' || text[0] == '-')) text.remove_prefix(1);
    if (text.empty()) return std::nullopt;
    std::uint64_t value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return std::nullopt;
        value = value * 10 + static_cast<unsigned>(c - '0');
        if (value > 0xFFFFFFFFULL) return std::nullopt;
    }
    if (negative && value != 0) return std::nullopt;
    return static_cast<std::uint32_t>(value);
}

std::optional<std::uint16_t> TryParseUshort(const std::string& text) {
    const auto value = StartsWithIgnoreCase(text, "0x") ? TryParseHex(std::string_view(text).substr(2)) : TryParseUnsigned(text);
    if (!value || *value > 0xFFFF) return std::nullopt;
    return static_cast<std::uint16_t>(*value);
}

std::optional<std::uint32_t> TryParseUint(const std::string& text) {
    if (StartsWithIgnoreCase(text, "0x")) return TryParseHex(std::string_view(text).substr(2));
    if (const auto value = TryParseUnsigned(text)) return value;
    if (const auto value = Base::TryParseInt32(text)) return static_cast<std::uint32_t>(*value);
    return std::nullopt;
}

std::optional<Base::Bytes> ChunkBytes(const IffFile* file, std::uint16_t id) {
    const IffChunk* chunk = file != nullptr ? file->Find(Bmp, id) : nullptr;
    if (chunk == nullptr) return std::nullopt;
    return chunk->Data().ToArray();
}

}  // namespace

Json PanelImages::Portrait(SimulationWorld& world, XPerson* person) {
    int key = 0;
    if (person->TypeRecord) {
        key = person->TypeRecord->Key;
    } else if (const auto* found = world.Neighbors.Find((*person)[PersonData::NeighborId])) {
        key = (*found)->TypeRecordKey;
    }
    if (key != 0) {
        auto portrait = Portrait(static_cast<std::uint32_t>(key));
        if (!portrait.IsNull()) return portrait;
    }
    if (const auto scopeFile = PrivateFile(person->TypeRecord)) {
        for (const auto& [id, columns] : {std::pair<std::uint16_t, int>{2002, 3}, {2006, 1}, {2005, 1}}) {
            auto picture = Store(scopeFile, id, columns);
            if (!picture.IsNull()) return picture;
        }
    }
    return StoreUiBitmapById(107, 4, 3);
}

Json PanelImages::Portrait(std::uint32_t guid) {
    const auto entry = registry_->Find(guid);
    if (!entry) return Json();
    auto picture = Store(entry->File, 2002, 3);
    if (picture.IsNull()) picture = Store(entry->File, 2006, 1);
    if (picture.IsNull()) picture = Store(entry->File, 2005, 1);
    return picture;
}

Json PanelImages::NeighborPortrait(std::uint32_t guid) {
    const auto entry = registry_->Find(guid);
    return entry ? Store(entry->File, 2003, 5) : Json();
}

Json PanelImages::Icon(SimulationWorld& world, XObject* owner) {
    if (owner == nullptr) return Json();
    if (auto* person = dynamic_cast<XPerson*>(owner)) return Portrait(world, person);

    auto guid = static_cast<std::uint32_t>(owner->TypeRecord ? owner->TypeRecord->Key : 0);
    const auto& definition = owner->Definition;
    if (guid == 0 && definition.size() > static_cast<std::size_t>(ObjdField::Guid2)) {
        const std::uint32_t g1 = static_cast<std::uint16_t>(definition[static_cast<std::size_t>(ObjdField::Guid1)]);
        const std::uint32_t g2 = static_cast<std::uint16_t>(definition[static_cast<std::size_t>(ObjdField::Guid2)]);
        guid = g1 | (g2 << 16);
    }
    if (definition.size() > static_cast<std::size_t>(ObjdField::Type) &&
        definition[static_cast<std::size_t>(ObjdField::Type)] == XPerson::PersonType) {
        auto portrait = guid != 0 ? Portrait(guid) : Json();
        return !portrait.IsNull() ? portrait : StoreUiBitmapById(107, 4, 3);
    }

    if (guid != 0) {
        if (const auto entry = registry_->Find(guid)) {
            auto masterEntry = registry_->FindAlternativeType(*entry);
            if (!masterEntry) masterEntry = entry;
            const bool sub = masterEntry->Guid() != guid;
            auto picture = ItemIcon(masterEntry->Guid());
            if (picture.IsNull() && sub) picture = ItemIcon(guid);
            if (picture.IsNull()) picture = ObjectCatalog::CatalogIcon(*masterEntry, directory_);
            if (picture.IsNull() && sub) picture = ObjectCatalog::CatalogIcon(*entry, directory_);
            if (picture.IsNull()) picture = Store(entry->File, 2002, 3);
            if (!picture.IsNull()) return picture;
        }
    }

    if (const auto scopeFile = PrivateFile(owner->TypeRecord)) {
        const std::uint16_t id = definition.size() > static_cast<std::size_t>(ObjdField::CatalogStringsId)
                                     ? MasterCatalogStringsId(*scopeFile, definition)
                                     : std::uint16_t{0};
        auto picture = id != 0 ? Store(scopeFile, id, 0) : Json();
        if (picture.IsNull()) picture = Store(scopeFile, 2000, 0);
        if (picture.IsNull()) picture = Store(scopeFile, 2002, 3);
        if (!picture.IsNull()) return picture;
    }

    return StoreUiBitmapById(598, 2, 1);
}

Json PanelImages::TutorialIcon(SimulationWorld& world) {
    if (world.TutorialOwner == nullptr) return Json();
    const auto scopeFile = PrivateFile(world.TutorialOwner->TypeRecord);
    const auto data = ChunkBytes(scopeFile.get(), 300);
    if (!data || data->size() < 54 || (*data)[0] != 'B' || (*data)[1] != 'M') return Json();
    const int width = ReadInt32(*data, 18);
    const int height = ReadInt32(*data, 22);
    if (width <= 0 || width > 512 || height == 0 || height < -512 || height > 512) return Json();
    // Tutorial BMP_ 300 is a 6-row sheet except for single-frame 45px-tall bitmaps.
    return Store(scopeFile, 300, 1, std::abs(height) == 45 ? 1 : 6);
}

Json PanelImages::DialogImage(const SimulationDialogRecord& record) {
    if (const auto& imageFile = record.ImageFile) {
        const auto& source = imageFile->Source();
        constexpr std::string_view spec = "dialog-spec:";
        constexpr std::string_view neighbor = "dialog-neighbor:";
        if (StartsWithIgnoreCase(source, spec))
            return ResolveDynamicSpecImage(record, std::string(Base::Trim(std::string_view(source).substr(spec.size()))));
        if (StartsWithIgnoreCase(source, neighbor)) return ResolveNeighborSpecImage(source.substr(neighbor.size()));
        if (record.ImageBitmapId != 0) {
            auto picture = Store(imageFile, record.ImageBitmapId, 1, 1);
            return !picture.IsNull() ? picture : StoreSpriteFrame(imageFile, record.ImageBitmapId);
        }
    }
    return record.Icon != nullptr ? ResolveObjectOrPersonDialogThumbnail(record.Icon) : Json();
}

Json PanelImages::ItemIcon(std::uint32_t guid) {
    const auto entry = registry_->Find(guid);
    if (!entry) return Json();
    auto masterEntry = registry_->FindAlternativeType(*entry);
    if (!masterEntry) masterEntry = entry;
    auto id = MasterCatalogStringsId(*masterEntry->File, masterEntry->Definition);
    if (id == 0) id = MasterCatalogStringsId(*entry->File, entry->Definition);
    auto picture = Store(masterEntry->File, id, 0);
    return !picture.IsNull() ? picture : Store(entry->File, id, 0);
}

std::string PanelImages::ItemName(std::uint32_t guid, std::uint8_t language) const {
    if (const auto entry = registry_->Find(guid)) {
        const auto name = entry->CatalogString(0, language);
        if (name && !name->empty()) return *name;
    }
    return "Unknown Item (" + std::to_string(static_cast<std::int32_t>(guid)) + ")";
}

std::string PanelImages::ItemDescription(std::uint32_t guid, std::uint8_t language) const {
    const auto entry = registry_->Find(guid);
    return entry ? entry->CatalogString(1, language).value_or("") : std::string();
}

Json PanelImages::ResolveDynamicSpecImage(const SimulationDialogRecord& record, const std::string& spec) {
    if (spec.empty()) return Json();
    const auto cacheKey = "spec:" + spec;
    if (const auto cached = storedCustom_.find(cacheKey); cached != storedCustom_.end()) return cached->second;

    const auto spaceIndex = spec.find(' ');
    const std::string command(Base::Trim(spec.substr(0, spaceIndex)));
    const std::string arg = spaceIndex == std::string::npos ? std::string() : std::string(Base::Trim(spec.substr(spaceIndex + 1)));
    const auto is = [&](std::string_view name) { return Base::EqualsOrdinalIgnoreCase(command, name); };

    Json result;
    if (is("gz") && TryParseUshort(arg)) {
        if (const auto raw = ReadUiGraphicsBitmapById(*TryParseUshort(arg))) result = StoreCroppedHorizontalFrame(*raw, 0, 3, false);
    } else if (is("gzi") && TryParseUshort(arg)) {
        if (const auto raw = ReadUiGraphicsBitmapById(*TryParseUshort(arg))) result = StoreRawBmpBytes(*raw, 1, 1);
    } else if (is("guid") && TryParseUint(arg)) {
        result = ResolveEntryDialogThumbnail(registry_->Find(*TryParseUint(arg)));
    } else if (is("rel")) {
        // BMP_ 2003 frame 2 (of 5) is the neutral relationship portrait.
        std::shared_ptr<const IffFile> charFile;
        if (const auto relGuid = TryParseUint(arg); relGuid && *relGuid != 0) {
            if (const auto relEntry = registry_->Find(*relGuid)) charFile = relEntry->File;
        }
        if (!charFile && record.Icon != nullptr) charFile = PrivateFile(record.Icon->TypeRecord);
        if (const auto data = ChunkBytes(charFile.get(), 2003)) result = StoreCroppedHorizontalFrame(*data, 2, 5, false);
    } else if (is("job")) {
        if (const auto jobIndex = Base::TryParseInt32(arg); jobIndex && *jobIndex >= 1) {
            if (const auto raw = ReadUiGraphicsFile("CPanel/Backgrounds/JobIconMultiPopup.bmp"))
                result = StoreCroppedHorizontalFrame(*raw, *jobIndex - 1, 11, false);
        }
    }

    return storedCustom_[cacheKey] = result;
}

Json PanelImages::ResolveNeighborSpecImage(const std::string& neighborPayload) {
    const auto cacheKey = "neighbor:" + neighborPayload;
    if (const auto cached = storedCustom_.find(cacheKey); cached != storedCustom_.end()) return cached->second;

    const auto colon = neighborPayload.find(':');
    const auto hexGuid = neighborPayload.substr(0, colon);
    const auto name = colon == std::string::npos ? std::string() : neighborPayload.substr(colon + 1);
    Entry entry;
    if (const auto guid = TryParseHex(hexGuid); guid && *guid != 0) entry = registry_->Find(*guid);
    if (!entry && !name.empty()) {
        for (const auto& candidate : registry_->Entries()) {
            const auto file = candidate->Source.substr(0, candidate->Source.find('#'));
            if (candidate->Scan != ObjectScan::People ||
                !Base::EqualsOrdinalIgnoreCase(Base::Path::GetFileNameWithoutExtension(file), name))
                continue;
            entry = candidate;
            break;
        }
    }
    return storedCustom_[cacheKey] = ResolveEntryDialogThumbnail(entry);
}

Json PanelImages::ResolveObjectOrPersonDialogThumbnail(XObject* iconObj) {
    const auto guid = static_cast<std::uint32_t>(iconObj->TypeRecord ? iconObj->TypeRecord->Key : 0);
    const auto scopeFile = PrivateFile(iconObj->TypeRecord);
    if (dynamic_cast<XPerson*>(iconObj) != nullptr) {
        std::shared_ptr<const IffFile> entryFile;
        if (guid != 0) {
            if (const auto entry = registry_->Find(guid)) entryFile = entry->File;
        }
        return ResolvePersonDialogThumbnail(scopeFile, entryFile);
    }

    if (guid != 0) {
        if (const auto objEntry = registry_->Find(guid)) return ResolveEntryDialogThumbnail(objEntry);
    }

    if (scopeFile) {
        const auto word = [&](ObjdField field) {
            return static_cast<std::uint16_t>(iconObj->Definition.at(static_cast<std::size_t>(field)));
        };
        auto bmpId = word(ObjdField::CatalogStringsId);
        if (word(ObjdField::MasterId) != 0 && word(ObjdField::SubIndex) != 0xFFFF)
            bmpId = MasterFrom(*scopeFile, bmpId, word(ObjdField::MasterId), word(ObjdField::SubIndex));
        if (bmpId != 0) {
            if (const auto data = ChunkBytes(scopeFile.get(), bmpId)) {
                const int width = data->size() >= 22 ? ReadInt32(*data, 18) : 0;
                return StoreObjectDialogBox(*data, 0, width >= 46 ? 2 : 1);
            }
        }
    }
    return Json();
}

Json PanelImages::ResolveEntryDialogThumbnail(const Entry& entry) {
    if (!entry) return Json();
    char guid[9];
    std::snprintf(guid, sizeof guid, "%08X", entry->Guid());
    const auto cacheKey = std::string("thumb:") + guid + ":" + entry->Source;
    if (const auto cached = storedCustom_.find(cacheKey); cached != storedCustom_.end()) return cached->second;

    Json result;
    if (entry->Scan == ObjectScan::People || entry->File->Find(Bmp, 2002) != nullptr) {
        result = ResolvePersonDialogThumbnail(entry->File, nullptr);
    } else if (const auto rendered = ObjectCatalog::RenderedDialogPreview(*entry)) {
        result = StoreObjectDialogBox(*rendered, 0, 1);
    } else {
        const auto bmpId = MasterCatalogStringsId(*entry->File, entry->Definition);
        if (bmpId != 0) {
            if (const auto data = ChunkBytes(entry->File.get(), bmpId)) {
                const int width = data->size() >= 22 ? ReadInt32(*data, 18) : 0;
                result = StoreObjectDialogBox(*data, 0, width >= 46 ? 2 : 1);
            }
        }
    }

    return storedCustom_[cacheKey] = result;
}

Json PanelImages::ResolvePersonDialogThumbnail(const FilePointer& primaryFile, const FilePointer& secondaryFile) {
    const auto find = [&](std::uint16_t id) {
        auto data = ChunkBytes(primaryFile.get(), id);
        return data ? data : ChunkBytes(secondaryFile.get(), id);
    };

    if (const auto face = find(2002)) return StorePersonDialogThumbnail(*face, false);
    if (const auto largeSpeech = find(2006)) return StorePersonDialogThumbnail(*largeSpeech, true);
    if (const auto mediumSpeech = find(2005)) return StorePersonDialogThumbnail(*mediumSpeech, true);
    if (const auto unknownFace = ReadUiGraphicsBitmapById(107)) return StorePersonDialogThumbnail(*unknownFace, false);
    return Json();
}

std::pair<int, int> PanelImages::PersonFaceSheetGrid(int width, int height) {
    if ((width == 140 || width == 180) && height >= 120) return {4, 3};
    if (width >= 90 && height >= 90) return {3, 3};
    if (width >= 90) return {3, 1};
    return {1, 1};
}

std::tuple<int, int, Base::Bytes> PanelImages::CompositePersonDialogThumbnail(int width, int height, const Base::Bytes& rgba,
                                                                              const std::optional<Base::Bytes>& peopleTemplateBmp,
                                                                              bool keyCornerColor) {
    const auto [cols, rows] = PersonFaceSheetGrid(width, height);
    const int frameW = std::max(1, width / cols);
    const int frameH = std::max(1, height / rows);
    const int keyR5 = rgba.size() >= 4 ? rgba[0] >> 3 : -1;
    const int keyG6 = rgba.size() >= 4 ? rgba[1] >> 2 : -1;
    const int keyB5 = rgba.size() >= 4 ? rgba[2] >> 3 : -1;
    const auto copyRow = [](const Base::Bytes& source, std::size_t from, Base::Bytes& target, std::size_t to, std::size_t count) {
        if (from + count > source.size() || to + count > target.size())
            throw Base::ArgumentException("Offset and length were out of bounds for the array.");
        std::copy_n(source.begin() + static_cast<std::ptrdiff_t>(from), count, target.begin() + static_cast<std::ptrdiff_t>(to));
    };

    if (peopleTemplateBmp) {
        const auto decoded = BitmapCodec::Read(*peopleTemplateBmp);
        const int tplFullW = decoded.Width, tplH = decoded.Height;
        const int tplW = tplFullW >= 180 ? tplFullW / 4 : tplFullW;
        Base::Bytes outRgba(static_cast<std::size_t>(tplW) * tplH * 4);
        for (int y = 0; y < tplH; y++)
            copyRow(decoded.Rgba, static_cast<std::size_t>(y) * tplFullW * 4, outRgba, static_cast<std::size_t>(y) * tplW * 4,
                    static_cast<std::size_t>(tplW) * 4);

        // Inset within PeopleTemplate.bmp's 2px outer border bevel.
        const int bevelX = tplW > 4 ? 2 : 0;
        const int bevelY = tplH > 4 ? 2 : 0;
        const int offsetX = (tplW - frameW) / 2;
        const int offsetY = (tplH - frameH) / 2;

        for (int y = 0; y < frameH; y++) {
            const int dstY = offsetY + y;
            if (dstY < bevelY || dstY >= tplH - bevelY) continue;
            for (int x = 0; x < frameW; x++) {
                const int dstX = offsetX + x;
                if (dstX < bevelX || dstX >= tplW - bevelX) continue;
                const auto srcIdx = static_cast<std::size_t>(y * width + x) * 4;
                if (rgba.at(srcIdx + 3) == 0) continue;
                const int r = rgba[srcIdx], g = rgba[srcIdx + 1], b = rgba[srcIdx + 2];
                if (r == 255 && g == 0 && b == 255) continue;
                if (keyCornerColor && (r >> 3) == keyR5 && (g >> 2) == keyG6 && (b >> 3) == keyB5) continue;
                const auto dstIdx = static_cast<std::size_t>(dstY * tplW + dstX) * 4;
                outRgba.at(dstIdx) = static_cast<std::uint8_t>(r);
                outRgba.at(dstIdx + 1) = static_cast<std::uint8_t>(g);
                outRgba.at(dstIdx + 2) = static_cast<std::uint8_t>(b);
                outRgba.at(dstIdx + 3) = 255;
            }
        }
        return {tplW, tplH, std::move(outRgba)};
    }

    Base::Bytes cropped(static_cast<std::size_t>(frameW) * frameH * 4);
    for (int y = 0; y < frameH; y++)
        copyRow(rgba, static_cast<std::size_t>(y) * width * 4, cropped, static_cast<std::size_t>(y) * frameW * 4,
                static_cast<std::size_t>(frameW) * 4);
    return {frameW, frameH, std::move(cropped)};
}

Json PanelImages::StorePersonDialogThumbnail(const Base::Bytes& faceSheetData, bool keyCornerColor) {
    try {
        const auto decoded = BitmapCodec::Read(faceSheetData);
        const auto [outW, outH, outRgba] = CompositePersonDialogThumbnail(decoded.Width, decoded.Height, decoded.Rgba,
                                                                          ReadUiGraphicsBitmapById(4302), keyCornerColor);
        return StoreRawBmpBytes(BitmapCodec::Write(outW, outH, outRgba), 1, 1);
    } catch (const std::exception&) {
        return Json();
    }
}

Json PanelImages::StoreObjectDialogBox(const Base::Bytes& bmpData, int frameIndex, int frameCount) {
    try {
        const auto decoded = BitmapCodec::Read(bmpData);
        const int width = decoded.Width, height = decoded.Height;
        const auto& rgba = decoded.Rgba;
        const int safeCount = std::max(1, frameCount);
        int frameWidth = std::max(1, width / safeCount);
        const int startX = std::clamp(frameIndex, 0, safeCount - 1) * frameWidth;
        if (startX + frameWidth > width) frameWidth = width - startX;

        constexpr int BoxW = 133, BoxH = 103;
        Base::Bytes boxRgba(BoxW * BoxH * 4);
        for (std::size_t idx = 0; idx < boxRgba.size(); idx += 4) {
            boxRgba[idx] = 255;
            boxRgba[idx + 2] = 255;
            boxRgba[idx + 3] = 255;
        }

        const int offsetX = (BoxW - frameWidth) / 2;
        const int offsetY = (BoxH - height) / 2;
        for (int y = 0; y < height; y++) {
            const int dstY = offsetY + y;
            if (static_cast<std::uint32_t>(dstY) >= static_cast<std::uint32_t>(BoxH)) continue;
            for (int x = 0; x < frameWidth; x++) {
                const int dstX = offsetX + x;
                if (static_cast<std::uint32_t>(dstX) >= static_cast<std::uint32_t>(BoxW)) continue;
                const auto srcIdx = static_cast<std::size_t>(y * width + startX + x) * 4;
                if (rgba.at(srcIdx + 3) == 0) continue;
                const int r = rgba[srcIdx], g = rgba[srcIdx + 1], b = rgba[srcIdx + 2];
                if (r == 255 && g == 0 && b == 255) continue;
                const auto dstIdx = static_cast<std::size_t>(dstY * BoxW + dstX) * 4;
                boxRgba[dstIdx] = static_cast<std::uint8_t>(r);
                boxRgba[dstIdx + 1] = static_cast<std::uint8_t>(g);
                boxRgba[dstIdx + 2] = static_cast<std::uint8_t>(b);
                boxRgba[dstIdx + 3] = 255;
            }
        }
        return StoreRawBmpBytes(BitmapCodec::Write(BoxW, BoxH, boxRgba), 1, 1);
    } catch (const std::exception&) {
        return Json();
    }
}

Json PanelImages::StoreCroppedHorizontalFrame(const Base::Bytes& bmpData, int frameIndex, int frameCount, bool compositeOnThumbTemplate) {
    try {
        const auto decoded = BitmapCodec::Read(bmpData);
        const int width = decoded.Width, height = decoded.Height;
        const int safeCount = std::max(1, frameCount);
        int frameWidth = std::max(1, width / safeCount);
        const int startX = std::clamp(frameIndex, 0, safeCount - 1) * frameWidth;
        if (startX + frameWidth > width) frameWidth = width - startX;

        Base::Bytes cropped(static_cast<std::size_t>(frameWidth) * height * 4);
        for (int y = 0; y < height; y++)
            std::copy_n(decoded.Rgba.begin() + static_cast<std::ptrdiff_t>(y * width + startX) * 4, frameWidth * 4,
                        cropped.begin() + static_cast<std::ptrdiff_t>(y) * frameWidth * 4);

        if (compositeOnThumbTemplate) {
            if (const auto templateBytes = ReadUiGraphicsBitmapById(4301)) {
                auto tpl = BitmapCodec::Read(*templateBytes);
                const int tplW = tpl.Width, tplH = tpl.Height;
                const int offsetX = (tplW - frameWidth) / 2;
                const int offsetY = (tplH - height) / 2;
                for (int y = 0; y < height; y++) {
                    const int dstY = offsetY + y;
                    if (static_cast<std::uint32_t>(dstY) >= static_cast<std::uint32_t>(tplH)) continue;
                    for (int x = 0; x < frameWidth; x++) {
                        const int dstX = offsetX + x;
                        if (static_cast<std::uint32_t>(dstX) >= static_cast<std::uint32_t>(tplW)) continue;
                        const auto srcIdx = static_cast<std::size_t>(y * frameWidth + x) * 4;
                        const int r = cropped[srcIdx], g = cropped[srcIdx + 1], b = cropped[srcIdx + 2];
                        if (r == 255 && g == 0 && b == 255) continue;
                        const auto dstIdx = static_cast<std::size_t>(dstY * tplW + dstX) * 4;
                        tpl.Rgba[dstIdx] = static_cast<std::uint8_t>(r);
                        tpl.Rgba[dstIdx + 1] = static_cast<std::uint8_t>(g);
                        tpl.Rgba[dstIdx + 2] = static_cast<std::uint8_t>(b);
                        tpl.Rgba[dstIdx + 3] = 255;
                    }
                }
                return StoreRawBmpBytes(BitmapCodec::Write(tplW, tplH, tpl.Rgba), 1, 1);
            }
        }

        if (safeCount == 1) return StoreRawBmpBytes(bmpData, 1, 1);
        return StoreRawBmpBytes(BitmapCodec::Write(frameWidth, height, cropped), 1, 1);
    } catch (const std::exception&) {
        return Json();
    }
}

Json PanelImages::StoreSpriteFrame(const FilePointer& file, std::uint16_t id) {
    const auto key = std::make_pair(file.get(), id);
    if (const auto cached = stored_.find(key); cached != stored_.end() && !cached->second.second.IsNull()) return cached->second.second;
    const IffChunk* chunk = file->Find(ResourceType::Spr2, id);
    if (chunk == nullptr) chunk = file->Find(ResourceType::Spr1, id);
    if (chunk == nullptr) return Json();
    try {
        int width, height, paletteId;
        std::vector<std::uint8_t> opaque, indices;
        if (chunk->Type == ResourceType::Spr2) {
            const auto art = DepthSprite::Read(*file, *chunk);
            if (art.Frames().empty()) return Json();
            const auto& frame = art.Frames()[0];
            width = frame.Width;
            height = frame.Height;
            paletteId = art.PaletteId();
            opaque = frame.Alpha;
            indices = frame.Indices;
        } else {
            const auto art = Sprite::Read(*file, *chunk);
            if (art.Frames().empty()) return Json();
            const auto& frame = art.Frames()[0];
            width = frame.Width;
            height = frame.Height;
            paletteId = art.PaletteId();
            opaque = frame.Opaque;
            indices = frame.Indices;
        }
        if (width <= 0 || height <= 0) return Json();
        const auto palId = static_cast<std::uint16_t>(paletteId > 0 && paletteId < 1000 ? paletteId : 0);
        const IffChunk* paletteChunk = file->Find(ResourceType::Palt, palId);
        if (paletteChunk == nullptr) {
            const auto all = file->OfType(ResourceType::Palt);
            if (all.empty()) return Json();
            paletteChunk = all.front();
        }
        const auto palette = Palette::Read(*file, *paletteChunk);
        const auto& colors = palette.Colors();
        Base::Bytes rgba(static_cast<std::size_t>(width) * height * 4);
        for (std::size_t pixel = 0; pixel < static_cast<std::size_t>(width) * height; pixel++) {
            const auto at = pixel * 4;
            const auto index = indices.at(pixel);
            if (opaque.at(pixel) == 0 || index >= colors.size()) {
                rgba[at] = 255;
                rgba[at + 2] = 255;
            } else {
                rgba[at] = colors[index].Red;
                rgba[at + 1] = colors[index].Green;
                rgba[at + 2] = colors[index].Blue;
            }
            rgba[at + 3] = 255;
        }
        auto result = StoreRawBmpBytes(BitmapCodec::Write(width, height, rgba), 1, 1);
        stored_[key] = {file, result};
        return result;
    } catch (const std::exception&) {
        return Json();
    }
}

std::optional<Base::Bytes> PanelImages::ReadUiGraphicsBitmapById(std::uint16_t id) {
    EnsureUiGraphicsLoaded();
    if (uiGraphicsTable_) {
        if (const auto mapped = uiGraphicsTable_->find(id); mapped != uiGraphicsTable_->end()) {
            if (auto bytes = ReadUiGraphicsFile(mapped->second)) return bytes;
        }
    }
    if (const auto fallback = DefaultUiGraphicsPaths.find(id); fallback != DefaultUiGraphicsPaths.end()) {
        if (auto bytes = ReadUiGraphicsFile(fallback->second)) return bytes;
    }
    return std::nullopt;
}

std::optional<Base::Bytes> PanelImages::ReadUiGraphicsFile(const std::string& relativePath) {
    EnsureUiGraphicsLoaded();
    auto clean = relativePath;
    clean.erase(0, std::min(clean.size(), clean.find_first_not_of("/\\")));
    std::replace(clean.begin(), clean.end(), '\\', '/');
    if (uiGraphicsRoot_) {
        const auto direct = Base::Path::Combine(*uiGraphicsRoot_, clean);
        if (Base::FileExists(direct)) return Base::ReadAllBytes(direct);
    }
    if (uiGraphicsFar_) {
        if (const auto* entry = uiGraphicsFar_->Find(clean)) return uiGraphicsFar_->Read(*entry).ToArray();
    }
    return std::nullopt;
}

void PanelImages::EnsureUiGraphicsLoaded() {
    if (uiGraphicsInitialized_) return;
    uiGraphicsInitialized_ = true;

    std::vector<std::string> candidatePaths;
    for (const auto& [scan, folder] : registry_->Folders())
        if (!folder.empty()) candidatePaths.push_back(folder);
    for (const auto& [scan, archive] : registry_->Archives())
        if (!archive.empty()) candidatePaths.push_back(archive);
    if (candidatePaths.empty() && !registry_->Entries().empty()) {
        const auto& source = registry_->Entries()[0]->Source;
        candidatePaths.push_back(source.substr(0, source.find('#')));
    }

    for (const auto& start : candidatePaths) {
        std::optional<std::string> current = Base::GetFullPath(start);
        if (!Base::Directory::Exists(start)) current = Base::Path::GetDirectoryName(*current);
        while (current && !current->empty()) {
            const auto candidateUi = Base::Path::Combine(*current, "UIGraphics");
            if (Base::Directory::Exists(candidateUi)) {
                uiGraphicsRoot_ = candidateUi;
                const auto farPath = Base::Path::Combine(candidateUi, "UIGraphics.far");
                if (Base::FileExists(farPath)) {
                    try {
                        uiGraphicsFar_ = FarArchive::Open(farPath);
                    } catch (const std::exception&) {
                    }
                }
                break;
            }
            current = Base::Path::GetDirectoryName(*current);
        }
        if (uiGraphicsRoot_) break;
    }

    uiGraphicsTable_ = DefaultUiGraphicsPaths;
    if (!uiGraphicsFar_) return;

    // UIGraphics.far maps IDs to paths via Res_*.h (#define) paired with Res_*.RT (name=path).
    Base::Dictionary<std::string, std::uint16_t, Base::OrdinalIgnoreCaseHash, Base::OrdinalIgnoreCaseEqual> symbolIds;
    const auto lines = [&](const FarArchive::Entry& entry, const auto& handle) {
        const auto text = Base::Encoding::Latin1().GetString(uiGraphicsFar_->Read(entry).Span());
        for (const auto rawLine : Base::Split(text, '\n')) handle(std::string(Base::Trim(rawLine)));
    };
    for (const auto& entry : uiGraphicsFar_->Entries()) {
        if (!EndsWithIgnoreCase(entry.Name, ".h")) continue;
        lines(entry, [&](const std::string& line) {
            if (!line.starts_with("#define ")) return;
            std::vector<std::string> parts;
            for (std::size_t at = 0; at < line.size();) {
                const auto start = line.find_first_not_of(" \t", at);
                if (start == std::string::npos) break;
                const auto end = std::min(line.size(), line.find_first_of(" \t", start));
                parts.push_back(line.substr(start, end - start));
                at = end;
            }
            if (parts.size() >= 3) {
                if (const auto id = TryParseUshort(parts[2])) symbolIds.Set(parts[1], *id);
            }
        });
    }
    for (const auto& entry : uiGraphicsFar_->Entries()) {
        if (!EndsWithIgnoreCase(entry.Name, ".RT")) continue;
        lines(entry, [&](const std::string& line) {
            if (line.empty() || line.starts_with('#') || line.starts_with("//")) return;
            const auto eq = line.find('=');
            if (eq == std::string::npos || eq == 0) return;
            const std::string name(Base::Trim(line.substr(0, eq)));
            const std::string path(Base::Trim(line.substr(eq + 1)));
            if (const auto* id = symbolIds.Find(name); id != nullptr && !path.empty()) (*uiGraphicsTable_)[*id] = path;
        });
    }
}

Json PanelImages::StoreUiBitmapById(std::uint16_t id, int columns, int rows) {
    const auto cacheKey = "ui:" + std::to_string(id) + ":" + std::to_string(columns) + ":" + std::to_string(rows);
    if (const auto cached = storedCustom_.find(cacheKey); cached != storedCustom_.end()) return cached->second;
    Json result;
    if (const auto raw = ReadUiGraphicsBitmapById(id)) result = StoreRawBmpBytes(*raw, columns, rows);
    return storedCustom_[cacheKey] = result;
}

Json PanelImages::Store(const FilePointer& file, std::uint16_t id, int columns, int rows) {
    if (id == 0) return Json();
    const auto key = std::make_pair(file.get(), id);
    if (const auto cached = stored_.find(key); cached != stored_.end()) return cached->second.second;
    Json result;
    if (const auto data = ChunkBytes(file.get(), id)) result = StoreRawBmpBytes(*data, columns, rows);
    stored_[key] = {file, result};
    return result;
}

Json PanelImages::StoreRawBmpBytes(const Base::Bytes& data, int columns, int rows) {
    if (data.size() >= 54 && data.size() <= 4 * 1024 * 1024 && data[0] == 'B' && data[1] == 'M') {
        const int width = ReadInt32(data, 18);
        const int height = ReadInt32(data, 22);
        const int frames = columns != 0 ? columns : width >= 46 ? 2 : 1;
        if (width >= frames && width <= 512 && height != 0 && height >= -512 && height <= 512 && width % frames == 0 &&
            std::abs(height) % rows == 0) {
            auto name = "ui-" + Base::Sha256::ToHex(Base::Sha256::Hash(data)) + ".bmp";
            for (auto& c : name)
                if (c >= 'A' && c <= 'F') c = static_cast<char>(c + ('a' - 'A'));
            Base::CreateDirectory(directory_);
            const auto path = Base::Path::Combine(directory_, name);
            if (!Base::FileExists(path)) Base::WriteAllBytes(path, data);
            return Json::Object({{"file", name}, {"columns", frames}, {"rows", rows}});
        }
    }
    return Json();
}

}  // namespace SimsSimulation
