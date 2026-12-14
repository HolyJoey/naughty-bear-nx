#!/bin/bash
# Runs the PC build with its GPU presented as the Switch's, saving every shader in work/gpu/spv.
# With DKVK=1 it runs over dkvk itself and a stand-in for deko3d: no picture, but every call is checked.
# play.sh [more settings]
cd "$(dirname "$0")/../../.." || exit 1
export TMPDIR=$PWD/work/tmp # /tmp can be small
mkdir -p "$TMPDIR"
VK=work/rexglue-sdk/thirdparty/Vulkan-Headers/include
if [ -n "$DKVK" ]; then
    lib=$PWD/work/gpu/dkvk-lib
    mkdir -p "$lib"
    clang++-21 -std=c++20 -O1 -g -fPIC -shared -Wall -Wno-missing-field-initializers -I $VK -I work/SPIRV-Cross -I work/uam/source \
        -idirafter work/devkitpro/libnx/include nx/tests/gpu/deko3d_standin.cpp nx/dkvk/*.cpp work/gpu/obj/*.o \
        work/uam/build-host/libuam.a -Wl,-Bsymbolic -lpthread -o "$lib/libvulkan.so.1" || exit 1
    export DKVK_SHADERS=$PWD/work/gpu/shaders.bin DKVK_NEW_SHADERS=$PWD/work/gpu/new-shaders.bin
else
    lib=$PWD/work/gpu/lib
    mkdir -p "$lib" work/gpu/spv
    clang++-21 -std=c++20 -O1 -fPIC -shared -fvisibility=hidden -I $VK -DVK_NO_PROTOTYPES nx/tests/gpu/filter.cpp -o "$lib/libvulkan.so.1" || exit 1
    export DKVK_DUMP=$PWD/work/gpu/spv
fi
export LD_LIBRARY_PATH=$lib
exec work/start.sh "$@"
