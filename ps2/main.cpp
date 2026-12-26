// Loads one lot the way the client does (import, bootstrap, first scene export), with no renderer, and reports memory.
// Built for the PS2 by ps2/build.sh and for Linux by CMake (target sims_load), so the two can be compared.
//   sims_load <game> <workspace> [house]
#include <malloc.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>

#include "Base/File.hpp"
#include "Base/MemMark.hpp"
#include "SimsSimulation/InMemorySessionAssets.hpp"
#include "SimsSimulation/SceneExporter.hpp"
#include "SimsSimulation/Neighborhoods.hpp"
#include "SimsSimulation/ProfileBootstrap.hpp"
#include "SimsSimulation/SimulationServer.hpp"

#ifdef _EE
#include <kernel.h>
#include <unistd.h>
extern "C" char _end[];  // the end of the program's code, data and bss
#endif

namespace {

void Report(const char* what) {
    const auto m = mallinfo2();
    std::printf("MEM %-28s malloc in use %7.2f MB, heap %7.2f MB\n", what, (m.uordblks + m.hblkhd) / 1048576.0,
                (m.arena + m.hblkhd) / 1048576.0);
#ifdef _EE
    std::printf("MEM %-28s program image ends at %.2f MB, heap ends at %.2f MB of RAM\n", what,
                reinterpret_cast<std::uintptr_t>(_end) / 1048576.0, reinterpret_cast<std::uintptr_t>(sbrk(0)) / 1048576.0);
    std::printf("MEM %-28s the kernel reports %.0f MB, heap may grow to %.2f MB\n", what, GetMemorySize() / 1048576.0,
                reinterpret_cast<std::uintptr_t>(EndOfHeap()) / 1048576.0);
#endif
    std::fflush(stdout);
}

}  // namespace

int main(int argc, char** argv) {
    SimsSimulation::SceneExporter::NearArt = false;
    SimsSimulation::SceneExporter::FarArt = false;
    SimsSimulation::SceneExporter::OverheadMaps = false;
    SimsSimulation::SceneExporter::PaletteArt = true;
    SimsSimulation::SceneExporter::SurroundingPlants = false;
    if (argc < 3) {
        std::printf("usage: sims_load <game> <workspace> [house]\n");
        return 2;
    }
    const std::string game = argv[1], workspace = argv[2];
    const int house = argc > 3 ? std::atoi(argv[3]) : 5;
    Report("start");
    try {
        const auto profile = workspace + "/runtime/profiles/player";
        const auto session = workspace + "/runtime/sessions/load";
        std::filesystem::create_directories(session);
        SimsSimulation::InMemorySessionAssets::EnableRoot(session);
        SimsSimulation::Neighborhoods::SetCurrent(1);
        SimsSimulation::ProfileBootstrap::EnsureNeighborhoodImported(game, profile, 1);
        Report("neighborhood imported");
        SimsSimulation::SimulationServer::DefaultVoxelMap = false;
        auto server = SimsSimulation::SimulationServer::Load(game, session, profile, static_cast<std::int16_t>(house),
                                                             std::cout, 1, game);
        // With its input already at an end the server only says hello, which carries the load error if there was one.
        auto input = std::make_shared<SimsSimulation::LineChannel>();
        input->Complete();
        server->Run(input);
        std::cout.flush();
        std::printf("\n");
        Report("lot loaded and exported");
        std::exit(0);  // the lot stays loaded, so a heap profile shows what it holds
    } catch (const std::exception& error) {
        Report("failed");
        std::printf("error: %s\n", error.what());
        return 1;
    }
    return 0;
}
