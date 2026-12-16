#!/bin/sh
# compare-client.sh HOUSE SCRIPT SPEED OUTDIR [extra options for both clients]
# Runs one input script on the C++ client and on the C# client (with the C++ server) and compares the shots.
# HOUSE - starts both at the neighborhood screen.
# REPO is the tree whose C++ build is tested; CSHARP the tree holding the built C# client.
set -e
REPO=$(cd "$(dirname "$0")/.." && pwd)
CSHARP=${CSHARP:-$REPO}
GAME=${GAME:-/srv/files/Games/The Sims Legacy Collection}
HOUSE=$1 SCRIPT=$(realpath "$2") SPEED=$3 OUT=$(realpath -m "$4"); shift 4
export SDL_AUDIODRIVER=dummy
# The C++ client draws the game's own lot pictures on the map.
export SIMS_CLASSIC_LOT_THUMBNAILS=1
if [ "$HOUSE" = - ]; then HOUSE_ARG=; else HOUSE_ARG="--house $HOUSE"; fi
rm -rf "$OUT"; mkdir -p "$OUT/cpp" "$OUT/cs" "$OUT/ws-cs/Settings"
# The C++ client has only the bitmap interface, so the C# one is set to draw it too.
printf '{"schemaVersion":2,"sharpText":false}\n' >"$OUT/ws-cs/Settings/options.json"
run() { timeout 300 xvfb-run -a -s "-screen 0 1280x960x24" bwrap --dev-bind / / --ro-bind "$GAME" "$GAME" "$@"; }
(cd "$OUT/cpp" && run "$REPO/build-release/SimsSDL" --game "$GAME" --workspace "$OUT/ws-cpp" $HOUSE_ARG \
    --speed "$SPEED" --no-edgescroll --no-autocenter --script "$SCRIPT" "$@" >../cpp.log 2>&1) || echo "cpp failed, see $OUT/cpp.log"
(cd "$OUT/cs" && SIMS_CPP_SERVER="$REPO/build-release/SimsSimulation" run dotnet \
    "$CSHARP/plumbob-upstream/native/SimsSDL/bin/Release/net9.0/SimsSDL.dll" --game "$GAME" --workspace "$CSHARP" \
    --data-root "$OUT/ws-cs" $HOUSE_ARG --speed "$SPEED" --no-audio --no-edgescroll --no-autocenter --script "$SCRIPT" "$@" \
    >../cs.log 2>&1) || echo "cs failed, see $OUT/cs.log"
for f in "$OUT"/cpp/*.png; do
    n=${f##*/}
    printf '%s ' "$n"
    python3 -I "$REPO/tools/compare-png.py" "$f" "$OUT/cs/$n" "$OUT/diff-$n" 2>&1 | tail -1
done
