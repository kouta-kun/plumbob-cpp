#!/usr/bin/env bash
# Lists the C# files changed since the commit the C++ port matches, with each one's C++ counterpart.
#   tools/upstream_diff.sh [NEW]       (default: the submodule's HEAD)
# To see one file's change:  git -C plumbob-upstream diff $(cat UPSTREAM_COMMIT) NEW -- native/...
# After porting everything listed, write NEW's full hash to UPSTREAM_COMMIT.
set -euo pipefail
cd "$(git -C "$(dirname "$0")" rev-parse --show-toplevel)"
base="$(cat UPSTREAM_COMMIT)"
new="${1:-HEAD}"

git -C plumbob-upstream diff --numstat --no-renames "$base" "$new" -- native | while IFS=$'\t' read -r added removed path; do
  [[ "$path" == *.cs ]] || { echo "other      +$added -$removed $path"; continue; }
  stem="${path#native/}"
  stem="${stem%.cs}"
  if [[ -f "$stem.cpp" || -f "$stem.hpp" ]]; then state="PORT"; else state="not-ported"; fi
  printf '%-10s +%s -%s %s\n' "$state" "$added" "$removed" "$path"
done
