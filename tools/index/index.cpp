// sims_index <game> <out>: what the PS2 disc carries beside the game's files (no C# counterpart):
// <archive>.idx for every object archive (ObjectRegistry), animations.idx (AvatarAnimations) and CatalogPictures.bin
// (CatalogPictures) and ArtPictures.bin (ArtPictures), written below <out> at the places they take below <game>. <game> must hold exactly the files the disc will: ps2/make_iso.py arranges that.
#include <cstdio>
#include <exception>
#include <string_view>

#include "Base/File.hpp"
#include "Base/Path.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsSimulation/ArtPictures.hpp"
#include "SimsSimulation/AvatarAnimations.hpp"
#include "SimsSimulation/CatalogPictures.hpp"
#include "tools/index/art.hpp"
#include "tools/index/gsi.hpp"
#include "tools/index/pictures.hpp"

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--gsi") return ConvertPictures();
    if (argc != 3) {
        std::fprintf(stderr, "usage: %s <game> <out>\n", argv[0]);
        return 2;
    }
    try {
        const std::string game = Base::GetFullPath(argv[1]), out = argv[2];
        const auto registry = SimsEngine::Content::ObjectRegistry::Scan(game);
        const auto write = [&](const std::string& name, const Base::Bytes& bytes) {
            const auto path = Base::Path::Combine(out, name);
            Base::CreateDirectory(*Base::Path::GetDirectoryName(path));
            Base::WriteAllBytes(path, bytes);
            std::printf("%s: %zu KB\n", name.c_str(), bytes.size() / 1024);
        };
        for (const auto& archive : registry->ArchivesRead()) {
            if (!archive.starts_with(game + "/")) continue;
            write(archive.substr(game.size() + 1) + ".idx", SimsEngine::Content::ObjectRegistry::ArchiveIndex(archive));
        }
        write(SimsSimulation::AvatarAnimations::IndexName, SimsSimulation::AvatarAnimations::Index(game, registry.get()));
        WriteCatalogPictures(*registry, game, Base::Path::Combine(out, "session"),
                             Base::Path::Combine(out, std::string(SimsSimulation::CatalogPictures::FileName)));
        WriteArtPictures(game, Base::Path::Combine(out, std::string(SimsSimulation::ArtPictures::FileName)));
    } catch (const std::exception& error) {
        std::fprintf(stderr, "sims_index: %s\n", error.what());
        return 1;
    }
    return 0;
}
