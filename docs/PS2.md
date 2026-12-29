# PlayStation 2

**Upstream origin:** none; upstream has no console target. The game logic, `LiveController` and `LotRenderer` are the
desktop's. [`../ps2/README.md`](../ps2/README.md) is the reference for building, discs, emulator settings, saves, limits
and what was measured. Tested on PCSX2 only.

```sh
ps2/build.sh          # ps2/build/sims_ps2.elf; needs PS2DEV, PS2SDK, gsKit
ps2/build.sh load     # ps2/build/sims_load.elf, the headless memory check
python3 ps2/make_iso.py ps2/build/sims_ps2.elf <game> ps2/build/sims_ps2.iso   # needs xorriso, Pillow
ps2/package.sh        # a folder others can make their own disc from
```

## What replaces what

| PS2 | Replaces |
|---|---|
| `client.cpp` | `SimsSDL/Program.cpp` |
| `gs.cpp`, `gpu.cpp`, `vu1.cpp`, `vu1_avatar.vsm` | `SimsSDL/GPU.cpp`, `GL1.cpp`, `SpirvReflection.cpp` |
| `shim/SDL3/` | SDL3 (only the declarations the client uses) |
| `vfs.cpp`, `hostfs.cpp` | the file system |
| `savestore.cpp`, `memcard.cpp` | saving to disk |
| `keyboard.cpp` | SDL keyboard input |
| `mutex.cpp`, `locks.cpp`, `pool_malloc.cpp`, `oom.cpp`, `overlay.cpp` | runtime support for 32 MB |
| `compat.hpp` | what newlib lacks (force-included everywhere) |

The disc's prepared data comes from `tools/index` (`sims_index`: indexes, catalog pictures, GS-format pictures).

## Rules when changing shared code

- The PS2 builds with its own file list in `ps2/build.sh` (GCC 15.2, `-Os`, `-D_EE -DSIMS_ENGLISH_ONLY`), not CMake.
  A CMake build passing does not show that the PS2 one does.
- `int32_t` is forced to `int`. No kernel semaphores per `std::mutex`, 64 file descriptors, no temporary files on disc.
- Large single allocations fail on a fragmented 32 MB heap; see [OPTIMIZATIONS.md](OPTIMIZATIONS.md) (add an entry there
  for every new optimisation) and [MEMORY-PLAN.md](MEMORY-PLAN.md).
- `build.sh`'s `OVERLAY` pattern lists code unloaded while a house is played; a new buy, build or neighbourhood file may
  belong in it.

`tools/bake` (`sims_bake`) packs read-only content into one file. The engine does not load from it yet.
