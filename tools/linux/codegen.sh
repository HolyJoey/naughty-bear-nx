#!/bin/bash
# Linux form of tools/codegen.ps1: runs the code generator over app/renut_manifest.toml into app/generated.
# codegen.sh [rexglue binary] ; log in out/codegen.log
root=$(cd "$(dirname "$0")/../.." && pwd)
rexglue=${1:-$root/sdk/out/linux-amd64/Release/rexglue}
mkdir -p "$root/out"
export REXGLUE_DUMP_IMAGE=$root/out/renut_image.bin
cd "$root/app" || exit 1
"$rexglue" codegen --ignore-stamp renut_manifest.toml > "$root/out/codegen.log" 2>&1
code=$?
tail -4 "$root/out/codegen.log"
exit $code
