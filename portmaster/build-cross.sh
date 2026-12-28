#!/bin/bash
# The same package as build.sh, compiled by this machine's Clang against an arm64 bullseye sysroot.
# Needs clang, lld, llvm, cmake, ninja, git, curl and zip. Docker (with buildx and QEMU for arm64) is only used
# the first time, to make the sysroot.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
export SYSROOT=${SYSROOT:-$HERE/work/sysroot}
if [ ! -f "$SYSROOT/usr/include/fmt/format.h" ]; then
  rm -rf "$SYSROOT"
  docker buildx build -f "$HERE/Dockerfile.sysroot" --output "type=local,dest=$SYSROOT" "$HERE/port"
fi
exec "$HERE/build.sh"
