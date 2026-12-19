#!/bin/bash
# Linux form of tools/switch_shaders.ps1 (the everyday shader package app/out/renut_switch from out/renut_shader_dump).
# switch_shaders.sh [--no-centroid]; env PC_BUILD (default app/out/pc).
set -e
root=$(cd "$(dirname "$0")/../.." && pwd)
pc=${PC_BUILD:-$root/app/out/pc}
exe=$pc/xenos_recomp/build/XenosRecomp/XenosRecomp
common=$root/app/thirdparty/reblue-XenosRecomp/XenosRecomp/shader_common.h
dump=$root/out/renut_shader_dump
work=$root/out/deko3d_shaders; pkg=app/out/renut_switch
if [ "$1" = --no-centroid ]; then work=$root/out/deko3d_shaders_nocentroid; pkg=app/out/renut_switch_nocentroid; export BANJO_CENTROID=0; else unset BANJO_CENTROID; fi
[ -x "$exe" ] || { echo "no $exe: build the PC app with Renut first"; exit 1; }
early=$work/early_alpha_hlsl; spirv=$work/spirv
rm -rf "$early" "$spirv"; mkdir -p "$early" "$spirv"
export LD_LIBRARY_PATH="$root/app/thirdparty/reblue-XenosRecomp/thirdparty/dxc-bin/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
BANJO_HLSL_DUMP_ONLY=1 "$exe" "$dump" "$work/early_alpha_pass1.cpp" "$common" "$early"
python3 "$root/tools/renut_early_alpha.py" "$early"
python3 "$root/tools/pgr3_no_fallthrough.py" "$early" --hash-file "$root/tools/pgr3_no_fallthrough_hashes.txt"
BANJO_HLSL_OVERRIDE=$early BANJO_DEKO3D_SPIRV_DIR=$spirv "$exe" "$dump" "$work/shader_cache_deko3d.cpp" "$common"
cd "$root"
python3 tools/deko3d_shaders.py --spirv "$spirv" --out "$work"
python3 tools/deko3d_glsl_opt.py --in "$work/glsl" --out "$work/glsl_opt"
python3 tools/deko3d_shader_package.py --glsl "$work/glsl_opt" --out "$pkg"
[ "$1" = --no-centroid ] || python3 tools/renut_switch_shader_cache.py --pc "$pc"
ls -la "$pkg"
