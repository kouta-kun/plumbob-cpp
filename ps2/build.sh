#!/bin/sh
# Builds the headless lot loader for the PS2 (ps2/main.cpp). Needs PS2DEV and PS2SDK. Output: ps2/build/sims_load.elf
set -e
cd "$(dirname "$0")/.."
export OUT=ps2/build
export CXX="$PS2DEV/ee/bin/mips64r5900el-ps2-elf-g++"
mkdir -p "$OUT/obj"
# newlib makes int32_t a long, which the engine (int and int32_t are one type to it) does not expect.
export CXXFLAGS="-std=gnu++20 -O2 -G0 -ffunction-sections -fdata-sections -fwrapv -ffp-contract=off -D_EE -DSIMS_ENGLISH_ONLY \
 -Wno-builtin-macro-redefined -U__INT32_TYPE__ -D__INT32_TYPE__=int -U__UINT32_TYPE__ -D__UINT32_TYPE__=unsigned \
 -I. -I$PS2SDK/ee/include -I$PS2SDK/common/include -I$PS2SDK/ports/include -include ps2/compat.hpp"
( ls Base/*.cpp; find SimsEngine SimsSimulation -name '*.cpp' ! -name Program.cpp; echo ps2/main.cpp; echo ps2/hostfs.cpp; echo ps2/mutex.cpp ) |
    xargs -P "$(nproc)" -n 1 sh -c 'o="$OUT/obj/$(echo "$0" | tr / _).o"
        # Rebuild when this script or anything the object was built from (-MMD, system headers aside) is newer.
        if [ -f "${o%.o}.d" ] && [ -f "$o" ] &&
            [ -z "$(find ps2/build.sh $(sed "s/^[^ ]*://; s/\\\\$//" "${o%.o}.d") -newer "$o" 2>&1)" ]; then exit 0; fi
        $CXX $CXXFLAGS -MMD -c "$0" -o "$o"'
$CXX -G0 -Tps2/linkfile -Wl,--gc-sections -Wl,--wrap=stat -Wl,--wrap=lstat -o "$OUT/sims_load.elf" "$OUT"/obj/*.o \
    -L"$PS2SDK/ee/lib" -L"$PS2SDK/ports/lib" -lz -latomic
"$PS2DEV/ee/bin/mips64r5900el-ps2-elf-size" "$OUT/sims_load.elf"
