#!/usr/bin/env bash
# Builds work/nxtest/libnxunder.so: the Switch memory and thread code with PC stand-ins for the kernel. Start the PC
# build with LD_PRELOAD set to it, and the real game runs on them.
set -eu
T=$(dirname "$(realpath "$0")"); P=$T/../../..
mkdir -p "$P/work/nxtest"
cd "$P/work/rexglue-nx"
common="-std=c++23 -stdlib=${STDLIB:-libstdc++} -g -O2 -fPIC -DSPDLOG_USE_STD_FORMAT -I$T/../shim -Iinclude -Isrc $(for d in thirdparty/*/include; do echo -I$d; done)"
objects=
for part in ${PARTS:-memory threading}; do
  extra=; [ $part = memory ] && extra="-DSHARED_HEAP -include cstdlib -include filesystem -include memory -include map -include vector"
  clang++-21 $common $extra -c "$P/nx/platform/${part}_nx.cpp" -o "$P/work/nxtest/$part.o"
  objects="$objects $P/work/nxtest/$part.o"
done
clang++-21 -shared -stdlib=${STDLIB:-libstdc++} -o "$P/work/nxtest/libnxunder.so" $objects -Wl,--allow-shlib-undefined
