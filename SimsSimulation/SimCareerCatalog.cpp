#include "SimsSimulation/SimCareerCatalog.hpp"

#include <memory>
#include <vector>

#include "Base/File.hpp"
#include "Base/Path.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/FarArchive.hpp"
#include "SimsEngine/Formats/IffFile.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Formats;

namespace {

std::optional<std::string> FindIgnoringCase(const std::vector<std::string>& files, const std::string& name) {
    for (const auto& file : files)
        if (Base::EqualsOrdinalIgnoreCase(Base::Path::GetFileName(file), name)) return file;
    return std::nullopt;
}

}  // namespace

std::optional<CareerCatalog> SimCareerCatalog::Load(const std::string& gameRoot) {
    auto catalog = LoadMaxis(gameRoot);
    if (!catalog) return std::nullopt;
    for (const auto& name : SimsEngine::Content::ObjectRegistry::FanExpansionFolders(gameRoot)) {
        const std::string folder = Base::Path::Combine(gameRoot, name);
        std::optional<std::string> extra;
        if (Base::Directory::Exists(folder)) extra = FindIgnoringCase(Base::Directory::EnumerateFiles(folder), "SeasonsCareers.iff");
        if (extra)
            catalog = catalog->WithExtraCareers(
                std::make_shared<const IffFile>(Base::ReadAllBytes(*extra), *extra));
    }
    return catalog;
}

std::optional<CareerCatalog> SimCareerCatalog::LoadMaxis(const std::string& gameRoot) {
    const std::vector<std::string> candidates = {
        Base::Path::Combine(Base::Path::Combine(gameRoot, "ExpansionShared"), "ExpansionShared.far"),
        Base::Path::Combine(Base::Path::Combine(Base::Path::Combine(gameRoot, "GameData"), "ExpansionShared"),
                            "ExpansionShared.far"),
        Base::Path::Combine(gameRoot, "ExpansionShared.far"),
    };
    std::vector<std::string> seen;
    for (const auto& path : candidates) {
        bool duplicate = false;
        for (const auto& previous : seen) duplicate = duplicate || Base::EqualsOrdinalIgnoreCase(previous, path);
        if (duplicate) continue;  // Distinct(OrdinalIgnoreCase)
        seen.push_back(path);
        if (!Base::FileExists(path)) continue;
        const auto loose = FindIgnoringCase(Base::Directory::EnumerateFiles(*Base::Path::GetDirectoryName(path)), "work.iff");
        if (loose)
            return CareerCatalog::Read(std::make_shared<const IffFile>(Base::ReadAllBytes(*loose), *loose));
        const auto archive = FarArchive::Open(path);
        const auto* entry = archive->Find("work.iff");
        if (!entry) continue;
        return CareerCatalog::Read(std::make_shared<const IffFile>(archive->ReadIff(*entry, path + "::" + std::string(entry->Name))));
    }
    return std::nullopt;
}

}  // namespace SimsSimulation
