#!/usr/bin/env bash
# Prepares the Switch build in work/: the toolchain from the devkitPro image, and a copy of the SDK with our patches.
# Run tools/setup_sdk.sh first.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
work=$root/work

if [ ! -d "$work/devkitpro/devkitA64" ]; then
    mkdir -p "$work/devkitpro"
    podman run --rm docker.io/devkitpro/devkita64 tar -C /opt/devkitpro -cf - devkitA64 libnx portlibs/switch tools |
        tar -C "$work/devkitpro" -xf -
fi
if [ ! -d "$work/rexglue-nx" ]; then
    git -C "$work/rexglue-sdk" worktree add --detach "$work/rexglue-nx" HEAD
    for patch in "$root"/nx/patches/*.patch; do git -C "$work/rexglue-nx" apply "$patch"; done
fi
export DEVKITPRO=$work/devkitpro
cmake -S "$root/nx" -B "$work/build-nx" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$root/nx/cmake/switch-clang.cmake"
cmake --build "$work/build-nx"
