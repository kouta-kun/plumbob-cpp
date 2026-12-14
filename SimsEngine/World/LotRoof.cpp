#include "SimsEngine/World/LotRoof.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>

#include "Base/BinaryPrimitives.hpp"
#include "Base/Exceptions.hpp"
#include "Base/Path.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/House.hpp"
#include "SimsEngine/World/RoofMath.hpp"

namespace SimsEngine::World {

using Formats::House;
using Formats::IffChunk;
using Formats::IffFile;
using Formats::ResourceType;

const IffChunk* LotRoof::HouseChunk(const IffFile& lot) {
    if (const auto* found = lot.Find(ResourceType::Parse("HOUS"), 0)) return found;
    for (const auto& item : lot.Chunks())
        if (item.Type == ResourceType::Parse("HOUS") && item.Id != 1) return &item;
    return nullptr;
}

LotRoof LotRoof::Read(const IffFile& lot) {
    const auto* chunk = HouseChunk(lot);
    if (chunk == nullptr) return LotRoof(DefaultPitch, "", false);
    const auto house = House::Read(lot, *chunk);
    if (const auto pitch = house.RoofPitch()) return LotRoof(*pitch, house.RoofName().value_or(""), true);
    return LotRoof(DefaultPitch, "", false);
}

bool LotRoof::SetPitch(float pitch) {
    pitch = pitch > 0 ? RoofMath::Min(pitch, MaxPitch) : 0;
    if (present_ && std::abs(pitch - pitch_) <= Epsilon) return false;
    pitch_ = pitch;
    present_ = true;
    return true;
}

bool LotRoof::SetStyle(const std::string& style) {
    if (present_ && style == style_) return false;
    style_ = style;
    present_ = true;
    return true;
}

std::vector<std::string> LotRoof::Styles(const std::string& game) {
    const auto data = Content::ObjectRegistry::Resolve(game, "GameData");
    const auto roofs = data ? Content::ObjectRegistry::Resolve(*data, "Roofs") : std::nullopt;
    if (!roofs) return {};
    std::vector<std::string> names;
    for (const auto& path : Base::Directory::EnumerateFilesWithExtension(*roofs, ".bmp"))
        names.push_back(Base::Path::GetFileNameWithoutExtension(path));
    std::stable_sort(names.begin(), names.end(), Base::OrdinalIgnoreCaseLess{});
    return names;
}

std::optional<std::string> LotRoof::MaterialPath(const std::string& game, const std::string& style) {
    const auto data = Content::ObjectRegistry::Resolve(game, "GameData");
    const auto roofs = data ? Content::ObjectRegistry::Resolve(*data, "Roofs") : std::nullopt;
    if (!roofs) return std::nullopt;
    for (const auto& path : Base::Directory::EnumerateFilesWithExtension(*roofs, ".bmp"))
        if (Base::EqualsOrdinalIgnoreCase(Base::Path::GetFileNameWithoutExtension(path), style)) return path;
    return std::nullopt;
}

IffFile LotRoof::WriteTo(const IffFile& lot) const {
    const auto* chunk = HouseChunk(lot);
    if (chunk == nullptr) throw Base::InvalidDataException("The lot has no house record to hold the roof");
    const auto house = House::Read(lot, *chunk);
    const auto text = Base::Encoding::Latin1().GetBytes(style_);
    const auto source = chunk->Data();
    const auto bytes = source.Span();
    if (house.RoofOffset() < 0 || static_cast<std::size_t>(house.RoofOffset()) > bytes.size())
        throw Base::ArgumentOutOfRangeException("The roof offset is outside the house record");
    std::vector<std::uint8_t> data(bytes.begin(), bytes.begin() + house.RoofOffset());
    const auto append = [&data](std::uint8_t first, std::uint8_t second) {
        data.push_back(first);
        data.push_back(second);
    };
    const auto first = [&data] {
        if (data.empty()) throw Base::ArgumentOutOfRangeException("index");
        return data[0];
    };
    if (house.Version() <= 0x30) {
        if (house.Version() <= 8) append(0, 0);
        if (house.Version() < 0x1d) {
            if (first() != 0) append(0, 1);
            else append(1, 0);
        }
        if (house.Version() <= 0x29) append(0, 0);
        std::uint8_t v49[4];
        Base::BinaryPrimitives::WriteInt32LittleEndian(v49, 0x31);
        for (std::size_t i = 0; i < 4; i++) {
            if (4 + i >= data.size()) throw Base::ArgumentOutOfRangeException("index");
            data[4 + i] = v49[i];
        }
    }
    std::uint8_t pitchBytes[4];
    Base::BinaryPrimitives::WriteUInt32LittleEndian(pitchBytes, std::bit_cast<std::uint32_t>(pitch_));
    if (!data.empty() && data[0] != 0) std::reverse(std::begin(pitchBytes), std::end(pitchBytes));
    data.insert(data.end(), std::begin(pitchBytes), std::end(pitchBytes));
    data.insert(data.end(), text.begin(), text.end());
    data.push_back(0);
    if ((data.size() & 1) != 0) data.push_back(0);
    return lot.WithChunkDataResized(chunk->Type, chunk->Id, std::move(data));
}

}  // namespace SimsEngine::World
