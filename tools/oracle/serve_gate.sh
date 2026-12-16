#!/bin/sh
# Phase-2 gate: the C# and C++ servers answer the same protocol scripts the same way.
# usage: serve_gate.sh GAME [OUT_DIR]
# Builds scratch copies of both servers with the wall-clock paused ticks switched off, which is the only
# source of run-to-run differences in what is compared. Needs dotnet, cmake, ninja and bwrap.
set -eu
game=$1
out=${2:-$(mktemp -d)}
repo=$(cd "$(dirname "$0")/../.." && pwd)
copy=$out/source
rm -rf "$copy"
mkdir -p "$copy"
(cd "$repo" && { git ls-files -co --exclude-standard -- . ":!plumbob-upstream"; git -C plumbob-upstream ls-files native | sed "s|^|plumbob-upstream/|"; } | tar -cf - -T -) | tar -xf - -C "$copy"

# Each file has exactly one idle paused tick; stop if that changes.
for file in "$copy/plumbob-upstream/native/SimsSimulation/SimulationServer.cs" "$copy/SimsSimulation/SimulationServer.cpp"; do
    [ "$(grep -c 'AdvancePausedTick();$' "$file")" = 1 ] || { echo "no single paused tick in $file" >&2; exit 1; }
    sed -i 's/AdvancePausedTick();$/{ }/' "$file"
done

dotnet build "$copy/plumbob-upstream/native/SimsSimulation" -c Release -o "$out/csharp" >"$out/csharp-build.log"
cmake -S "$copy" -B "$out/cpp" -G Ninja >"$out/cpp-build.log"
ninja -C "$out/cpp" SimsSimulation >>"$out/cpp-build.log"

status=0
for script in "$repo"/tools/oracle/serve_script*.jsonl; do
    name=$(basename "$script" .jsonl)
    echo "== $name"
    python3 -I "$repo/tools/oracle/serve_replay.py" "$game" "$out/$name" "$out/csharp/SimsSimulation.dll" \
        "$out/cpp/SimsSimulation" "$script" >"$out/$name.log" || status=1
    tail -1 "$out/$name.log"
done
echo "logs and answers: $out"
exit $status
