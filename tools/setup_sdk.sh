#!/usr/bin/env bash
# Gets the recompiler toolkit (rexglue-SDK) at a fixed version and builds it for Linux x86-64.
# Everything lands in work/ (git-ignored). Needs no root.
#
# Needs: git, cmake 3.25+, ninja, clang and lld 20 or newer, and the X11, Wayland and audio dev packages of SDL3.
set -euo pipefail

SDK_TAG=v0.15.0
SDK_COMMIT=0a5135fadf3befbf7782a7417cef68c730c5b443

root=$(cd "$(dirname "$0")/.." && pwd)
work=$root/work
sdk=$work/rexglue-sdk
mkdir -p "$work"

# Newest versioned clang that comes with its lld
for v in 23 22 21 20; do
    if command -v "clang++-$v" >/dev/null && command -v "ld.lld-$v" >/dev/null; then clang=$v; break; fi
done
: "${clang:?install clang and lld 20 or newer}"

if [ ! -d "$sdk" ]; then
    git clone --branch "$SDK_TAG" --recursive --shallow-submodules https://github.com/rexglue/rexglue-sdk "$sdk"
fi
have=$(git -C "$sdk" rev-parse HEAD)
[ "$have" = "$SDK_COMMIT" ] || { echo "rexglue-sdk is at $have, expected $SDK_COMMIT" >&2; exit 1; }

link_flags=()
# libx11-xcb-dev is easy to miss: without it, unpack it into work/ (Debian, Ubuntu)
if ! pkg-config --exists x11-xcb; then
    deps=$work/hostdeps
    lib=$deps/usr/lib/x86_64-linux-gnu
    if [ ! -e "$lib/pkgconfig/x11-xcb.pc" ]; then
        mkdir -p "$work/debs"
        (cd "$work/debs" && apt-get download libx11-xcb-dev)
        dpkg -x "$work"/debs/libx11-xcb-dev_*.deb "$deps"
        sed -i "s|^prefix=.*|prefix=$deps/usr|" "$lib/pkgconfig/x11-xcb.pc"
        ln -sf /usr/lib/x86_64-linux-gnu/libX11-xcb.so.1 "$lib/libX11-xcb.so"
    fi
    export PKG_CONFIG_PATH=$lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}
    # The SDK links it by name only, so the linker has to know the folder
    link_flags=(-DCMAKE_SHARED_LINKER_FLAGS="-L$lib" -DCMAKE_EXE_LINKER_FLAGS="-L$lib")
fi

cd "$sdk"
cmake --preset linux-amd64 \
    -DCMAKE_C_COMPILER="clang-$clang" -DCMAKE_CXX_COMPILER="clang++-$clang" \
    -DREXGLUE_LLD="$(command -v "ld.lld-$clang")" \
    -DSDL_X11_XSCRNSAVER=OFF -DSDL_X11_XTEST=OFF "${link_flags[@]}"
cmake --build out/build/linux-amd64 --config Release --target install -j "${JOBS:-$(nproc)}"
"$sdk/out/install/linux-amd64/bin/rexglue" --help >/dev/null
echo "rexglue: $sdk/out/install/linux-amd64/bin/rexglue"
