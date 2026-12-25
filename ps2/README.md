# PS2 memory check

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
