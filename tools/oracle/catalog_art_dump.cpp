// The C++ half of CatalogArtDump.cs.
#include <cstdio>
#include <filesystem>
#include <string>

#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsSimulation/BitmapCodec.hpp"
#include "SimsSimulation/ObjectCatalog.hpp"

using namespace SimsEngine;
using SimsSimulation::ObjectCatalog;

namespace {
std::uint64_t Bytes(std::uint64_t hash, const Base::Bytes& data) {
    for (const auto b : data) hash = (hash ^ b) * 1099511628211ULL;
    return (hash ^ data.size()) * 1099511628211ULL;
}
}  // namespace

void DumpCatalogArt(const std::string& game) {
    const auto userData = std::filesystem::path(game) / "UserData";
    auto registry = Content::ObjectRegistry::Scan(game, (userData / "Characters").string());
    for (const auto& entryPtr : registry->Entries()) {
        const auto& entry = *entryPtr;
        std::printf("%d %08x", entry.Index, entry.Guid());
        try {
            constexpr std::uint64_t Basis = 14695981039346656037ULL;
            const auto icon = ObjectCatalog::RenderedIcon(entry);
            if (icon) std::printf(" icon %016llx", static_cast<unsigned long long>(Bytes(Basis, *icon)));
            else std::printf(" icon -");
            if (icon) {
                const auto decoded = SimsSimulation::BitmapCodec::Read(*icon);
                for (const int size : {16, 32, 7})
                    std::printf(" fit%d %016llx", size,
                                static_cast<unsigned long long>(Bytes(Basis, std::get<2>(ObjectCatalog::FitSpeechImage(decoded.Width, decoded.Height, decoded.Rgba, size)))));
            }
            const auto dialog = ObjectCatalog::RenderedDialogPreview(entry);
            if (dialog) std::printf(" dialog %016llx", static_cast<unsigned long long>(Bytes(Basis, *dialog)));
            else std::printf(" dialog -");
            const auto speech = ObjectCatalog::GenerateProductSpeechIcon(entry, 16);
            if (speech) std::printf(" speech %016llx", static_cast<unsigned long long>(Bytes(Basis, std::get<2>(*speech))));
            else std::printf(" speech -");
            const auto wall = ObjectCatalog::RenderWallObject(entry);
            if (wall) std::printf(" wall %dx%d %016llx", std::get<0>(*wall), std::get<1>(*wall), static_cast<unsigned long long>(Bytes(Basis, std::get<2>(*wall))));
            else std::printf(" wall -");
        } catch (const std::exception&) {
            std::printf(" error x");
        }
        std::printf("\n");
    }
}
