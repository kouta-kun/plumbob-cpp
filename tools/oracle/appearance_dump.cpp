// The C++ half of AppearanceDump.cs.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Simulation/SavedLotObjectLoader.hpp"
#include "SimsSimulation/AvatarAnimations.hpp"
#include "SimsSimulation/FloorArtworkChecks.hpp"
#include "SimsSimulation/HouseholdAppearance.hpp"
#include "SimsSimulation/HouseholdAppearancePreview.hpp"
#include "SimsSimulation/InMemorySessionAssets.hpp"
#include "SimsSimulation/SimAppearanceTransitionService.hpp"
#include "SimsSimulation/SimOutfits.hpp"

using namespace SimsEngine;
using namespace SimsEngine::Simulation;
using namespace SimsSimulation;

namespace {

std::string Hash(const std::vector<std::uint8_t>& data) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const auto b : data) hash = (hash ^ b) * 1099511628211ULL;
    char text[40];
    std::snprintf(text, sizeof text, "%zu:%016llx", data.size(), static_cast<unsigned long long>(hash));
    return text;
}

std::string Try(const std::function<std::string()>& action) {
    try {
        return action();
    } catch (const Base::ArgumentException&) {
        return "argument-error";
    } catch (const Base::InvalidDataException&) {
        return "data-error";
    } catch (const Base::InvalidOperationException&) {
        return "operation-error";
    }
}

std::string Join(const std::vector<std::pair<std::string, std::string>>& parts) {
    std::string text;
    for (const auto& [first, second] : parts) text += (text.empty() ? "" : ";") + first + "|" + second;
    return text;
}
std::string Parts(const std::optional<Formats::PersonCharacter>& character) {
    return character ? Join(character->Parts) + "+" + Join(character->ExtraParts) : "-";
}
const char* Bool(bool value) { return value ? "True" : "False"; }

}  // namespace

