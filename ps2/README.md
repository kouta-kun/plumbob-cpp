# PS2

## The game client

`ps2/build.sh` builds `ps2/build/sims_ps2.elf` (needs `PS2DEV`/`PS2SDK` with gsKit), and

    python3 ps2/make_iso.py ps2/build/sims_ps2.elf <game> ps2/build/sims_ps2.iso

makes a self-booting disc (needs `xorriso` and Pillow). It holds the game's data, so do
not share it. It starts in the neighbourhood (`EXTRA_CXXFLAGS=-DSIMS_START_HOUSE=5`
starts in a house, for test scripts).

The player profile the disc starts with is imported from the game as it is built (`sims_index --profile`). A
workspace folder can be named before the image to take a profile from it instead.

`ps2/package.sh` makes a folder to give to others: the compiled program, the host tool and `make_iso.py`, which asks
for the game folder. It holds no game data and needs no PS2 toolchain.

The disc also gets indexes of the game files, so that start-up need not read them all: `<archive>.far.idx` beside each
object archive and `animations.idx`, made by `tools/index` (`make_iso.py` builds it in `ps2/build/host`, or uses
`SIMS_INDEX`). An index that is missing or does not match its files is ignored and the files are scanned.

The same program puts the buy and build catalog's pictures in `CatalogPictures.bin`, so that the game renders none of
them (`SimsSimulation/CatalogPictures.hpp`). Pictures the file does not have (custom content) are made as on a PC. It finds
a picture by object GUID, floor or wall file name or roof name, not by content, so it belongs to the disc it was made
for.

PCSX2 settings: Emulation: enable 128 MB RAM, and Fast CDVD (much shorter load). Controllers, USB port 1: HID Mouse,
with the pointer and both buttons bound. A DualShock in port 1 works too (see `client.cpp` for the buttons).

Without the disc it runs from the host drive with `-gameargs "host:game host:work 5"`; for the mouse and the keyboard
there, put `usbd.irx`, `ps2mouse.irx` and `ps2kbd.irx` from `$PS2SDK/iop/irx` next to them.

State (2026-12-25, PCSX2): from the disc the lot, Sims and UI panel draw about 150 s after boot, at about 8 frames a
second; 48 MB of `malloc` in use, RAM used up to 99 MB. Limits:

- No audio. No censor blocks, soft sprite edges or per-pixel sprite depth (depth is written only under Sims).
- The disc has the base game, `ExpansionShared` without sound, and the profile: a disc over CD size would need a UDF
  file system, which `xorriso` does not write.
- The game is saved to a memory card (below); other writes under the disc's workspace stay in memory.
- Animation frames take about 0.2 s each to build in house 5, so the game runs at 2 to 3 frames a second unpaused.

## Saving and typing

Whatever the game writes to its profile (houses, the neighbourhood, Sims' files) goes to a memory card, in slot 1 or
2, as soon as it is written: the directory `BASIMS-00001PLUMBOB`, with an icon for the console's browser and the save, which holds
only what differs from the disc's files, compressed (tens of kilobytes; `docs/OPTIMIZATIONS.md`). A new save is written
under the other of the names `save.a` and `save.b` and read back before the old one is deleted. A save made with other disc data is not loaded; it is
copied to `save.bak` if the game then writes its own. The desktop keeps its own format.

A USB keyboard (US layout) types names and gives the desktop's keys. There is no on-screen keyboard.

PCSX2: a memory card in slot 1 (a folder card shows the files), and USB port 2: HID Keyboard,
with the controller's bindings moved off the keys to be typed.

## The simulation loop

The simulation has no thread of its own (`LiveOptions::InlineBudget`; desktop: `SimsSDL --inline <ms>`). The lot loads
on a thread; after that each frame steps the server for about 30 ms (`SimulationServer::Step`) and reads the world
directly (`SimsSDL/Client/DirectState`), without `State()` or JSON. A panel tab's values are worked out while it is
open, objects and buildable tiles only in buy and build mode. The JSON protocol is unchanged for everything else.

A tick longer than the budget is followed by as long without one, with the animation drawn on across the gap. Not
interruptible: one tick, one request (opening a lot, a dialog answer, the pie menu's head), one scene export, one
animation frame, and reading the world. The client prints the longest of each every five seconds.

## Memory check

`ps2/main.cpp` loads one lot with no renderer (import, bootstrap, first scene export) and prints `malloc` figures.
It builds for the PS2 (`ps2/build.sh`, needs `PS2DEV`/`PS2SDK`) and for Linux (CMake target `sims_load`).

    sims_load <game> <workspace> [house]

In PCSX2: enable "Host Filesystem" and the 128 MB extra memory (`[EmuCore/CPU] ExtraMemory`), put the ELF next to the
game folder and a workspace, and pass `-gameargs "host:game host:work 5"`. The workspace needs an already imported
profile in `work/runtime/profiles/player` (the import's file copy fails on the host drive).

## State (2026-12-25)

- The lot loads and exports on the PS2 (PCSX2, 128 MB). The six scene files were byte-identical to 32-bit Linux's;
  since 2026-12-26 the PS2 does not fuse multiply-adds (`Base::MulAdd`), so low bits of exported coordinates can
  differ.
- House 5, all expansions, `malloc` in use after load and export:

  | | in use | heap |
  |---|---|---|
  | PS2 | 100.2 MB | ends at 115.3 MB of RAM, program image (9.7 MB) included |
  | Linux 32-bit (`-m32`) | 97.8 MB | 106.0 MB |
  | Linux 64-bit | 114.9 MB | 128.7 MB |

- Base game plus `ExpansionShared.far` (career data), Linux 64-bit: 62 MB against 112 MB with everything.

## What the PS2 build replaces

- `mutex.cpp`: `std::mutex` and every `shared_ptr` control block take a kernel semaphore each in pthread-embedded, and
  there are 256. These mutexes use none.
- `Base/File.cpp` (`_EE`): there are 64 file descriptors and every FAR archive stays open, so handles share 32.
- `compat.hpp` covers what newlib and its libstdc++ lack; `hostfs.cpp` fixes `stat` on the host drive; `linkfile` keeps
  the unwind tables.
- `pool_malloc.cpp` (client only): blocks of up to 128 bytes come from a static pool (`pool.hpp`), not newlib's heap.
  `mallinfo` does not count them; `ps2::pool::Used()` does.
- `oom.cpp` (client only, `--wrap=_malloc_r`): an allocation that fails first releases the disc cache's heap blocks and
  the decoded art, then a 256 KB reserve (taken back at a frame's end when it fits), and logs each step (`memory:`
  lines). If it still fails, the game stops with an "out of memory" screen rather than go on with a swallowed
  `std::bad_alloc`. A release stage runs inside the failed allocation: no allocating, `try_lock` only, and nothing
  anyone may hold a bare pointer into.
- The float conversions in `compat.hpp` are not checked against .NET's.

Semaphore and descriptor exhaustion do not show up as such (failed host I/O, `ENOMEM`), and `printf` can stop working
with them; `sio_puts` still prints.
