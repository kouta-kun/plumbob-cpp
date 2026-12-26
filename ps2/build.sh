#!/bin/sh
# Builds the PS2 programs. Needs PS2DEV and PS2SDK.
#   ps2/build.sh          the game client (ps2/client.cpp): ps2/build/sims_ps2.elf
#   ps2/build.sh load     the headless lot loader (ps2/main.cpp): ps2/build/sims_load.elf
set -e
cd "$(dirname "$0")/.."
export OUT=ps2/build
export CXX="$PS2DEV/ee/bin/mips64r5900el-ps2-elf-g++"
mkdir -p "$OUT/obj"
# newlib makes int32_t a long, which the engine (int and int32_t are one type to it) does not expect.
export CXXFLAGS="-std=gnu++20 -O2 -G0 -ffunction-sections -fdata-sections -fwrapv -ffp-contract=off -D_EE -DSIMS_ENGLISH_ONLY \
 -Wno-builtin-macro-redefined -U__INT32_TYPE__ -D__INT32_TYPE__=int -U__UINT32_TYPE__ -D__UINT32_TYPE__=unsigned \
 -I. -Ips2/shim -I$PS2SDK/ee/include -I$PS2SDK/common/include -I$PS2SDK/ports/include -I$PS2DEV/gsKit/include \
 -include ps2/compat.hpp"
common() {
    ls Base/*.cpp
    find SimsEngine SimsSimulation -name '*.cpp' ! -name Program.cpp
    echo ps2/hostfs.cpp
    echo ps2/mutex.cpp
    echo ps2/locks.cpp
}
if [ "$1" = load ]; then
    name=sims_load
    extra=
    sources=$( common; echo ps2/main.cpp )
else
    name=sims_ps2
    extra=-Wl,--wrap=pthread_create
    for call in Open Close Read Write Lseek Ioctl Mkdir Rmdir Remove Dopen Dclose Dread Getstat; do
        extra="$extra -Wl,--wrap=fio$call"
    done
    # The desktop client, less its SDL_GPU device, OpenGL backend and window program.
    sources=$( common
        find SimsSDL -name '*.cpp' ! -name Program.cpp ! -name GPU.cpp ! -name GL1.cpp ! -name SpirvReflection.cpp
        ls ps2/client.cpp ps2/gpu.cpp ps2/gs.cpp ps2/vfs.cpp ps2/vu1.cpp )
fi
objects=$(echo "$sources" | while read -r f; do echo "$OUT/obj/$(echo "$f" | tr / _).o"; done)
echo "$sources" |
    xargs -P "$(nproc)" -n 1 sh -c 'o="$OUT/obj/$(echo "$0" | tr / _).o"
        # Rebuild when this script or anything the object was built from (-MMD, system headers aside) is newer.
        if [ -f "${o%.o}.d" ] && [ -f "$o" ] &&
            [ -z "$(find ps2/build.sh $(sed "s/^[^ ]*://; s/\\\\$//" "${o%.o}.d") -newer "$o" 2>&1)" ]; then exit 0; fi
        $CXX $CXXFLAGS -MMD -c "$0" -o "$o"'
if [ "$1" != load ]; then  # the VU1 program
    "$PS2DEV/dvp/bin/dvp-as" ps2/vu1_avatar.vsm -o "$OUT/obj/vu1_avatar.o"
    objects="$objects $OUT/obj/vu1_avatar.o"
fi
$CXX -G0 -Tps2/linkfile -Wl,--gc-sections -Wl,--wrap=stat -Wl,--wrap=lstat $extra -o "$OUT/$name.elf" \
    $objects -L"$PS2SDK/ee/lib" -L"$PS2SDK/ports/lib" -L"$PS2DEV/gsKit/lib" -lgskit -ldmakit -lpad -lmouse -lz -latomic
"$PS2DEV/ee/bin/mips64r5900el-ps2-elf-size" "$OUT/$name.elf"
