// The C++ half of AvatarDump.cs.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Simulation/SavedLotObjectLoader.hpp"
#include "SimsSimulation/AvatarSceneGeometry.hpp"
#include "SimsSimulation/SimPortrait.hpp"

using namespace SimsEngine;
using namespace SimsEngine::Simulation;
using SimsSimulation::AvatarSceneGeometry;
using SimsSimulation::LotCamera;

namespace {

std::uint64_t Fnv(std::uint64_t hash, std::uint64_t value) {
    for (int i = 0; i < 8; i++) hash = (hash ^ ((value >> (8 * i)) & 0xFF)) * 1099511628211ULL;
    return hash;
}
std::uint64_t Fl(std::uint64_t hash, float value) { return Fnv(hash, std::bit_cast<std::uint32_t>(value)); }
std::uint64_t Str(std::uint64_t hash, const std::string& text) {
    for (const unsigned char b : text) hash = (hash ^ b) * 1099511628211ULL;
    return Fnv(hash, 0xFFFF);
}
std::uint64_t V(std::uint64_t hash, const std::optional<Base::Vector3>& v) {
    return v ? Fl(Fl(Fl(Fnv(hash, 1), v->X), v->Y), v->Z) : Fnv(hash, 0);
}
std::string Hex(std::uint64_t v) {
    char text[20];
    std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(v));
    return text;
}
std::string Pair(const std::pair<std::string, std::string>& p) { return p.first + "|" + p.second; }

}  // namespace

