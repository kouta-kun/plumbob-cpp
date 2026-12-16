#!/usr/bin/env bash
# Runs the C# oracle and the C++ dump over the same input and reports any difference.
#   tools/oracle/compare.sh [game-folder]     (default: $SIMS_GAME_DIR)
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
cpp="$here/../.."
game="${1:-${SIMS_GAME_DIR:-}}"
build="${BUILD_DIR:-$cpp/build-release}"
out="${OUT_DIR:-$(mktemp -d)}"
mkdir -p "$out"

cmake -S "$cpp" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$build" --target sims_dump >/dev/null
dotnet build "$here/oracle.csproj" -c Release --nologo -v quiet >/dev/null
oracle="$here/bin/Release/net9.0/SimsEngine.Tests.dll"

status=0
check() {
  local name="$1"
  shift
  dotnet "$oracle" "$@" >"$out/$name.csharp"
  "$build/sims_dump" "$@" >"$out/$name.cpp"
  if cmp -s "$out/$name.csharp" "$out/$name.cpp"; then
    echo "$name: identical ($(wc -l <"$out/$name.cpp") lines)"
  else
    echo "$name: DIFFERENT, see $out/$name.{csharp,cpp}"
    diff "$out/$name.csharp" "$out/$name.cpp" | head -10 | cut -c1-200 || true
    status=1
  fi
}
check text text
check sort sort
check leaf leaf
check scene scene
check foundations foundations
check roofs-images roofs-images
if [[ -n "$game" ]]; then
  check game game "$game"
  check lots lots "$game"
  check content content "$game"
  check world world "$game"
  check cutaway cutaway "$game"
  check spriteparts spriteparts "$game"
  check voxel voxel "$game"
  check shelter shelter "$game"
  check lotscene lotscene "$game" "$out/lotwork"
  check roofs roofs "$game"
  check sim sim "$game"
  check anim anim "$game"
  check avatar avatar "$game"
  check bootstrap bootstrap "$game"
  check catalogart catalogart "$game"
  # Both sides write the same content-named pictures, each into its own fresh directory.
  dotnet "$oracle" catalogpages "$game" "$out/pages-csharp" >"$out/catalogpages.csharp"
  "$build/sims_dump" catalogpages "$game" "$out/pages-cpp" >"$out/catalogpages.cpp"
  if cmp -s "$out/catalogpages.csharp" "$out/catalogpages.cpp"; then
    echo "catalogpages: identical ($(wc -l <"$out/catalogpages.cpp") lines)"
  else
    echo "catalogpages: DIFFERENT, see $out/catalogpages.{csharp,cpp}"
    status=1
  fi
  rm -rf "$out/pages-csharp" "$out/pages-cpp"
  check appearance appearance "$game" "$out/appearancework"
  dotnet "$oracle" panels "$game" "$out/panels-csharp" >"$out/panels.csharp"
  "$build/sims_dump" panels "$game" "$out/panels-cpp" >"$out/panels.cpp"
  if cmp -s "$out/panels.csharp" "$out/panels.cpp"; then
    echo "panels: identical ($(wc -l <"$out/panels.cpp") lines)"
  else
    echo "panels: DIFFERENT, see $out/panels.{csharp,cpp}"
    status=1
  fi
  rm -rf "$out/panels-csharp" "$out/panels-cpp"
  # Each side decodes into its own directory; the C# run also writes the list of names both use.
  dotnet "$oracle" sound "$game" "$out/session-csharp" "$out/sound.names" >"$out/sound.csharp"
  "$build/sims_dump" sound "$game" "$out/session-cpp" "$out/sound.names" >"$out/sound.cpp"
  if cmp -s "$out/sound.csharp" "$out/sound.cpp"; then
    echo "sound: identical ($(wc -l <"$out/sound.cpp") lines)"
  else
    echo "sound: DIFFERENT, see $out/sound.{csharp,cpp}"
    diff "$out/sound.csharp" "$out/sound.cpp" | head -10 | cut -c1-200 || true
    status=1
  fi
  rm -rf "$out/session-csharp" "$out/session-cpp"
  dotnet "$oracle" profiles "$game" "$out/profiles-csharp" >"$out/profiles.csharp"
  "$build/sims_dump" profiles "$game" "$out/profiles-cpp" >"$out/profiles.cpp"
  if cmp -s "$out/profiles.csharp" "$out/profiles.cpp"; then
    echo "profiles: identical ($(wc -l <"$out/profiles.cpp") lines)"
  else
    echo "profiles: DIFFERENT, see $out/profiles.{csharp,cpp}"
    status=1
  fi
  rm -rf "$out/profiles-csharp" "$out/profiles-cpp"
  dotnet "$oracle" neighborhood "$game" "$out/nbhd-csharp" >"$out/neighborhood.csharp"
  "$build/sims_dump" neighborhood "$game" "$out/nbhd-cpp" >"$out/neighborhood.cpp"
  if cmp -s "$out/neighborhood.csharp" "$out/neighborhood.cpp"; then
    echo "neighborhood: identical ($(wc -l <"$out/neighborhood.cpp") lines)"
  else
    echo "neighborhood: DIFFERENT, see $out/neighborhood.{csharp,cpp}"
    status=1
  fi
  rm -rf "$out/nbhd-csharp" "$out/nbhd-cpp"
  # Uses the names the sound run wrote.
  dotnet "$oracle" audio "$game" "$out/audio-csharp" "$out/sound.names" >"$out/audio.csharp"
  "$build/sims_dump" audio "$game" "$out/audio-cpp" "$out/sound.names" >"$out/audio.cpp"
  if cmp -s "$out/audio.csharp" "$out/audio.cpp"; then
    echo "audio: identical ($(wc -l <"$out/audio.cpp") lines)"
  else
    echo "audio: DIFFERENT, see $out/audio.{csharp,cpp}"
    status=1
  fi
  rm -rf "$out/audio-csharp" "$out/audio-cpp"
fi
exit $status
