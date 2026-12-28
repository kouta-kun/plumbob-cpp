#!/bin/bash
# Builds dist/plumbob.zip, the PortMaster package of the C++ port (GL1 renderer on OpenGL ES 1.1, aarch64).
# Runs as root in an arm64 gcc:12-bullseye container (glibc 2.31, with a compiler new enough for the code), from
# the repository root:
#
#   docker run --rm --platform linux/arm64 -v "$PWD:/src" -w /src gcc:12-bullseye portmaster/build.sh
#
# On an x86-64 machine Docker runs it under QEMU emulation, which is much slower than on an arm64 one.
set -euo pipefail

# sdl3-sdl2-backend: the SDL3 API on top of the device's own SDL2
SHIM_REF=6057d79ba
SPIRV_CROSS_REF=vulkan-sdk-1.3.296.0
CMAKE_VERSION=3.28.6
PM_COMMIT=12e229443e509d193456708a6dc43e4fc0104cd3
PM_RAW=https://raw.githubusercontent.com/PortsMaster/PortMaster-New/$PM_COMMIT/ports/railroadrampage/railroadrampage

HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$(dirname "$HERE")
WORK=$HERE/work/bullseye
DIST=$HERE/dist
JOBS=${JOBS:-$(nproc)}

# build-cross.sh runs this on the host with SYSROOT set: Clang for this machine, building against that arm64 bullseye tree.
TOOLCHAIN=()
STRIP=strip OBJDUMP=objdump READELF=readelf
if [ -n "${SYSROOT:-}" ]; then
  WORK=$HERE/work/cross
  TOOLCHAIN=(-DCMAKE_TOOLCHAIN_FILE="$HERE/clang-aarch64.cmake")
  STRIP=llvm-strip OBJDUMP=llvm-objdump READELF=llvm-readelf
  GLES=$SYSROOT/usr/lib/aarch64-linux-gnu/libGLESv1_CM.so
else
  GLES=/usr/lib/aarch64-linux-gnu/libGLESv1_CM.so
  if [ "$(id -u)" != 0 ] || [ "$(uname -m)" != aarch64 ] || ! grep -q bullseye /etc/os-release; then
    echo "error: run this inside an arm64 gcc:12-bullseye container (see the top of this file)" >&2
    exit 1
  fi
  export DEBIAN_FRONTEND=noninteractive
  # bullseye is end of life and deb.debian.org has dropped some of its security packages; use a fixed snapshot
  SNAPSHOT=http://snapshot.debian.org/archive
  DATE=20260901T000000Z
  printf 'deb %s/%s/%s %s main\n' "$SNAPSHOT" debian $DATE bullseye "$SNAPSHOT" debian $DATE bullseye-updates \
    "$SNAPSHOT" debian-security $DATE bullseye-security > /etc/apt/sources.list
  rm -f /etc/apt/sources.list.d/*
  echo 'Acquire::Check-Valid-Until "false";' > /etc/apt/apt.conf.d/99snapshot
  # The checkout belongs to the host's user, not to root.
  git config --global --add safe.directory '*'
  apt-get update
  apt-get install -y --no-install-recommends ninja-build git curl zip ca-certificates zlib1g-dev libfmt-dev libgles-dev
  # The image's GCC 12, not Debian's GCC 10.
  export CC=/usr/local/bin/gcc CXX=/usr/local/bin/g++
  # bullseye's CMake is older than the project asks for.
  curl -fsSL "https://github.com/Kitware/CMake/releases/download/v$CMAKE_VERSION/cmake-$CMAKE_VERSION-linux-aarch64.tar.gz" |
    tar -xz -C /opt
  export PATH="/opt/cmake-$CMAKE_VERSION-linux-aarch64/bin:$PATH"
fi
# Hand what was made back to the owner of the checkout, also after a failure.
trap 'chown -R "$(stat -c %u:%g "$SRC")" "$HERE/work" "$DIST" 2>/dev/null || true' EXIT

mkdir -p "$WORK"

if [ ! -f "$WORK/sdl3/lib/libSDL3.so.0" ]; then
  rm -rf "$WORK/shim" "$WORK/SPIRV-Cross" "$WORK/build-shim"
  git clone --depth 1 -b $SPIRV_CROSS_REF https://github.com/KhronosGroup/SPIRV-Cross.git "$WORK/SPIRV-Cross"
  git clone -b sdl2-backend https://github.com/bmdhacks/SDL.git "$WORK/shim"
  git -C "$WORK/shim" checkout $SHIM_REF
  curl -fsSL "$PM_RAW/patches/sdl3-sdl2-backend-fixes.patch" | git -C "$WORK/shim" apply
  cmake -S "$WORK/shim" -B "$WORK/build-shim" -G Ninja "${TOOLCHAIN[@]}" \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$WORK/sdl3" -DCMAKE_INSTALL_LIBDIR=lib \
    -DCMAKE_C_FLAGS="-march=armv8-a" -DCMAKE_SHARED_LINKER_FLAGS="-static-libstdc++ -static-libgcc" \
    -DSDL_SDL2_BACKEND=ON -DSDL_SPIRV_CROSS_DIR="$WORK/SPIRV-Cross" \
    -DSDL_X11=OFF -DSDL_WAYLAND=OFF -DSDL_KMSDRM=OFF \
    -DSDL_PIPEWIRE=OFF -DSDL_PULSEAUDIO=OFF -DSDL_ALSA=OFF \
    -DSDL_SNDIO=OFF -DSDL_OSS=OFF -DSDL_JACK=OFF \
    -DSDL_OFFSCREEN=OFF -DSDL_DUMMYVIDEO=OFF -DSDL_DUMMYAUDIO=OFF -DSDL_DISKAUDIO=OFF \
    -DSDL_VULKAN=OFF -DSDL_GPU=ON -DSDL_RENDER_GPU=ON -DSDL_UNIX_CONSOLE_BUILD=ON \
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF
  cmake --build "$WORK/build-shim" -j "$JOBS"
  cmake --install "$WORK/build-shim"
fi

cmake -S "$SRC" -B "$WORK/build" -G Ninja "${TOOLCHAIN[@]}" \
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
echo "Copy your The Sims (Legacy) game folder's contents here." > "$GAMEDIR/gamedata/PUT_GAME_FILES_HERE.txt"
cp "$WORK/build/SimsSDL" "$GAMEDIR/SimsSDL"
cp -L "$WORK/sdl3/lib/libSDL3.so.0" "$GAMEDIR/libs.aarch64/libSDL3.so.0"
$STRIP "$GAMEDIR/SimsSDL" "$GAMEDIR/libs.aarch64/libSDL3.so.0"
(cd "$STAGE" && zip -9 -q -r "$DIST/plumbob.zip" "Plumbob Engine.sh" plumbob)

needs=$($OBJDUMP -T "$GAMEDIR/SimsSDL" "$GAMEDIR/libs.aarch64/libSDL3.so.0")
echo "Highest glibc needed: $(grep -oE 'GLIBC_[0-9.]+' <<<"$needs" | sort -Vu | tail -1)"
if $READELF -d "$GAMEDIR/SimsSDL" "$GAMEDIR/libs.aarch64/libSDL3.so.0" | grep -q 'libstdc++'; then
  echo "error: libstdc++ is not linked in" >&2
  exit 1
fi
echo "Done: $DIST/plumbob.zip"
