#include "SimsSimulation/ServingEntry.hpp"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <optional>

#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/Path.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsSimulation/FrontendAudioServer.hpp"
#include "SimsSimulation/HouseholdAppearance.hpp"
#include "SimsSimulation/HouseholdAppearancePreview.hpp"
#include "SimsSimulation/NeighborhoodEdits.hpp"
#include "SimsSimulation/NeighborhoodExport.hpp"
#include "SimsSimulation/Neighborhoods.hpp"
#include "SimsSimulation/ProfileBootstrap.hpp"
#include "SimsSimulation/SimulationServer.hpp"

namespace SimsSimulation {

namespace {

namespace fs = std::filesystem;
using Base::Json;

std::optional<int> ParseInt(const std::string& text) {
    int value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc() || end != text.data() + text.size()) return std::nullopt;
    return value;
}

bool IsDirectory(const std::string& path) {
    std::error_code ignored;
    return fs::is_directory(path, ignored);
}

bool IsFile(const std::string& path) {
    std::error_code ignored;
    return fs::is_regular_file(path, ignored);
}

std::string Join(const std::string& a, const std::string& b) { return Base::Path::Combine(a, b); }

int Fail(const std::string& message) {
    std::cerr << message << '\n';
    return 1;
}

std::string ResolveInstallRoot(const std::string& game, const std::string& workspace) {
    const auto hasUserData = [](const std::string& root) { return IsDirectory(Join(root, "UserData")); };
    if (hasUserData(game)) return game;
    const auto gameData = Join(game, "GameData");
    std::error_code error;
    if (IsDirectory(gameData) && fs::is_symlink(gameData, error)) {
        const auto target = fs::canonical(gameData, error);
        if (!error) {
            const auto parent = target.parent_path().string();
            if (hasUserData(parent)) return parent;
        }
    }
    if (const auto saved = SimulationServer::TryReadSavedInstallRoot(workspace); saved && hasUserData(*saved))
        return Base::GetFullPath(*saved);
    if (const char* env = std::getenv("SIMS_GAME_DIR"); env != nullptr && *env != '\0' && hasUserData(env))
        return Base::GetFullPath(env);
    for (const auto& candidate : {Join(Join(workspace, "runtime"), "game"), Join(workspace, "The Sims 1")})
        if (hasUserData(candidate)) return Base::GetFullPath(candidate);
    return game;
}

Json Choices(const std::vector<AppearanceChoice>& choices) {
    auto list = Json::Array();
    for (const auto& choice : choices)
        list.Add(Json::Object({{"Id", choice.Id},
                               {"Texture", choice.Texture},
                               {"BodyType", choice.BodyType},
                               {"Replacement", choice.Replacement}}));
    return list;
}

}  // namespace