void DumpAppearance(const std::string& game, const std::string& work) {
    auto library = Content::GlobalLibrary::Open(game);
    const auto userData = std::filesystem::path(game) / "UserData";
    auto registry = Content::ObjectRegistry::Scan(game, (userData / "Characters").string());
    const auto neighborhood = Formats::IffFile::Open((userData / "Neighborhood.iff").string());
    const auto disk = (std::filesystem::path(work) / "disk").string();
    const auto memory = (std::filesystem::path(work) / "memory").string();
    InMemorySessionAssets::EnableRoot(memory);

    const auto preview = [](const std::string& session) {
        const auto path = session + "/cas-preview/preview.json";
        return Hash(InMemorySessionAssets::IsInMemoryPath(path) ? *InMemorySessionAssets::ReadAllBytes(path) : Base::ReadAllBytes(path));
    };

    for (const std::string gender : {"m", "f"})
        for (const std::string age : {"adult", "child"})
            for (const std::string skin : {"lgt", "med", "drk"}) {
                const auto key = gender + " " + age + " " + skin;
                AppearanceCatalog catalog;
                try {
                    catalog = HouseholdAppearance::Catalog(game, registry.get(), gender, age, skin);
                } catch (const Base::InvalidOperationException&) {
                    std::printf("%s no-catalog\n", key.c_str());
                    continue;
                }
                for (const auto& c : catalog.Heads)
                    std::printf("%s head %s %s %s %s\n", key.c_str(), c.Id.c_str(), c.Texture.c_str(), c.BodyType.c_str(), c.Replacement.c_str());
                for (const auto& c : catalog.Bodies)
                    std::printf("%s body %s %s %s %s\n", key.c_str(), c.Id.c_str(), c.Texture.c_str(), c.BodyType.c_str(), c.Replacement.c_str());

                const std::vector<std::optional<std::string>> heads = {std::nullopt, "", catalog.Heads.front().Id,
                                                                       Base::ToUpperInvariant(catalog.Heads.back().Id), "custom|tex", "plain"};
                const std::vector<std::optional<std::string>> bodies = {std::nullopt, " ", catalog.Bodies.front().Id, catalog.Bodies.back().Id,
                                                                        "b001mafat_x|y", "b002fafit.apr,BODY=z"};
                for (std::size_t i = 0; i < heads.size(); i++)
                    std::printf("%s strings%zu %s\n", key.c_str(), i,
                                Hash(HouseholdAppearance::BuildCharacterBodyStrings(nullptr, game, registry.get(), age == "child", gender == "f",
                                                                                    bodies[i], heads[i],
                                                                                    i % 2 == 0 ? skin : " " + Base::ToUpperInvariant(skin) + " "))
                                    .c_str());

                const std::pair<std::size_t, std::size_t> picks[] = {{0, 0},
                                                                     {catalog.Heads.size() / 2, catalog.Bodies.size() / 2},
                                                                     {catalog.Heads.size() - 1, catalog.Bodies.size() - 1}};
                for (const auto& [h, b] : picks)
                    for (const auto& session : {disk, memory})
                        for (const bool portrait : {false, true})
                            std::printf("%s preview %zu %zu %s %s\n", key.c_str(), h, b, Bool(portrait), Try([&] {
                                            HouseholdAppearancePreview::Export(session, game, registry.get(), gender, age, skin,
                                                                               catalog.Heads[h].Id, catalog.Bodies[b].Id, portrait);
                                            return preview(session);
                                        }).c_str());
            }

    std::printf("floors %s\n", FloorArtworkChecks::Run(game).ToString().c_str());

    SimOutfits outfits(game, registry, 1);
    std::vector<std::string> houses;
    for (const auto& entry : std::filesystem::directory_iterator(userData / "Houses")) {
        const auto name = entry.path().filename().string();
        if (name.size() > 9 && name.rfind("House", 0) == 0 && name.substr(name.size() - 4) == ".iff") houses.push_back(entry.path().string());
    }
    std::sort(houses.begin(), houses.end());
    std::vector<std::shared_ptr<const Formats::IffFile>> alive;
    std::vector<std::unique_ptr<SimulationWorld>> worlds;  // the geometry caches are keyed by person address
    for (const auto& path : houses) {
        const auto name = std::filesystem::path(path).filename().string();
        std::unique_ptr<SimulationWorld> loaded;
        try {
            auto lot = std::make_shared<Formats::IffFile>(Formats::IffFile::Open(path));
            alive.push_back(lot);
            loaded = SavedLotObjectLoader::Load(*lot, registry, *library, 1, &neighborhood);
            AvatarAnimations::Populate(*loaded, library->Global().get(), game, userData.string(), registry.get());
        } catch (const std::exception&) {
            std::printf("%s load-error\n", name.c_str());
            continue;
        }
        worlds.push_back(std::move(loaded));
        SimulationWorld& world = *worlds.back();
        const SimulationClockControl control{1, 1, 1};
        try {
            for (int t = 0; t < 30; t++) world.AdvanceSimulationTick(control, 0, world.Clock.Ticks);
        } catch (const std::exception&) {
            std::printf("%s tick-error\n", name.c_str());
        }
        const auto peopleOf = [&] {
            std::vector<XPerson*> people;
            for (auto* item : world.WalkOrder)
                if (auto* person = dynamic_cast<XPerson*>(item)) people.push_back(person);
            return people;
        };
        const auto people = peopleOf();

        for (XPerson* person : people) {
            const auto saved = person->Temporaries[0];
            for (int type = 0; type <= 8; type++) {
                person->Temporaries[0] = static_cast<std::int16_t>(type);
                const std::uint8_t kind = type == 8 ? 9 : 6;
                const SimulationDialogRecord dialog("t", person, nullptr, kind, "", "", std::nullopt, std::nullopt, std::nullopt);
                const auto line = Try([&] {
                    const auto context = outfits.Find(world, &dialog);
                    const auto choices = outfits.Choices(context);
                    auto text = std::string(Bool(context.Pet)) + " " + std::to_string(context.OutfitType) + " " + context.SimType + " " +
                                context.Skin + " " + std::to_string(choices.size()) + " " +
                                std::to_string(outfits.StartIndex(context, choices));
                    for (const auto& c : choices)
                        text += " " + c.Appearance + "/" + c.BodyTexture + "/" + c.HandTexture + "/" + std::to_string(c.Value);
                    if (!choices.empty())
                        for (const int index : {0, static_cast<int>(choices.size()) - 1})
                            text += " " + Try([&] {
                                outfits.Preview(disk, context, index);
                                return preview(disk);
                            });
                    text += " after " + std::to_string((*person)[PersonData::CurrentOutfit]) + " " + Parts(person->PresentationCharacter);
                    return text;
                });
                std::printf("%s p%d t%d %s\n", name.c_str(), person->Id, type, line.c_str());
            }
            person->Temporaries[0] = saved;
        }

        SimAppearanceTransitionService service(game, registry.get());
        std::map<std::int16_t, std::optional<std::string>> suits;
        for (XPerson* person : people) {
            auto suit = service.ResolveCategorySuit(person, 'f', 15);
            if (!suit) suit = service.ResolveCategorySuit(person, 's', 9);
            if (!suit && person->SavedCharacter && person->SavedCharacter->Parts.size() == 5)
                suit = person->SavedCharacter->Parts[0].first + "," + person->SavedCharacter->Parts[0].second + "X";
            suits[person->Id] = suit;
            std::printf("%s p%d suit %s\n", name.c_str(), person->Id, suit ? suit->c_str() : "");
        }
        std::map<std::int16_t, std::string> last;
        try {
            for (int t = 0; t < 600; t++) {
                if (t == 0 || t == 450)
                    for (XPerson* person : people) service.SetAppearanceOverride(person->Id, suits[person->Id], true);
                if (t == 200)
                    for (XPerson* person : people) service.SetAppearanceOverride(person->Id, std::nullopt, true);
                if (t == 350)
                    for (XPerson* person : people) service.SetAppearanceOverride(person->Id, suits[person->Id], false);
                if (t == 400)
                    for (XPerson* person : people) service.SetAppearanceOverride(person->Id, " ", false);
                if (t == 460) service.Reset(&world);
                world.AdvanceSimulationTick(control, 0, world.Clock.Ticks);
                service.Tick(world);
                for (XPerson* person : peopleOf()) {
                    const auto state = std::string(Bool(service.HasOverride(*person))) + " " + Parts(person->PresentationCharacter) + " " +
                                       (person->AnimationPlayback ? person->AnimationPlayback->Clip->Name : "") + " " +
                                       Bool(person->NativeOutfitTransitionActive);
                    const auto found = last.find(person->Id);
                    if (found == last.end() || found->second != state)
                        std::printf("%s p%d @%d %s\n", name.c_str(), person->Id, t, state.c_str());
                    last[person->Id] = state;
                }
            }
        } catch (const std::exception&) {
            std::printf("%s transition-tick-error\n", name.c_str());
        }
    }
    InMemorySessionAssets::DisableAndClearRoot(memory);
}
