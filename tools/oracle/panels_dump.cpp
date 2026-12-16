// The C++ half of PanelsDump.cs.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include "Base/File.hpp"
#include "Base/Path.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Simulation/SavedLotObjectLoader.hpp"
#include "SimsSimulation/PanelImages.hpp"

using namespace SimsEngine;
using namespace SimsEngine::Simulation;
using namespace SimsSimulation;

void DumpPanels(const std::string& game, const std::string& work) {
    auto library = Content::GlobalLibrary::Open(game);
    const auto userData = std::filesystem::path(game) / "UserData";
    auto registry = Content::ObjectRegistry::Scan(game, (userData / "Characters").string());
    const auto neighborhood = Formats::IffFile::Open((userData / "Neighborhood.iff").string());
    PanelImages images(work, registry);

    const auto Spec = [](const std::string& source) {
        // DialogPrimitive's empty IFF header: a chunkless file that only carries the source.
        Base::Bytes header(64, 0);
        const std::string_view magic = "IFF FILE 2.5:TYPE FOLLOWED BY SIZE\0 JAMIE DOORNBOS & MAXIS 1";
        std::copy(magic.begin(), magic.end(), header.begin());
        return std::make_shared<const Formats::IffFile>(Base::ReadOnlyMemory(std::move(header)), source);
    };
    const auto Image = [&](XObject* icon, std::shared_ptr<const Formats::IffFile> file, std::uint16_t id = 0) {
        SimulationDialogRecord record("t", nullptr, icon, 6, "", "", std::nullopt, std::nullopt, std::nullopt);
        record.ImageFile = std::move(file);
        record.ImageBitmapId = id;
        try {
            return images.DialogImage(record).ToString();
        } catch (const std::exception&) {
            return std::string("error");
        }
    };

    std::set<std::uint32_t> seen;
    for (const auto& entry : registry->Entries()) {
        const auto g = entry->Guid();
        if (!seen.insert(g).second) continue;
        // One at a time: the pictures share a cache, so the order of the calls matters.
        const auto portrait = images.Portrait(g).ToString();
        const auto neighbor = images.NeighborPortrait(g).ToString();
        const auto icon = images.ItemIcon(g).ToString();
        std::printf("%08X p %s n %s i %s %s|%zu\n", g, portrait.c_str(), neighbor.c_str(), icon.c_str(), images.ItemName(g, 1).c_str(),
                    Base::Utf16Length(images.ItemDescription(g, 1)));
        std::printf("%08X thumb %s\n", g, Image(nullptr, Spec("dialog-spec:guid " + std::to_string(static_cast<std::int32_t>(g)))).c_str());
    }
    const auto unknownName = images.ItemName(0xFFFFFFF1u, 1);
    std::printf("unknown %s %s\n", unknownName.c_str(), images.Portrait(0xFFFFFFF1u).ToString().c_str());

    for (const std::string spec : {"gz 4500", "GZ 0x1194", "gzi 9005", "gzi 107", "gzi 70000", "guid 0", "guid nothing", "job 1", "job 11",
                                   "job 40", "job 0", "rel 0", "other 3", ""})
        std::printf("spec %s %s\n", spec.c_str(), Image(nullptr, Spec("dialog-spec:" + spec)).c_str());
    int people = 0;
    for (const auto& person : registry->Entries()) {
        if (person->Scan != Content::ObjectScan::People) continue;
        if (people++ == 12) break;
        const auto name = Base::Path::GetFileNameWithoutExtension(person->Source.substr(0, person->Source.find('#')));
        char guid[9];
        std::snprintf(guid, sizeof guid, "%08X", person->Guid());
        std::printf("neighbor %s %s\n", guid, Image(nullptr, Spec(std::string("dialog-neighbor:") + guid + ":" + name)).c_str());
        std::printf("neighbor-name %s\n", Image(nullptr, Spec("dialog-neighbor:00000000:" + Base::ToUpperInvariant(name))).c_str());
        std::printf("rel %s\n", Image(nullptr, Spec(std::string("dialog-spec:rel 0x") + guid)).c_str());
    }

    std::set<const Formats::IffFile*> files;
    for (const auto& entry : registry->Entries()) {
        if (!files.insert(entry->File.get()).second) continue;
        for (const auto type : {Formats::ResourceType::Spr2, Formats::ResourceType::Spr1, Formats::ResourceType::Parse("BMP_")}) {
            int taken = 0;
            for (const auto* chunk : entry->File->OfType(type)) {
                if (taken++ == 2) break;
                std::printf("art %s %u %s\n", type.ToString().c_str(), static_cast<unsigned>(chunk->Id),
                            Image(nullptr, entry->File, chunk->Id).c_str());
            }
        }
        if (files.size() == 400) break;
    }

    std::vector<std::string> houses;
    for (const auto& entry : std::filesystem::directory_iterator(userData / "Houses")) {
        const auto name = entry.path().filename().string();
        if (name.starts_with("House") && name.ends_with(".iff")) houses.push_back(entry.path().string());
    }
    std::sort(houses.begin(), houses.end());
    for (const auto& path : houses) {
        const auto name = std::filesystem::path(path).filename().string();
        std::shared_ptr<SimulationWorld> world;
        try {
            world = SavedLotObjectLoader::Load(Formats::IffFile::Open(path), registry, *library, 1, &neighborhood);
        } catch (const std::exception&) {
            std::printf("%s load-error\n", name.c_str());
            continue;
        }
        std::printf("%s tutorial %s\n", name.c_str(), images.TutorialIcon(*world).ToString().c_str());
        for (auto* item : world->WalkOrder) {
            const auto icon = images.Icon(*world, item).ToString();
            const auto dialog = Image(item, nullptr);
            const auto rel = Image(item, Spec("dialog-spec:rel 0"));
            std::printf("%s %d icon %s dialog %s rel %s\n", name.c_str(), static_cast<int>(item->Id), icon.c_str(), dialog.c_str(), rel.c_str());
            if (auto* person = dynamic_cast<XPerson*>(item))
                std::printf("%s %d portrait %s\n", name.c_str(), static_cast<int>(item->Id), images.Portrait(*world, person).ToString().c_str());
        }
    }

    std::vector<std::string> written;
    for (const auto& entry : std::filesystem::directory_iterator(work)) written.push_back(entry.path().string());
    std::sort(written.begin(), written.end());
    for (const auto& path : written) {
        const auto data = Base::ReadAllBytes(path);
        std::uint64_t hash = 14695981039346656037ULL;
        for (const auto b : data) hash = (hash ^ b) * 1099511628211ULL;
        std::printf("file %s %zu:%016llx\n", std::filesystem::path(path).filename().string().c_str(), data.size(),
                    static_cast<unsigned long long>(hash));
    }
}
