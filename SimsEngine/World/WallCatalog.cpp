#include "SimsEngine/World/WallCatalog.hpp"

#include <optional>

#include "Base/Number.hpp"
#include "Base/Path.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/StringTable.hpp"

namespace SimsEngine::World {

using Formats::IffFile;
using Formats::ResourceType;
using Formats::StringTable;

WallCatalog WallCatalog::Read(const IffFile& build, std::uint8_t language) {
    WallCatalog catalog;
    const auto* chunk = build.Find(ResourceType::Str, 0x81);
    if (!chunk) throw Base::InvalidDataException("Build.iff has no wall STR# 0x81");
    const auto strings = StringTable::Read(build, *chunk).ForLanguage(language);
    for (int index = 0; index < static_cast<int>(StyleOrder.size()) && index * 3 < static_cast<int>(strings.size());
         index++)
        catalog.prices_.Set(StyleOrder[index], Base::TryParseInt32(Base::Trim(strings[index * 3])).value_or(0));
    return catalog;
}

WallCatalog WallCatalog::Open(const std::string& game, std::uint8_t language) {
    for (const auto& folder :
         {Content::ObjectRegistry::Resolve(game, "GameData"), std::optional<std::string>(game)}) {
        if (!folder || !Base::Directory::Exists(*folder)) continue;
        for (const auto& path : Base::Directory::EnumerateFiles(*folder))
            if (Base::EqualsOrdinalIgnoreCase(Base::Path::GetFileName(path), "Build.iff"))
                return Read(IffFile::Open(path), language);
    }
    throw Base::FileNotFoundException("Build.iff was not found");
}

std::vector<int> WallCatalog::Styles() const {
    std::vector<int> keys;
    for (const auto& [style, price] : prices_) keys.push_back(style);
    return keys;
}

}  // namespace SimsEngine::World
