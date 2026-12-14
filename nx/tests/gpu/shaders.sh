#!/bin/bash
# Compiles every shader play.sh saved (work/gpu/spv) into work/gpu/shaders.bin, the file the Switch build looks for.
# Shaders that are in it already are left alone. The GLSL goes to work/gpu/glsl, uam's messages to work/gpu/uam.txt.
cd "$(dirname "$0")/../../.." || exit 1
export TMPDIR=$PWD/work/tmp # /tmp can be small
mkdir -p "$TMPDIR"
UAM=$PWD/work/uam SC=work/SPIRV-Cross OUT=work/gpu
mkdir -p $OUT/obj $OUT/glsl $OUT/parts
for s in spirv_cross spirv_cfg spirv_cross_parsed_ir spirv_parser spirv_glsl; do
    [ -f $OUT/obj/$s.o ] || clang++-21 -std=c++17 -O2 -fPIC -c $SC/$s.cpp -o $OUT/obj/$s.o &
done; wait
clang++-21 -std=c++20 -O1 -g -I $SC -I "$UAM/source" nx/tests/gpu/shaders.cpp nx/dkvk/{spirv_glsl,shader_cache,compiler}.cpp $OUT/obj/*.o \
    "$UAM/build-host/libuam.a" -lpthread -o $OUT/shaders || exit 1

# uam works on one shader at a time, so each core gets its own program and its own part of the file
rm -f $OUT/parts/*
jobs=$(nproc)
files=("${@:-$OUT/spv}"/*.spv)
for ((j = 0; j < jobs; ++j)); do
    part=()
    for ((i = j; i < ${#files[@]}; i += jobs)); do part+=("${files[i]}"); done
    [ ${#part[@]} = 0 ] && continue
    [ -f $OUT/shaders.bin ] && cp $OUT/shaders.bin $OUT/parts/$j.bin
    $OUT/shaders $OUT/parts/$j.bin $OUT/glsl "${part[@]}" 2> $OUT/parts/$j.txt &
done; wait
cat $OUT/parts/*.txt > $OUT/uam.txt
old=16 # the header
[ -f $OUT/shaders.bin ] && old=$(stat -c %s $OUT/shaders.bin) || head -c 16 $OUT/parts/0.bin > $OUT/shaders.bin
for f in $OUT/parts/*.bin; do tail -c +$((old + 1)) "$f" >> $OUT/shaders.bin; done
ls -l $OUT/shaders.bin
