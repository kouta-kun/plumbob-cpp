# PS2

## The game client

`ps2/build.sh` builds `ps2/build/sims_ps2.elf` (needs `PS2DEV`/`PS2SDK` with gsKit), and

    python3 ps2/make_iso.py ps2/build/sims_ps2.elf <game> <workspace> ps2/build/sims_ps2.iso

makes a self-booting disc (needs `xorriso`; the workspace needs an imported profile). It holds the game's data, so do
not share it. It starts in house 5.

PCSX2 settings: Emulation: enable 128 MB RAM, and Fast CDVD (much shorter load). Controllers, USB port 1: HID Mouse,
with the pointer and both buttons bound. A DualShock in port 1 works too (see `client.cpp` for the buttons).

Without the disc it runs from the host drive with `-gameargs "host:game host:work 5"`; for the mouse there, put
`usbd.irx` and `ps2mouse.irx` from `$PS2SDK/iop/irx` next to them.

State (2026-12-25, PCSX2): from the disc the lot, Sims and UI panel draw about 150 s after boot, at about 8 frames a
second; 48 MB of `malloc` in use, RAM used up to 99 MB. Limits:

- No audio. No censor blocks, soft sprite edges or per-pixel sprite depth (depth is written only under Sims).
- The disc has the base game, `ExpansionShared` without sound, and the profile: a disc over CD size would need a UDF
  file system, which `xorriso` does not write.
- Saves and other writes under the disc's workspace stay in memory and are lost at power off.
- Not checked: the game clock did not advance in a short run after unpausing (from the host drive).

## Memory check

`ps2/main.cpp` loads one lot with no renderer (import, bootstrap, first scene export) and prints `malloc` figures.
It builds for the PS2 (`ps2/build.sh`, needs `PS2DEV`/`PS2SDK`) and for Linux (CMake target `sims_load`).

    sims_load <game> <workspace> [house]

In PCSX2: enable "Host Filesystem" and the 128 MB extra memory (`[EmuCore/CPU] ExtraMemory`), put the ELF next to the
game folder and a workspace, and pass `-gameargs "host:game host:work 5"`. The workspace needs an already imported
profile in `work/runtime/profiles/player` (the import's file copy fails on the host drive).

## State (2026-12-25)

- The lot loads and exports on the PS2 (PCSX2, 128 MB). The six scene files are byte-identical to 32-bit Linux's.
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
- The float conversions in `compat.hpp` are not checked against .NET's.

Semaphore and descriptor exhaustion do not show up as such (failed host I/O, `ENOMEM`), and `printf` can stop working
with them; `sio_puts` still prints.
