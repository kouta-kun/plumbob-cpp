#!/usr/bin/env bash
# Runs the C# oracle and the C++ dump over the same input and reports any difference.
#   tools/oracle/compare.sh [game-folder]     (default: $SIMS_GAME_DIR)
# Modes run in parallel, JOBS at a time (default 6). ONLY="lotscene roofs" runs just those, and
# SKIP="sound audio" leaves those out: they are slow, and only needed after changes to the sound code (audio runs sound
# first, so skip them together). Outputs that match are deleted; those that differ stay in OUT_DIR.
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

jobs_max="${JOBS:-6}"
rm -f "$out/failed"

# compare <name> <args...>: "{side}" in an argument becomes csharp or cpp, so each side gets its own work directory.
compare() {
  local name="$1" start=$SECONDS
  shift
  if ! dotnet "$oracle" "${@//\{side\}/csharp}" >"$out/$name.csharp" ||
     ! "$build/sims_dump" "${@//\{side\}/cpp}" >"$out/$name.cpp"; then
    echo "$name: FAILED to run"
    touch "$out/failed"
  elif cmp -s "$out/$name.csharp" "$out/$name.cpp"; then
    echo "$name: identical ($(wc -l <"$out/$name.cpp") lines, $((SECONDS - start)) s)"
    local argument
    for argument in "$@"; do
      if [[ "$argument" == *"{side}"* ]]; then rm -rf "${argument//\{side\}/csharp}" "${argument//\{side\}/cpp}"; fi
    done
    rm -f "$out/$name.csharp" "$out/$name.cpp"
  else
    echo "$name: DIFFERENT, see $out/$name.{csharp,cpp} ($((SECONDS - start)) s)"
    diff "$out/$name.csharp" "$out/$name.cpp" | head -10 | cut -c1-200 || true
    touch "$out/failed"
  fi
}
wanted() { [[ (-z "${ONLY:-}" || " $ONLY " == *" $1 "*) && " ${SKIP:-} " != *" $1 "* ]]; }
throttle() { while (($(jobs -rp | wc -l) >= jobs_max)); do wait -n || true; done; }
check() {
  wanted "$1" || return 0
  throttle
  compare "$@" &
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
  check lotscene lotscene "$game" "$out/lotwork-{side}"
  check roofs roofs "$game"
  check sim sim "$game"
  check anim anim "$game"
  check avatar avatar "$game"
  check bootstrap bootstrap "$game"
  check catalogart catalogart "$game"
  check catalogpages catalogpages "$game" "$out/pages-{side}"
  check appearance appearance "$game" "$out/appearancework-{side}"
  check panels panels "$game" "$out/panels-{side}"
  check profiles profiles "$game" "$out/profiles-{side}"
  check neighborhood neighborhood "$game" "$out/nbhd-{side}"
  # audio uses the names the sound run writes.
  if wanted sound || wanted audio; then
    throttle
    {
      compare sound sound "$game" "$out/session-{side}" "$out/sound.names"
      if wanted audio; then compare audio audio "$game" "$out/audio-{side}" "$out/sound.names"; fi
    } &
  fi
fi
wait
[[ ! -e "$out/failed" ]]
