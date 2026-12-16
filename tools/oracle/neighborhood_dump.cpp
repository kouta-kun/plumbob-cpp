// The C++ half of NeighborhoodDump.cs.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "Base/Base64.hpp"
#include "Base/File.hpp"
#include "Base/Sha1.hpp"
#include "SimsEngine/Formats/Family.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/Neighbors.hpp"
#include "SimsSimulation/NeighborhoodEdits.hpp"
#include "SimsSimulation/NeighborhoodExport.hpp"

using namespace SimsEngine::Formats;
using namespace SimsSimulation;
namespace fs = std::filesystem;

namespace {

std::string Hash(Base::ByteSpan bytes) {
    const auto digest = Base::Sha1::Hash(bytes);
    std::string text;
    for (const auto b : digest) {
        char hex[3];
        std::snprintf(hex, sizeof hex, "%02x", b);
        text += hex;
    }
    return text;
}

std::vector<std::string> AllFiles(const fs::path& root) {
    std::vector<std::string> files;
    for (const auto& entry : fs::recursive_directory_iterator(root))
        if (entry.is_regular_file()) files.push_back(entry.path().string());
    std::sort(files.begin(), files.end());
    return files;
}

void State(const fs::path& profile) {
    const auto user = profile / "UserData";
    for (const auto& path : AllFiles(user)) {
        const auto name = fs::relative(path, user).string();
        if (fs::last_write_time(path) < fs::file_time_type::clock::now() - std::chrono::hours(1) || name.starts_with("Strays_")) continue;
        if (!(name.ends_with(".iff") || name.ends_with(".IFF"))) {
            std::printf("file %s %s\n", name.c_str(), Hash(Base::ReadAllBytes(path)).c_str());
            continue;
        }
        const auto iff = IffFile::Open(path);
        const bool character = name.starts_with("Characters");
        for (const auto& chunk : iff.Chunks()) {
            const auto type = chunk.Type.ToString();
            if (type == "rsmp" || (character && type == "OBJD") || type == "Gtab") continue;
            if (name == "Neighborhood.iff" && type == "FAMI" && chunk.Id != 0) {
                const auto f = Family::Read(iff, chunk);
                std::printf("file %s FAMI %d house %d number %d budget %d value %d flags %d members %zu\n", name.c_str(), chunk.Id,
                            static_cast<int>(f.HouseNumber()), static_cast<int>(f.FamilyNumber()), static_cast<int>(f.Budget()),
                            static_cast<int>(f.Value()), static_cast<int>(f.Flags()), f.Members().size());
            } else if (name == "Neighborhood.iff" && type == "NBRS") {
                const auto neighbors = Neighbors::ReadRecoveringSupportedPrefix(iff, chunk);
                for (const auto& n : neighbors.Entries()) {
                    std::string data = n.PersonData ? "" : "-", rel;
                    if (n.PersonData)
                        for (std::size_t i = 0; i < n.PersonData->size(); i++) data += (i ? "," : "") + std::to_string((*n.PersonData)[i]);
                    for (const auto& [key, values] : n.Relationships) {
                        rel += (rel.empty() ? "" : ";") + std::to_string(key) + ":";
                        for (std::size_t i = 0; i < values.size(); i++) rel += (i ? "," : "") + std::to_string(values[i]);
                    }
                    std::printf("file %s NBRS %d %d %d %s %d %s rel %s\n", name.c_str(), n.Slot, static_cast<int>(n.NeighborId),
                                n.RecordVersion, n.Name.value_or("").c_str(), n.StoredFormat, data.c_str(), rel.c_str());
                }
            } else {
                const auto data = chunk.Data();
                std::printf("file %s %s %d %d %s %s\n", name.c_str(), type.c_str(), chunk.Id, chunk.Flags, chunk.Label.c_str(),
                            Hash(data.Span()).c_str());
            }
        }
    }
}

void Copy(const fs::path& from, const fs::path& to) {
    fs::create_directories(to);
    for (const auto& entry : fs::directory_iterator(from)) {
        const auto target = to / entry.path().filename();
        if (entry.is_directory()) {
            Copy(entry.path(), target);
        } else {
            fs::copy_file(entry.path(), target);
            fs::permissions(target, fs::perms::owner_write, fs::perm_options::add);
            fs::last_write_time(target, fs::file_time_type::clock::now() - std::chrono::hours(48));
        }
    }
}

std::string Replace(std::string text, const std::string& from, const std::string& to) {
    for (std::size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size())) text.replace(at, from.size(), to);
    return text;
}

}  // namespace

