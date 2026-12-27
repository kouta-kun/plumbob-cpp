#!/bin/sh
# Builds the PS2 programs. Needs PS2DEV and PS2SDK.
#   ps2/build.sh          the game client (ps2/client.cpp): ps2/build/sims_ps2.elf
#   ps2/build.sh load     the headless lot loader (ps2/main.cpp): ps2/build/sims_load.elf
set -e
cd "$(dirname "$0")/.."
export OUT=ps2/build
# Through ccache where there is one, so that other build folders and worktrees reuse what has been compiled.
export CXX="$(command -v ccache || true) $PS2DEV/ee/bin/mips64r5900el-ps2-elf-g++"
mkdir -p "$OUT/obj"
# newlib makes int32_t a long, which the engine (int and int32_t are one type to it) does not expect.
export CXXFLAGS="-std=gnu++20 -Os -G0 -ffunction-sections -fdata-sections -fwrapv -ffp-contract=off -D_EE -DSIMS_ENGLISH_ONLY \
 -Wno-builtin-macro-redefined -U__INT32_TYPE__ -D__INT32_TYPE__=int -U__UINT32_TYPE__ -D__UINT32_TYPE__=unsigned \
 -I. -Ips2/shim -I$PS2SDK/ee/include -I$PS2SDK/common/include -I$PS2SDK/ports/include -I$PS2DEV/gsKit/include \
 -include ps2/compat.hpp $EXTRA_CXXFLAGS"
# Built for size but for these, where the time goes (drawing, posing, picking, route search; in loading, sprite
# decoding, the archive and character indexes and UI pictures): docs/OPTIMIZATIONS.md has the measurements.
export FAST=" ps2/gs.cpp
    SimsSDL/LotRenderer.cpp SimsSDL/LotRenderer.LotPass.cpp SimsSDL/LotRenderer.GeometryAndGrid.cpp
    SimsSDL/Core/ScenePicking.cpp SimsSDL/Client/SimulationBridge.cpp
    SimsSimulation/AvatarSceneGeometry.Build.cpp SimsEngine/Character/Pose.cpp
    SimsEngine/Simulation/RouteExecutor.GoalsAndPathfinding.cpp SimsEngine/Formats/Sprite.cpp
    SimsEngine/Formats/FarArchive.cpp SimsEngine/Content/CharacterSearchPath.cpp SimsSDL/UI/UITexture.cpp ps2/pool_malloc.cpp "
FAST=$(echo $FAST)
FAST=" $FAST "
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
    extra="-Wl,--wrap=pthread_create -Wl,--wrap=_malloc_r -Wl,--wrap=readdir"  # readdir: ps2/vfs.cpp
    for call in free realloc calloc memalign malloc_usable_size; do  # ps2/pool_malloc.cpp
        extra="$extra -Wl,--wrap=_${call}_r"
    done
    for call in Open Close Read Write Lseek Ioctl Mkdir Rmdir Remove Dopen Dclose Dread Getstat; do
        extra="$extra -Wl,--wrap=fio$call"
    done
    # The desktop client, less its SDL_GPU device, OpenGL backend and window program.
    sources=$( common
        find SimsSDL -name '*.cpp' ! -name Program.cpp ! -name GPU.cpp ! -name GL1.cpp ! -name SpirvReflection.cpp
        ls ps2/client.cpp ps2/gpu.cpp ps2/gs.cpp ps2/vfs.cpp ps2/savestore.cpp ps2/memcard.cpp ps2/keyboard.cpp ps2/vu1.cpp ps2/overlay.cpp ps2/oom.cpp ps2/pool_malloc.cpp )
