#!/bin/bash
# Linux form of tools/build_pc.bat: builds the PC version (app/out/pc/renut) with Renut on Vulkan.
# build_pc.sh [extra cmake --build args]; env BUILD_DIR, JOBS, RENUT (ON), CMAKE_EXTRA
root=$(cd "$(dirname "$0")/../.." && pwd)
export TMPDIR=${TMPDIR:-$root/out/tmp}; mkdir -p "$TMPDIR"
build=${BUILD_DIR:-$root/app/out/pc}
if [ ! -f "$root/app/generated/rexglue.cmake" ]; then
  echo "build_pc: no app/generated/rexglue.cmake: running the code generator and post_codegen first"
  bash "$root/tools/linux/codegen.sh" && python3 "$root/tools/post_codegen.py" || exit 1
fi
if [ ! -f "$build/CMakeCache.txt" ]; then
  CC=clang-21 CXX=clang++-21 cmake -S "$root/app" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DREXGLUE_ENABLE_TRACY=OFF -DREXGLUE_USE_D3D12=OFF -DREXGLUE_USE_VULKAN=ON "-DREXSDK_DIR=$root/sdk" \
    -DBANJO_RENUT_RENDERER=${RENUT:-ON} -DSDL_X11_XSCRNSAVER=OFF -DSDL_X11_XTEST=OFF \
    "-DCMAKE_C_FLAGS=-march=x86-64-v2" "-DCMAKE_CXX_FLAGS=-march=x86-64-v2" \
    -DBANJO_GLSLANG_VALIDATOR=/usr/bin/glslangValidator $CMAKE_EXTRA || exit 1
fi
cmake --build "$build" -j ${JOBS:-12} "$@"