void DumpNeighborhood(const std::string& game, const std::string& workArgument) {
    const auto work = fs::absolute(workArgument).lexically_normal().string();
    const auto profile = fs::path(work) / "profile";
    const auto session = fs::path(work) / "session";
    Copy(fs::path(game) / "UserData", profile / "UserData");
    const auto import = profile / "UserData" / "Import";
    fs::create_directories(import);
    const auto templates = fs::path(game) / "TemplateFamilyUnleashed";
    const auto place = [&](const char* from, const char* to) {
        fs::copy_file(templates / from, import / to);
        fs::permissions(import / to, fs::perms::owner_write, fs::perm_options::add);
        fs::last_write_time(import / to, fs::last_write_time(templates / from));
    };
    place("Hick_10.FAM", "Tutorial.FAM");
    for (const auto* name : {"Burb_11.FAM", "Charming_13.FAM", "Goth Sr_12.FAM", "Kat_6.FAM"}) place(name, name);

    const auto exportMode = [&](int mode, bool render) {
        const char* flag = render ? "True" : "False";
        try {
            NeighborhoodExport::Export(session.string(), mode, profile.string(), 1, game, render);
            std::printf("export %d %s\n", mode, flag);
            const auto bytes = Base::ReadAllBytes((session / "neighborhood.json").string());
            std::printf("%s\n", Replace(std::string(bytes.begin(), bytes.end()), work, "$W").c_str());
            for (const auto& file : AllFiles(session / "neighborhood")) {
                const auto name = fs::relative(file, session).string();
                if (name.find("web-scenes") != std::string::npos && name.ends_with(".json")) std::printf("art %s\n", name.c_str());
                else std::printf("art %s %s\n", name.c_str(), Hash(Base::ReadAllBytes(file)).c_str());
            }
            fs::remove_all(session / "neighborhood");
        } catch (const std::exception& error) {
            std::printf("export %d error %s\n", mode, Replace(error.what(), work, "$W").c_str());
        }
    };

    for (const int mode : {1, 2, 3, 4, 5, 7}) exportMode(mode, false);
    State(profile);
    exportMode(1, true);

    const auto encode = [](const std::string& text) {
        return Base::ToBase64(Base::ByteSpan(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
    };
    const auto description = encode("New name") + ":" + encode("New \"text\"\nhere");
    const std::vector<std::string> edits = {
        "nonsense",    "rezone:1:5",  "rezone:1:1", "evict:28",    "evict:1",     "evict:2",    "evict:2",   "bulldoze:3",
        "bulldoze:2",  "rezone:2:1",  "rezone:2:0", "description:2:" + description, "movein:2:999", "movein:2:2", "movein:1:1",
        "import:99",   "import:0",    "import:0",   "delete:999",  "delete:1",    "delete:3",   "delete:4",  "bulldoze:90",
        "movein:90:4", "bulldoze:21", "bulldoze:4", "movein:4:5"};
    for (const auto& edit : edits) {
        try {
            const auto result = NeighborhoodEdits::Apply(edit, game, profile.string());
            std::printf("edit %s %s\n", edit.c_str(), result.ToString().c_str());
        } catch (const std::exception& error) {
            std::printf("edit %s error %s\n", edit.c_str(), Replace(error.what(), work, "$W").c_str());
        }
        State(profile);
    }
    exportMode(1, false);
    for (int house = 1; house < 100; house++)
        std::printf("bulldozed %d %s\n", house,
                    NeighborhoodEdits::IsBulldozed((profile / "UserData").string(), house, game) ? "True" : "False");
}
