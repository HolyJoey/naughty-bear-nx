#!/bin/sh
# The shader translator for the browser and the scripts, in work/shader-tools: ChanseyIsTheBest's web installer for ports of
# the ultimate base (GPL-3.0: the translator, DXC, SPIRV-Cross, Python and its own passes in WebAssembly), at one commit,
# with this repository's own shader tools and a translator built from this repository (it knows an input of the vertex
# shaders that the installer's doesn't: RENUT_VERTEX_INPUT_BLENDINDICES1). EMSDK: a folder with Emscripten 6.0.11
# (default work/emsdk-dl/emsdk; https://github.com/emscripten-core/emsdk).
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
COMMIT=3f1aa30
OUT=$ROOT/work/shader-tools
SOURCE=${INSTALLER:-https://github.com/ChanseyIsTheBest/renut_nx_ultimate_installer}
rm -rf "$OUT"
git clone -q "$SOURCE" "$OUT"
git -C "$OUT" checkout -q "$COMMIT"
python3 "$OUT/tools/sync_from_base.py" --base "$ROOT"
EMCC_CFLAGS="-ffile-prefix-map=$ROOT/=" EMSDK=${EMSDK:-$ROOT/work/emsdk-dl/emsdk} BANJO_NX="$ROOT" bash "$OUT/wasm/src/translator/build_wasm_translator.sh" 2>&1 | tail -2
# uam, the Switch's shader compiler, from this repository's own sources: the console's shaders byte for byte
EMCC_CFLAGS="-ffile-prefix-map=$ROOT/=" EMSDK=${EMSDK:-$ROOT/work/emsdk-dl/emsdk} BANJO_NX="$ROOT" CMAKE_BIN=${CMAKE_BIN:-/usr/bin} bash "$OUT/wasm/src/uam/build_wasm_uam.sh" 2>&1 | tail -2
rm -rf "$OUT/wasm/src/uam/build"
rm -rf "$OUT/.git"
