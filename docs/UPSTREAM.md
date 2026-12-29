# Relationship to upstream

Upstream is [testinglol/plumbob-engine](https://github.com/testinglol/plumbob-engine) (C#, .NET 9, SDL3). This repository
is a hand translation of its `native/` folder into C++20. It is checked out as the submodule `plumbob-upstream/`.

- `UPSTREAM_COMMIT` holds the commit the C++ matches: `78d32f7`, which is v0.9.9 plus two release-CI fixes. The
  submodule is pinned there too.
- On 2026-12-29 upstream `main` was at v0.10.3, 85 commits ahead (762 files under `native/`, about +88k/-16k lines).
  None of it is ported.
- Translation rules (names, lifetimes, collections, floating point, evaluation order) are in [`../PORTING.md`](../PORTING.md).
  Read it before touching ported code.

## Where each folder comes from

| Here | Upstream (`plumbob-upstream/`) | Detail |
|---|---|---|
| `Base/` | none: it stands in for the .NET runtime | [BASE.md](BASE.md) |
| `SimsEngine/` | `native/SimsEngine/` | [ENGINE.md](ENGINE.md) |
| `SimsSimulation/` | `native/SimsSimulation/` | [SIMULATION.md](SIMULATION.md) |
| `SimsSDL/` | `native/SimsSDL/` | [CLIENT.md](CLIENT.md) |
| `SimsPluginApi/` | `native/SimsPluginApi/` | [SIMULATION.md](SIMULATION.md#plugins) |
| `SimsEngine.Tests/` | `native/SimsEngine.Tests/` | [TESTING.md](TESTING.md) |
| `ps2/` | none | [PS2.md](PS2.md) |
| `portmaster/` | none | [PORTMASTER.md](PORTMASTER.md) |
| `tools/` | none (upstream's `tools/` is unrelated packaging and workflow) | [TESTING.md](TESTING.md), [PS2.md](PS2.md) |

Not ported at all: `native/Plugins/`, `native/AnimationStudio/`, `native/Direct3D11/`, `native/SDL3/`,
`native/Examples/`, `native/StudioSession.cs`. Shaders are not copied: the desktop build takes the `.spv` files straight
from `plumbob-upstream/native/SimsSDL/Shaders/`.

## Finding the counterpart of a file

`native/<Project>/<path>.cs` is `<Project>/<path>.hpp` and `.cpp`. A C# `partial` class has one header and one `.cpp` per
C# file. The exceptions, where a missing same-named file does not mean missing code:

- `Simulation/World.*.cs` are partials of the class declared in `SimsEngine/Simulation/SimulationWorld.hpp`; some have
  no `.cpp` of their own.
- Several `SimsSDL/LiveController.*.cs` files are folded into other `LiveController.*.cpp` files (see [CLIENT.md](CLIENT.md)).
- `.cpp` files with no C# counterpart say where they come from, or that they have none, in their top comment.

So before concluding that something is not ported, search for the C# member name: names are kept.

## Bringing upstream changes across

```sh
git -C plumbob-upstream fetch
tools/upstream_diff.sh origin/main                       # changed .cs files, each marked PORT or not-ported
git -C plumbob-upstream diff $(cat UPSTREAM_COMMIT) origin/main -- native/<path>.cs
```

`PORT` / `not-ported` is decided by file name, so apply the exceptions above. New files upstream show as `not-ported`.

1. Port the changes, in the C#'s shape and member order. Do not redesign while porting.
2. Check the submodule out at the new commit. The oracle and the C# client build from the submodule, so it must match
   what is being compared.
3. Run `sims_tests` and `tools/oracle/compare.sh` ([TESTING.md](TESTING.md)).
4. When everything listed is dealt with, write the new full hash to `UPSTREAM_COMMIT` and commit it with the submodule.

## Deliberate differences

| Difference | Why | Where |
|---|---|---|
| Two stories at most; no basements (`LotGeometry::LotEnhancements = false`). Lots that have them still load | memory, weak targets | `SimsEngine/Simulation/LotGeometry.hpp` |
| Code plugins never load; a pack with one is reported as unsupported | no .NET runtime to host them | [SIMULATION.md](SIMULATION.md#plugins) |
| No audio output | not yet ported | [CLIENT.md](CLIENT.md) |
| No sharp text or vector interface; the game's bitmaps only | weak targets | [CLIENT.md](CLIENT.md) |
| Client and server share a process; no JSON for animation | speed | [CLIENT.md](CLIENT.md) |
| Extra renderer: fixed-function GL 1.1 / ES 1.1 | old GPUs | [PORTMASTER.md](PORTMASTER.md) |
| C#'s `Parallel.For` is serial | simplicity, single-core targets | `SimsSimulation/` |
| Removed simulation objects are not freed until the world is | C# keeps references to them | `PORTING.md` |
| PS2 does not fuse multiply-adds, so low float bits differ | no hardware FMA | `Base/Numerics.hpp` |
| `string` ordering by culture is an ASCII approximation | no ICU | `Base/Culture.hpp` |

Save files are not expected to stay compatible with upstream's.

## Older notes

The porting notes in `docs/` were written while the port lived in a `cpp/` folder of a plumbob-engine checkout, on a
branch `cpp-port`. Their paths and branch names have been updated to this repository's; their status lines and figures
are as of their dates. Commit messages that start with `cpp:` date from then.
