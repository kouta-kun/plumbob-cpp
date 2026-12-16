// The C++ half of ProfilesDump.cs.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "SimsSimulation/ProfileBootstrap.hpp"

using namespace SimsSimulation;

void DumpProfiles(const std::string& game, const std::string& work) {
    const auto Bool = [](bool value) { return value ? "True" : "False"; };
    const auto tree = [](const char* label, const std::string& root) {
        std::printf("--- %s\n", label);
        std::vector<std::string> paths;
        for (const auto& entry : std::filesystem::recursive_directory_iterator(root)) paths.push_back(entry.path().string());
        std::sort(paths.begin(), paths.end());
        for (const auto& path : paths) {
            const auto relative = path.substr(root.size() + 1);
            if (std::filesystem::is_directory(path)) {
                std::printf("d %s\n", relative.c_str());
                continue;
            }
            const auto data = Base::ReadAllBytes(path);
            std::uint64_t hash = 14695981039346656037ULL;
            for (const auto b : data) hash = (hash ^ b) * 1099511628211ULL;
            std::printf("f %s %zu:%016llx\n", relative.c_str(), data.size(), static_cast<unsigned long long>(hash));
        }
    };
    const auto text = [](const std::string& path, const std::string& value) {
        Base::WriteAllBytes(path, Base::Bytes(value.begin(), value.end()));
    };

    const auto profile = work + "/profile";
    std::printf("neighborhood2 %s\n", Bool(ProfileBootstrap::EnsureNeighborhoodImported(game, profile, 2)));
    std::printf("import %s\n", Bool(ProfileBootstrap::EnsureImported(game, profile)));
    std::printf("again %s\n", Bool(ProfileBootstrap::EnsureImported(game, profile)));
    std::printf("missing %s\n", Bool(ProfileBootstrap::EnsureNeighborhoodImported(game, profile, 98)));
    tree("imported", profile);

    const auto fresh = work + "/fresh";
    ProfileBootstrap::CreateFreshProfile(game, fresh);
    tree("fresh", fresh);
    Base::CreateDirectory(fresh + "/Saves");
    for (const std::string name : {"slot.json", "neighborhood3-slot.json", "neighborhood12-slot.json"}) text(fresh + "/Saves/" + name, name);
    text(fresh + "/UserData/Town.json", "town");
    ProfileBootstrap::ResetNeighborhoodToFactory(game, fresh, 1);
    ProfileBootstrap::ResetNeighborhoodToFactory(game, fresh, 3);
    ProfileBootstrap::ResetNeighborhoodToFactory(game, fresh, 2, true);
    tree("reset", fresh);

    const auto clone = work + "/clone";
    ProfileBootstrap::CloneDirectoryContents(fresh, clone, [](const std::string& name) { return name != "Saves"; });
    tree("clone", clone);

    std::printf("%s\n", ProfileBootstrap::ImportOriginalUserData(game, work, profile, "copied").ToString().c_str());
    tree("original", work + "/runtime");
    for (const std::string id : {"copied", "../escape", "", "a b"}) {
        try {
            ProfileBootstrap::ImportOriginalUserData(game, work, profile, id);
            std::printf("%s imported\n", id.c_str());
        } catch (const Base::IOException&) {
            std::printf("%s io-error\n", id.c_str());
        } catch (const Base::ArgumentException&) {
            std::printf("%s argument-error\n", id.c_str());
        }
    }
    ProfileBootstrap::DeleteProfileDirectory(clone);
    std::printf("deleted %s\n", Bool(!std::filesystem::exists(clone)));
}
