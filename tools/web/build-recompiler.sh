#!/bin/sh
# The base's recompiler as WebAssembly (tools/web/recompiler), in work/recompiler-web. Needs a build folder of sdk/ (SDK_BUILD:
# its version.h and embedded templates) and Emscripten 6.0.11 (EMSDK, default work/emsdk-dl/emsdk).
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
EMSDK=${EMSDK:-$ROOT/work/emsdk-dl/emsdk}
export EM_CONFIG="$EMSDK/.emscripten"
F="-ffile-prefix-map=$ROOT/="
"$EMSDK/upstream/emscripten/emcmake" cmake -G Ninja -S "$ROOT/tools/web/recompiler" -B "$ROOT/work/recompiler-web" \
  -DCMAKE_BUILD_TYPE=Release "-DCMAKE_C_FLAGS=$F" "-DCMAKE_CXX_FLAGS=$F" "-DSDK_BUILD=${SDK_BUILD:-$ROOT/sdk/out/build/kit}"
ninja -C "$ROOT/work/recompiler-web"
