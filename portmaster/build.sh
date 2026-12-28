#!/bin/bash
# Builds dist/plumbob.zip, the PortMaster package of the C++ port (GL1 renderer on OpenGL ES 1.1, aarch64).
# Runs as root in a debian:bookworm container, from the repository root:
#
#   docker run --rm -v "$PWD:/src" -w /src debian:bookworm portmaster/build.sh
#
# On an x86-64 machine it cross-compiles; on an arm64 one it builds natively.
set -euo pipefail

# sdl3-sdl2-backend: the SDL3 API on top of the device's own SDL2
SHIM_REF=6057d79ba
SPIRV_CROSS_REF=vulkan-sdk-1.3.296.0
PM_COMMIT=12e229443e509d193456708a6dc43e4fc0104cd3
PM_RAW=https://raw.githubusercontent.com/PortsMaster/PortMaster-New/$PM_COMMIT/ports/railroadrampage/railroadrampage

HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$(dirname "$HERE")
WORK=$HERE/work
DIST=$HERE/dist
JOBS=${JOBS:-$(nproc)}

if [ "$(id -u)" != 0 ] || ! grep -q bookworm /etc/os-release; then
  echo "error: run this inside a debian:bookworm container (see the top of this file)" >&2
  exit 1
fi
# Hand what was made back to the owner of the checkout, also after a failure.
trap 'chown -R "$(stat -c %u:%g "$SRC")" "$WORK" "$DIST" 2>/dev/null || true' EXIT

export DEBIAN_FRONTEND=noninteractive
CROSS=()
PREFIX=
PACKAGES=(build-essential cmake ninja-build git curl zip ca-certificates zlib1g-dev libfmt-dev libgles-dev)
if [ "$(uname -m)" != aarch64 ]; then
  PREFIX=aarch64-linux-gnu-
  dpkg --add-architecture arm64
  PACKAGES=(crossbuild-essential-arm64 cmake ninja-build git curl zip ca-certificates
            zlib1g-dev:arm64 libfmt-dev:arm64 libgles-dev:arm64)
  CROSS=(-DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=aarch64
         -DCMAKE_C_COMPILER=${PREFIX}gcc -DCMAKE_CXX_COMPILER=${PREFIX}g++)
fi
apt-get update
apt-get install -y --no-install-recommends "${PACKAGES[@]}"

mkdir -p "$WORK"

if [ ! -f "$WORK/sdl3/lib/libSDL3.so.0" ]; then
  rm -rf "$WORK/shim" "$WORK/SPIRV-Cross" "$WORK/shim-build"
  git config --global --add safe.directory '*'
  git clone --depth 1 -b $SPIRV_CROSS_REF https://github.com/KhronosGroup/SPIRV-Cross.git "$WORK/SPIRV-Cross"
  git clone -b sdl2-backend https://github.com/bmdhacks/SDL.git "$WORK/shim"
  git -C "$WORK/shim" checkout $SHIM_REF
  curl -fsSL "$PM_RAW/patches/sdl3-sdl2-backend-fixes.patch" | git -C "$WORK/shim" apply
  cmake -S "$WORK/shim" -B "$WORK/shim-build" -G Ninja "${CROSS[@]}" \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$WORK/sdl3" -DCMAKE_INSTALL_LIBDIR=lib \
    -DCMAKE_C_FLAGS="-march=armv8-a" \
    -DSDL_SDL2_BACKEND=ON -DSDL_SPIRV_CROSS_DIR="$WORK/SPIRV-Cross" \
    -DSDL_X11=OFF -DSDL_WAYLAND=OFF -DSDL_KMSDRM=OFF \
    -DSDL_PIPEWIRE=OFF -DSDL_PULSEAUDIO=OFF -DSDL_ALSA=OFF \
    -DSDL_SNDIO=OFF -DSDL_OSS=OFF -DSDL_JACK=OFF \
    -DSDL_OFFSCREEN=OFF -DSDL_DUMMYVIDEO=OFF -DSDL_DUMMYAUDIO=OFF -DSDL_DISKAUDIO=OFF \
    -DSDL_VULKAN=OFF -DSDL_GPU=ON -DSDL_RENDER_GPU=ON -DSDL_UNIX_CONSOLE_BUILD=ON \
    -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF
  cmake --build "$WORK/shim-build" -j "$JOBS"
  cmake --install "$WORK/shim-build"
fi

GLES=$(echo /usr/lib/aarch64-linux-gnu/libGLESv1_CM.so)
cmake -S "$SRC" -B "$WORK/build" -G Ninja "${CROSS[@]}" \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS="-march=armv8-a" \
  -DCMAKE_EXE_LINKER_FLAGS="-static-libstdc++ -static-libgcc" \
  -DSDL3_DIR="$WORK/sdl3/lib/cmake/SDL3" \
  -DPLUMBOB_GLES1=ON -DGLESv1_CM_LIBRARY="$GLES" -DPLUMBOB_WERROR=OFF
cmake --build "$WORK/build" --target SimsSDL -j "$JOBS"

# Assemble and zip in PortMaster's layout
STAGE=$WORK/stage
GAMEDIR=$STAGE/plumbob
rm -rf "$STAGE" "$DIST"
mkdir -p "$GAMEDIR/libs.aarch64" "$GAMEDIR/gamedata" "$DIST"
cp "$HERE/port/Plumbob Engine.sh" "$STAGE/"
cp "$HERE/port/port.json" "$HERE/port/gameinfo.xml" "$HERE/port/screenshot.jpg" "$GAMEDIR/"
cp "$HERE/port/README.md" "$GAMEDIR/plumbob.md"
cp -r "$HERE/port/licenses" "$GAMEDIR/licenses"
cp "$WORK/shim/LICENSE.txt" "$GAMEDIR/licenses/LICENSE.SDL3.txt"
cp "$WORK/SPIRV-Cross/LICENSE" "$GAMEDIR/licenses/LICENSE.SPIRV-Cross.txt"
cp /usr/share/doc/libfmt-dev/copyright "$GAMEDIR/licenses/LICENSE.fmt.txt"
echo "Copy your The Sims (Legacy) game folder's contents here." > "$GAMEDIR/gamedata/PUT_GAME_FILES_HERE.txt"
cp "$WORK/build/SimsSDL" "$GAMEDIR/SimsSDL"
cp -L "$WORK/sdl3/lib/libSDL3.so.0" "$GAMEDIR/libs.aarch64/libSDL3.so.0"
${PREFIX}strip "$GAMEDIR/SimsSDL" "$GAMEDIR/libs.aarch64/libSDL3.so.0"
(cd "$STAGE" && zip -9 -q -r "$DIST/plumbob.zip" "Plumbob Engine.sh" plumbob)

echo "Highest glibc needed: $(${PREFIX}objdump -T "$GAMEDIR/SimsSDL" "$GAMEDIR/libs.aarch64/libSDL3.so.0" | grep -oE 'GLIBC_[0-9.]+' | sort -Vu | tail -1)"
echo "Done: $DIST/plumbob.zip"
