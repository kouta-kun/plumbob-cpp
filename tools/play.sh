#!/bin/sh
# Plays the game with the C# client (needs dotnet) on the C++ simulation server.
# usage: play.sh GAME [SimsSDL options...]
set -eu
[ $# -ge 1 ] || { echo "usage: $0 GAME [SimsSDL options...]" >&2; exit 2; }
game=$1
shift
repo=$(cd "$(dirname "$0")/.." && pwd)
build=$repo/build-release

cmake -S "$repo" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release >/dev/null
ninja -C "$build" SimsSimulation
dotnet build "$repo/plumbob-upstream/native/SimsSDL" -c Release -v quiet -nologo

SIMS_CPP_SERVER=$build/SimsSimulation exec dotnet "$repo/plumbob-upstream/native/SimsSDL/bin/Release/net9.0/SimsSDL.dll" \
    --game "$game" --workspace "$repo" "$@"
