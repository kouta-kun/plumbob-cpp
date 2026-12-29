# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

Plumbob-cpp is a C++20 translation of [Plumbob Engine](https://github.com/testinglol/plumbob-engine), a reimplementation
of The Sims 1 written in C#, aimed at older hardware: desktop Linux, PortMaster handhelds (OpenGL ES 1.1) and the
PlayStation 2. The C# is in the submodule `plumbob-upstream/`; `UPSTREAM_COMMIT` is the commit this code matches.

## Build and test

```sh
git submodule update --init
cmake -S . -B build -G Ninja && ninja -C build && ./build/sims_tests
./build/sims_tests -tc="*Roof*"                       # one test or a few, by name
tools/oracle/compare.sh "/path/to/The Sims"           # C# and C++ must print the same (needs .NET 9)
```

`-Werror` is on; there is no separate linter. Options, running the game and the other platforms:
[docs/BUILDING.md](docs/BUILDING.md).

## Rules

- Read [PORTING.md](PORTING.md) before changing ported code. Keep the C#'s file, type, member names and member order;
  do not redesign or tidy while porting.
- For behaviour questions, the C# at `plumbob-upstream/` is the reference. Upstream `main` is well ahead of it.
- Never write to the game folder. Game data does not go into the repository or anything distributed.
- A change to shared code also affects the PS2 build, which CMake does not cover ([docs/PS2.md](docs/PS2.md)).
- Record new optimisations in [docs/OPTIMIZATIONS.md](docs/OPTIMIZATIONS.md).

## Find your way around

| Folder | Contents |
|---|---|
| `Base/` | What .NET provided: collections with .NET order, text, numbers, JSON, files |
| `SimsEngine/` | Game file formats, content, lot geometry, SimAntics VM |
| `SimsSimulation/` | Server session, scene exporter, catalogs, neighbourhoods |
| `SimsSDL/` | Client: controller, renderers, interface |
| `SimsPluginApi/` | Plugin interfaces (no plugin loads yet) |
| `SimsEngine.Tests/` | doctest tests |
| `ps2/`, `portmaster/` | Console client and packaging |
| `tools/` | Comparisons with the C#, disc preparation |

## Contents

Reference, by task:

| File | Read it for |
|---|---|
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | Layers, how a frame works, cross-cutting ideas |
| [docs/BUILDING.md](docs/BUILDING.md) | Requirements, CMake options, running, command line, scripting |
| [docs/TESTING.md](docs/TESTING.md) | Unit tests, comparisons with the C#, tools |
| [docs/UPSTREAM.md](docs/UPSTREAM.md) | Where code comes from, syncing with upstream, deliberate differences |
| [docs/BASE.md](docs/BASE.md) | Which `Base/` type stands for which .NET one |
| [docs/ENGINE.md](docs/ENGINE.md) | `SimsEngine` and its differences |
| [docs/SIMULATION.md](docs/SIMULATION.md) | `SimsSimulation`, plugins, and their differences |
| [docs/CLIENT.md](docs/CLIENT.md) | `SimsSDL` and its differences |
| [docs/PS2.md](docs/PS2.md) | PlayStation 2 (with [ps2/README.md](ps2/README.md)) |
| [docs/PORTMASTER.md](docs/PORTMASTER.md) | GL/ES 1.1 renderer and the handheld package |

Working notes from the port. They hold detail and measurements, but their status lines are as of their dates:

| File | Contents |
|---|---|
| [docs/HANDOFF.md](docs/HANDOFF.md) | Client state on 2026-12-17: **never-tested features and known gaps** |
| [docs/PROGRESS.md](docs/PROGRESS.md) | Port log, pitfalls found |
| [docs/CLIENT-PLAN.md](docs/CLIENT-PLAN.md), [docs/SUBAGENTS.md](docs/SUBAGENTS.md) | Client porting plan and task blocks |
| [docs/SIMULATION_PORT.md](docs/SIMULATION_PORT.md), [docs/DEPENDENCIES.md](docs/DEPENDENCIES.md) | Simulation porting order and conventions |
| [docs/PLUGINS.md](docs/PLUGINS.md) | Plugin design, not built |
| [docs/OPTIMIZATIONS.md](docs/OPTIMIZATIONS.md) | Every optimisation, measured |
| [docs/MEMORY-PLAN.md](docs/MEMORY-PLAN.md) | Memory reduction and how to measure |
