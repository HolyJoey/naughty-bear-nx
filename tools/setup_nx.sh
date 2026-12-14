#!/usr/bin/env bash
# Prepares the Switch build in work/: the toolchain from the devkitPro image, and a copy of the SDK with our patches.
# Run tools/setup_sdk.sh first.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
work=$root/work
export TMPDIR=$work/tmp # /tmp can be small
mkdir -p "$TMPDIR"

if [ ! -d "$work/devkitpro/devkitA64" ]; then
    mkdir -p "$work/devkitpro"
    podman run --rm docker.io/devkitpro/devkita64 tar -C /opt/devkitpro -cf - devkitA64 libnx portlibs/switch tools |
        tar -C "$work/devkitpro" -xf -
fi
if [ ! -d "$work/rexglue-nx" ]; then
    git -C "$work/rexglue-sdk" worktree add --detach "$work/rexglue-nx" HEAD
    git -C "$work/rexglue-nx" apply "$root/nx/patches/rexglue-switch.patch"
fi
export DEVKITPRO=$work/devkitpro

# For dkvk: SPIRV-Cross, and uam as a library. The PC's uam makes the file of finished shaders (nx/tests/gpu/shaders.sh).
# uam's build needs meson, bison, flex and Python's mako.
if [ ! -d "$work/SPIRV-Cross" ]; then
    git clone https://github.com/KhronosGroup/SPIRV-Cross.git "$work/SPIRV-Cross"
    git -C "$work/SPIRV-Cross" checkout --detach 57e4efcc84112abcd426dc5ec248b5339bee04f2
fi
if [ ! -d "$work/uam" ]; then
    git clone https://github.com/devkitPro/uam.git "$work/uam"
    git -C "$work/uam" checkout --detach 5a5afc2bae8b55409ab36ba45be63fcb73f68993
    git -C "$work/uam" apply "$root/nx/patches/uam.patch"
fi
if [ ! -d "$work/uam/build-nx" ]; then
    sed "s#@DEVKITPRO@#$DEVKITPRO#g" "$root/nx/cmake/uam-switch.cross" > "$work/uam-switch.cross"
    meson setup "$work/uam/build-nx" "$work/uam" --cross-file "$work/uam-switch.cross"
fi
[ -d "$work/uam/build-host" ] || meson setup "$work/uam/build-host" "$work/uam"
ninja -C "$work/uam/build-nx" libuam.a
ninja -C "$work/uam/build-host" libuam.a

cmake -S "$root/nx" -B "$work/build-nx" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$root/nx/cmake/switch-clang.cmake"
cmake --build "$work/build-nx"
