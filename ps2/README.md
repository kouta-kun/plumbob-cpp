# PS2 memory check

`ps2/main.cpp` loads one lot with no renderer (import, bootstrap, first scene export) and prints `malloc` figures.
It builds for the PS2 (`ps2/build.sh`, needs `PS2DEV`/`PS2SDK`) and for Linux (CMake target `sims_load`).

    sims_load <game> <workspace> [house]

In PCSX2: enable "Host Filesystem" and the 128 MB extra memory (`[EmuCore/CPU] ExtraMemory`), put the ELF next to the
game folder and a workspace, and pass `-gameargs "host:game host:work 5"`. The workspace needs an already imported
profile in `work/runtime/profiles/player` (the import's file copy fails on the host drive).

## State (2026-12-25)

- The whole engine and simulation compile and link for the PS2 (5.6-10 MB of code and static data). `compat.hpp` covers
  what newlib and its libstdc++ lack; `hostfs.cpp` fixes `stat` on the host drive; `linkfile` keeps the unwind tables.
- The load does NOT complete: during the object registry scan, after `Objects.far` has been read for a while, `lseek`
  and `open` start returning -1 (errno 54786) on the main thread. The same reads work in a small test program. Cause
  unknown. No PS2 memory figure for a loaded lot yet.
- Linux, same program, house 5: 64-bit 127 MB `malloc` in use after load and export, 32-bit (`-m32`) 111 MB. After the
  sprite cache budget: 64-bit 114 MB (32-bit not re-measured).
- The float conversions in `compat.hpp` are not checked against .NET's; do not use this build for behaviour.