void DumpAvatar(const std::string& game) {
    auto library = Content::GlobalLibrary::Open(game);
    const auto userData = std::filesystem::path(game) / "UserData";
    auto registry = Content::ObjectRegistry::Scan(game, (userData / "Characters").string());
    const auto neighborhood = Formats::IffFile::Open((userData / "Neighborhood.iff").string());
    auto geometry = AvatarSceneGeometry::For(game, registry.get());
    std::vector<std::string> houses;
    for (const auto& entry : std::filesystem::directory_iterator(userData / "Houses")) {
        const auto name = entry.path().filename().string();
        if (name.size() > 9 && name.rfind("House", 0) == 0 && name.substr(name.size() - 4) == ".iff") houses.push_back(entry.path().string());
    }
    std::sort(houses.begin(), houses.end());
    const auto elevation = [](float x, float y) { return x * 2.f + y * 0.5f; };
    const int outfits[] = {0, 1, 2, 3, 4, 5, 6, 8, 12, 17, 18, 19, 27, 39, 43, 55, 56, 61};
    std::vector<std::shared_ptr<const Formats::IffFile>> alive;
    for (const auto& path : houses) {
        const auto name = std::filesystem::path(path).filename().string();
        std::unique_ptr<SimulationWorld> world;
        try {
            auto lot = std::make_shared<Formats::IffFile>(Formats::IffFile::Open(path));
            alive.push_back(lot);
            world = SavedLotObjectLoader::Load(*lot, registry, *library, 1, &neighborhood);
        } catch (const std::exception&) {
            std::printf("%s load-error\n", name.c_str());
            continue;
        }
        const SimulationClockControl control{1, 1, 1};
        try {
            for (int t = 0; t < 60; t++) world->AdvanceSimulationTick(control, 0, world->Clock.Ticks);
        } catch (const std::exception&) {
            std::printf("%s tick-error\n", name.c_str());
        }
        std::vector<XPerson*> people;
        for (auto* item : world->WalkOrder)
            if (auto* person = dynamic_cast<XPerson*>(item)) people.push_back(person);
        for (XPerson* person : people) {
            for (const int outfit : outfits) {
                const auto savedOutfit = (*person)[PersonData::CurrentOutfit];
                const auto savedGesture = (*person)[PersonData::HandGestureLeft];
                (*person)[PersonData::CurrentOutfit] = static_cast<std::int16_t>(outfit);
                if (outfit == 4) (*person)[PersonData::HandGestureLeft] = 1;
                std::string line = name + " p" + std::to_string(person->Id) + " o" + std::to_string(outfit) + " ";
                try {
                    const auto parts = geometry->ResolveEffectivePartsForTest(person);
                    line += Pair(parts.Body) + " " + Pair(parts.LeftHand) + " " + Pair(parts.RightHand) + " " + Pair(parts.Head) + " ";
                    const auto suit = geometry->ResolveSimCategorySuit(person, 'f', 15);
                    line += "suit " + (suit ? *suit : std::string()) + " ";
                    if (outfit == 0 || outfit == 5 || outfit == 39)
                        for (int orientation = 0; orientation < 4; orientation++) {
                            const LotCamera camera(orientation, 64, 64);
                            AvatarSceneGeometry::BuildOptions options;
                            options.HeadIndicatorKind = (orientation % 3) + 1;
                            options.SubTickAlpha = static_cast<float>(orientation) * 0.25f;
                            options.Updates = 1 + orientation;
                            const auto built = geometry->Build(person, 1, orientation, elevation, camera, options);
                            std::uint64_t hash = 14695981039346656037ULL;
                            for (const auto& part : built) {
                                hash = Str(Str(Str(hash, part.TextureHash), part.Encoding),
                                           std::to_string(part.Width) + "x" + std::to_string(part.Height) + (part.IgnoreRoomLighting ? "True" : "False"));
                                for (const auto& vertex : *part.Vertices)
                                    for (const float f : {vertex.X, vertex.Y, vertex.Z, vertex.U, vertex.V, vertex.Nx, vertex.Ny, vertex.Nz}) hash = Fl(hash, f);
                            }
                            line += "b" + std::to_string(orientation) + " " + std::to_string(built.size()) + " " + Hex(hash) + " ";
                        }
                    const auto heads = geometry->BuildHeadMeshes(person, 1, 0, elevation, LotCamera(0, 64, 64));
                    std::uint64_t headHash = 14695981039346656037ULL;
                    for (const auto& mesh : heads) {
                        for (const auto& p : mesh.Positions) headHash = V(headHash, p);
                        for (const auto& n : mesh.Normals) headHash = V(headHash, n);
                        for (const bool b : mesh.OnHead) headHash = Fnv(headHash, b ? 1ULL : 0ULL);
                        headHash = Fl(Fl(headHash, mesh.HeadHeight), mesh.HeadScale);
                        headHash = V(V(headHash, mesh.HeadPivot), mesh.HeadOrigin);
                    }
                    line += "heads " + std::to_string(heads.size()) + " " + Hex(headHash) + " ";
                    std::uint64_t st = 14695981039346656037ULL;
                    st = V(V(V(V(V(st, geometry->HeadPosition(person)), geometry->HeadAttachmentPosition(person)), geometry->HandPosition(person)),
                             geometry->LeftHandPosition(person)),
                           geometry->PelvisPosition(person));
                    st = V(V(st, geometry->HeadSeekRegistration(person)), geometry->HeadFakeRegistration(person));
                    if (const auto c = geometry->Censor(person)) st = Fl(Fl(Fl(Fl(Fl(st, c->X), c->Y), c->Width), c->Height), c->Depth);
                    const auto rd = geometry->RootDirection(person);
                    line += "state " + Hex(st) + " dir " + Hex(rd ? Fl(0, *rd) : 0);
                } catch (const std::exception& e) {
                    line += "error " + std::string(typeid(e).name());
                }
                std::printf("%s\n", line.c_str());
                (*person)[PersonData::CurrentOutfit] = savedOutfit;
                (*person)[PersonData::HandGestureLeft] = savedGesture;
            }
            try {
                const auto meshes = geometry->BuildHeadMeshes(person, 1, 0, elevation, LotCamera(0, 64, 64));
                const auto bytes = [](std::uint64_t hash, const Base::Bytes& data) {
                    for (const auto b : data) hash = (hash ^ b) * 1099511628211ULL;
                    return hash;
                };
                auto ph = bytes(14695981039346656037ULL, SimsSimulation::SimPortrait::FaceBitmap(meshes));
                const auto icon = SimsSimulation::SimPortrait::SpeechIcon(meshes, 24);
                ph = bytes(ph, std::get<2>(icon));
                ph = bytes(ph, SimsSimulation::SimPortrait::PieHeadPreview(meshes, 10, 5, 1));
                ph = bytes(ph, SimsSimulation::SimPortrait::PieHeadPreview(meshes, -20, 15, 2));
                const auto withPortraits = SimsSimulation::SimPortrait::WithPortraits(Formats::IffFile::Open(path), meshes);
                for (const std::uint16_t id : {2002, 2003, 2004, 2005, 2006}) {
                    const auto* chunk = withPortraits.Find(Formats::ResourceType::Parse("BMP_"), id);
                    ph = bytes(ph, chunk ? chunk->Data().ToArray() : Base::Bytes{});
                }
                std::printf("%s p%d portrait %dx%d %s\n", name.c_str(), person->Id, std::get<0>(icon), std::get<1>(icon), Hex(ph).c_str());
            } catch (const std::exception& e) {
                std::printf("%s p%d portrait error %s\n", name.c_str(), person->Id, "x");
            }
            const auto anchor = geometry->ResolveAnchorBoneAvatarPosition(person, "R_HAND");
            const auto strides = geometry->LocomotionStrides(person, "a2o-walk");
            const auto [r, g, b] = AvatarSceneGeometry::PlumbobColor(1, (*person)[Motive::Mood] == 0 ? 0 : 50);
            std::printf("%s p%d anchor %s strides %s plumbob %d,%d,%d\n", name.c_str(), person->Id, Hex(V(14695981039346656037ULL, anchor)).c_str(),
                        Hex(strides ? Fl(Fl(0, strides->first), strides->second) : 0).c_str(), r, g, b);
        }
    }
    std::printf("handprop %s\n", geometry->HasHandPropMesh(1) ? "True" : "False");
}