int ServingEntry::Run(const std::vector<std::string>& args) {
    const auto count = args.size();
    const auto indexOf = [&](const char* flag) -> std::optional<std::size_t> {
        const auto found = std::find(args.begin(), args.end(), flag);
        if (found == args.end()) return std::nullopt;
        return static_cast<std::size_t>(found - args.begin());
    };
    const auto isFlag = [](const std::string& arg) { return arg.starts_with("--"); };

    if (count > 0 && args[0] == "--import-original-user-data") {
        if (count != 5 && (count != 7 || args[5] != "--data-root"))
            return Fail("Usage: SimsSimulation --import-original-user-data GAME WORKSPACE SOURCE_DIRECTORY PROFILE_ID [--data-root DIRECTORY]");
        try {
            const auto importDataRoot = Base::GetFullPath(count == 7 ? args[6] : args[2]);
            std::cout << ProfileBootstrap::ImportOriginalUserData(args[1], importDataRoot, args[3], args[4]).ToString()
                      << '\n';
            return 0;
        } catch (const std::exception& error) {
            return Fail(error.what());
        }
    }

    constexpr const char* knownFlags[] = {"--serve",     "--export-neighborhood", "--serve-audio", "--appearance-catalog",
                                          "--appearance-preview", "--batch-run",   "--install-root",  "--data-root",
                                          "--profile-id", "--language",            "--neighborhood",  "--edit",
                                          "--web-scenes"};
    for (const auto& arg : args)
        if (isFlag(arg) && std::none_of(std::begin(knownFlags), std::end(knownFlags),
                                        [&](const char* flag) { return arg == flag; }))
            return Fail("Unknown option: " + arg);

    auto batchTicks = 0;
    if (const auto option = indexOf("--batch-run")) {
        const auto parsed = *option + 1 < count ? ParseInt(args[*option + 1]) : std::nullopt;
        if (!parsed || *parsed <= 0) return Fail("--batch-run requires a positive integer tick count");
        batchTicks = *parsed;
    }

    if (batchTicks == 0) {
        const auto valid = count >= 3 && (args[2] == "--serve" || args[2] == "--export-neighborhood" ||
                                          args[2] == "--serve-audio" || args[2] == "--appearance-catalog" ||
                                          args[2] == "--appearance-preview");
        if (!valid || (args[2] == "--serve" && (count < 4 || isFlag(args[3]) || ParseInt(args[3]))) ||
            ((args[2] == "--export-neighborhood" || args[2] == "--serve-audio") && count < 4))
            return Fail("Usage: SimsSimulation GAME WORKSPACE --serve SESSION_DIRECTORY [HOUSE]");
    }

    const auto installRootOption = indexOf("--install-root");
    if (installRootOption && (*installRootOption + 1 >= count || isFlag(args[*installRootOption + 1])))
        return Fail("--install-root requires an installed game directory");

    std::string game;
    std::string workspace;
    if (count >= 2 && !isFlag(args[0]) && !isFlag(args[1])) {
        game = Base::GetFullPath(args[0]);
        workspace = Base::GetFullPath(args[1]);
    } else {
        const auto defaultGame = Base::GetFullPath(
            IsDirectory("The Sims 1") ? "The Sims 1" : (IsDirectory("runtime/game") ? "runtime/game" : "."));
        game = installRootOption ? Base::GetFullPath(args[*installRootOption + 1]) : defaultGame;
        workspace = Base::GetFullPath(IsDirectory("runtime/game") ? "runtime/game" : ".");
    }

    const auto session =
        batchTicks > 0 ? Join(fs::temp_directory_path().string(), "sims-batch-" + Base::NewGuidN())
                       : (count > 3 && !isFlag(args[3]) ? Base::GetFullPath(args[3]) : Join(workspace, "batch-session"));
    std::int16_t house = 5;
    if (count > 4) {
        const auto parsed = ParseInt(args[4]);
        if (parsed && *parsed >= 0 && *parsed <= INT16_MAX) house = static_cast<std::int16_t>(*parsed);
    }
    const auto dataRootOption = indexOf("--data-root");
    if (dataRootOption && (*dataRootOption + 1 >= count || isFlag(args[*dataRootOption + 1])))
        return Fail("--data-root requires a directory path");
    const auto dataRoot = dataRootOption ? Base::GetFullPath(args[*dataRootOption + 1]) : workspace;
    const auto installRoot = installRootOption ? Base::GetFullPath(args[*installRootOption + 1])
                                               : ResolveInstallRoot(game, workspace);
    const auto profileOption = indexOf("--profile-id");
    const auto profileId = profileOption && *profileOption + 1 < count ? args[*profileOption + 1] : "player";
    try {
        ProfileBootstrap::ValidateProfileId(profileId);
    } catch (const Base::ArgumentException& error) {
        return Fail(error.what());
    }

    std::uint8_t languageCode = 1;
    if (const auto option = indexOf("--language")) {
        const auto parsed = *option + 1 < count ? ParseInt(args[*option + 1]) : std::nullopt;
        if (!parsed || *parsed < 1 || *parsed > 20)
            return Fail("--language must be a Sims language code from 1 through 20");
        languageCode = static_cast<std::uint8_t>(*parsed);
    }

    if (const auto option = indexOf("--neighborhood")) {
        const auto parsed = *option + 1 < count ? ParseInt(args[*option + 1]) : std::nullopt;
        if (!parsed || *parsed < 1 || *parsed > Neighborhoods::Maximum)
            return Fail("--neighborhood must be a neighborhood number from 1 through 99");
        Neighborhoods::SetCurrent(*parsed);
    }

    const auto profile = Join(Join(Join(dataRoot, "runtime"), "profiles"), profileId);
    try {
        ProfileBootstrap::EnsureNeighborhoodImported(installRoot, profile, Neighborhoods::Current());
    } catch (const std::exception& error) {
        return Fail(error.what());
    }
    const auto userData = Neighborhoods::UserData(profile);
    if (!IsFile(Join(userData, "Neighborhood.iff")))
        return Fail("Neighborhood " + std::to_string(Neighborhoods::Current()) + " is not installed in this profile");

    if (count > 2 && args[2] == "--export-neighborhood") {
        const auto exportSession = Base::GetFullPath(args[3]);
        auto mode = 1;
        if (count > 4 && !isFlag(args[4])) {
            const auto parsed = ParseInt(args[4]);
            if (!parsed) return Fail("The neighborhood mode must be a number");
            mode = *parsed;
        }
        const auto editOption = indexOf("--edit");
        if (editOption && *editOption + 1 < count)
            NeighborhoodEdits::Apply(args[*editOption + 1], installRoot, profile, languageCode, mode);
        NeighborhoodExport::Export(exportSession, mode, profile, languageCode, game,
                                   indexOf("--web-scenes").has_value());
        return 0;
    }

    if (count > 2 && args[2] == "--serve-audio") {
        const auto audioSession = Base::GetFullPath(args[3]);
        FrontendAudioServer(std::cout, audioSession, profile, installRoot, languageCode).Run();
        return 0;
    }

    if (count > 2 && args[2] == "--appearance-catalog") {
        if (count < 6) return Fail("Usage: SimsSimulation GAME WORKSPACE --appearance-catalog GENDER AGE SKIN");
        const auto registry = SimsEngine::Content::ObjectRegistry::Scan(installRoot, Join(userData, "Characters"));
        const auto catalog = HouseholdAppearance::Catalog(installRoot, registry.get(), args[3], args[4], args[5]);
        std::cout << Json::Object({{"Gender", catalog.Gender},
                                   {"Age", catalog.Age},
                                   {"Skin", catalog.Skin},
                                   {"Heads", Choices(catalog.Heads)},
                                   {"Bodies", Choices(catalog.Bodies)}})
                         .ToString()
                  << '\n';
        return 0;
    }

    if (count > 2 && args[2] == "--appearance-preview") {
        if (count < 9)
            return Fail("Usage: SimsSimulation GAME WORKSPACE --appearance-preview SESSION GENDER AGE SKIN HEAD BODY");
        const auto registry = SimsEngine::Content::ObjectRegistry::Scan(installRoot, Join(userData, "Characters"));
        const auto previewSession = Base::GetFullPath(args[3]);
        std::cout << HouseholdAppearancePreview::Export(previewSession, installRoot, registry.get(), args[4], args[5],
                                                        args[6], args[7], args[8])
                         .ToString()
                  << '\n';
        return 0;
    }

    if (batchTicks > 0) {
        const auto removeSession = [&] {
            std::error_code ignored;
            fs::remove_all(session, ignored);
        };
        try {
            std::ostream discard(nullptr);
            const auto server =
                SimulationServer::Load(installRoot, session, profile, house, discard, languageCode);
            const auto completed = server->BatchRun(batchTicks);
            std::cerr << "Headless batch run completed " << completed << '/' << batchTicks << " ticks.\n";
        } catch (...) {
            removeSession();
            throw;
        }
        removeSession();
        return 0;
    }

    const auto server = SimulationServer::Load(game, session, profile, house, std::cout, languageCode);
    server->Run();
    return 0;
}

}  // namespace SimsSimulation