fi
# The client's code for the neighbourhood screens and for buy and build mode can leave memory (ps2/overlay.hpp).
export OVERLAY='^-'
if [ "$1" != load ]; then
    OVERLAY='SimsSimulation/(Neighborhood(Edits|Export)|HouseholdAppearance(Preview)?)\.cpp'
    OVERLAY="$OVERLAY|SimsSDL/UI/Original(Neighborhood|HouseholdCreation|FamilyPicker|OutfitPicker|Build|Buy)Overlay"
    OVERLAY="$OVERLAY|SimsSDL/UI/(OriginalCatalogPopup|RoofShapeIconArt)|SimsSDL/LiveController\.(Neighborhood|HouseholdAndOutfits)"
    OVERLAY="$OVERLAY|SimsSDL/LiveController\.(BuyBuild|Roofs|WallScaffold|BuildRefusals)"
    OVERLAY="$OVERLAY|SimsSDL/Core/(HouseholdCreation|NeighborhoodLogic|WallpaperBrush|TerrainBrushRequest)"
    OVERLAY="$OVERLAY|SimsEngine/World/\w*Tool|SimsSimulation/SimulationServer\.(BuildAndCatalog|WallPreview)"
    OVERLAY="$OVERLAY|SimsSimulation/(ObjectCatalog|\w*CatalogPage|SceneExporter\.(Ghosts|SceneGhosts))"
fi
mkdir -p "$OUT/obj/ovl"
object() {
    if echo "$1" | grep -qE "$OVERLAY"; then echo "$OUT/obj/ovl/$(echo "$1" | tr / _).o"
    else echo "$OUT/obj/$(echo "$1" | tr / _).o"; fi
}
# The overlay's objects come last, so that the linker keeps other objects' copies of what both have.
objects=$( echo "$sources" | grep -vE "$OVERLAY" | while read -r f; do object "$f"; done
           echo "$sources" | grep -E "$OVERLAY" | while read -r f; do object "$f"; done )
echo "$sources" |
    xargs -P "$(nproc)" -n 1 sh -c 'if echo "$0" | grep -qE "$OVERLAY"; then d=obj/ovl; else d=obj; fi
        o="$OUT/$d/$(echo "$0" | tr / _).o"
        # Rebuild when this script or anything the object was built from (-MMD, system headers aside) is newer.
        if [ -f "${o%.o}.d" ] && [ -f "$o" ] &&
            [ -z "$(find ps2/build.sh $(sed "s/^[^ ]*://; s/\\\\$//" "${o%.o}.d") -newer "$o" 2>&1)" ]; then exit 0; fi
        case "$FAST" in *" $0 "*) speed=-O2 ;; *) speed= ;; esac
        $CXX $CXXFLAGS $speed -MMD -c "$0" -o "$o"'
if [ "$1" != load ]; then  # the VU1 program
    "$PS2DEV/dvp/bin/dvp-as" ps2/vu1_avatar.vsm -o "$OUT/obj/vu1_avatar.o"
    objects="$objects $OUT/obj/vu1_avatar.o"
fi
linkfile=ps2/linkfile
if [ "$1" != load ]; then
    python3 -I ps2/overlay_gen.py "$OUT" "$linkfile" $objects
    linkfile="$OUT/linkfile"
    $CXX -G0 -c "$OUT/ovl.s" -o "$OUT/obj/ovl_stubs.o"
    objects="$objects $OUT/obj/ovl_stubs.o @$OUT/ovl.rsp"
fi
$CXX -G0 -T"$linkfile" -Wl,--gc-sections -Wl,--wrap=stat -Wl,--wrap=lstat $extra -o "$OUT/$name.elf" \
    $objects -L"$PS2SDK/ee/lib" -L"$PS2SDK/ports/lib" -L"$PS2DEV/gsKit/lib" -lgskit -ldmakit -lpad -lmouse -lkbd -lmc -ldebug -lz -latomic
"$PS2DEV/ee/bin/mips64r5900el-ps2-elf-size" "$OUT/$name.elf"
if [ "$1" != load ]; then  # make_iso.py puts this beside the program on the disc
    "$PS2DEV/ee/bin/mips64r5900el-ps2-elf-objcopy" -O binary --only-section=.ovl "$OUT/$name.elf" "$OUT/$name.elf.ovl"
fi
