#!/bin/sh
# package.sh [folder]: what someone needs to make a disc from their own copy of the game, without the PS2 toolchain:
# the compiled program, the host tool that prepares the game's data and make_iso.py. No game data goes into it.
# Run ps2/build.sh first. Needs PS2DEV and PS2SDK. The host tool is for this machine's system and processor.
set -eu
cd "$(dirname "$0")/.."
out=${1:-ps2/build/package}
[ -f ps2/build/sims_ps2.elf ] || { echo "run ps2/build.sh first" >&2; exit 1; }
# The C++ runtime goes into it; it still wants this system's C library (or a newer one) and zlib.
cmake -S . -B ps2/build/host-static -DCMAKE_BUILD_TYPE=Release -DPLUMBOB_WERROR=OFF \
    -DCMAKE_EXE_LINKER_FLAGS="-static-libstdc++ -static-libgcc" >/dev/null
cmake --build ps2/build/host-static --target sims_index --parallel 4 >/dev/null
rm -rf "$out"
mkdir -p "$out/irx"
"$PS2DEV/ee/bin/mips64r5900el-ps2-elf-strip" -o "$out/sims_ps2.elf" ps2/build/sims_ps2.elf
cp ps2/build/sims_ps2.elf.ovl "$out/"
cp ps2/build/host-static/sims_index "$out/"
strip "$out/sims_index"
cp ps2/make_iso.py "$out/"
for name in usbd ps2mouse ps2kbd; do cp "$PS2SDK/iop/irx/$name.irx" "$out/irx/"; done
cat >"$out/README.txt" <<'EOF'
Makes a PlayStation 2 disc image from your own installation of The Sims (the base game is what goes on it).

Needs: 64-bit Linux at least as new as the one this was packaged on, Python 3 with Pillow, and xorriso.

    python3 make_iso.py                       asks where the game is, writes sims_ps2.iso
    python3 make_iso.py <game folder> <iso>

The game folder is only read. The image holds the game's data: it is for you only, do not share it.
To play: a memory card in slot 1 to save, a USB mouse, and a USB keyboard for names.
EOF
echo "$out"
