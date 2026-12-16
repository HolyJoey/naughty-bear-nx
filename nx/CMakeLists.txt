# Naughty Bear NX for the Switch: the runtime (rexglue-SDK) and the recompiled game in one program.
cmake_minimum_required(VERSION 3.25)
project(naughty-bear-nx LANGUAGES C CXX ASM)

set(REXSDK "${CMAKE_CURRENT_SOURCE_DIR}/../work/rexglue-nx" CACHE PATH "rexglue-SDK with nx/patches applied")
set(REXSDK_THIRDPARTY "${CMAKE_CURRENT_SOURCE_DIR}/../work/rexglue-sdk/thirdparty" CACHE PATH "Its submodules")
set(GAME_CODE "${CMAKE_CURRENT_SOURCE_DIR}/../pc" CACHE PATH "Project with generated/default")

# Without the Switch toolchain this builds tests/static: the same program for the PC
if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(ON_PC ON)
    set(SDK_BUILD "${CMAKE_CURRENT_SOURCE_DIR}/../work/rexglue-sdk/out/linux-amd64/Release" CACHE PATH "PC build of the SDK")
    set(GAME_OBJECTS "${CMAKE_CURRENT_SOURCE_DIR}/../work/build-pc/CMakeFiles" CACHE PATH "The recompiled game's object files for the PC")
endif ()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if (NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif ()
set(CMAKE_CXX_FLAGS_RELEASE "-O2 -DNDEBUG")
set(CMAKE_C_FLAGS_RELEASE "-O2 -DNDEBUG")

# PGO, from counts of where the game spends its time. NX_PROFILE=generate makes a PC build that counts (tools/pgo.sh),
# NX_PROFILE=<file.profdata> uses the counts. Both compile the same sources, so the PC's counts fit the Switch's code
# wherever the two compile to the same thing; Clang leaves out the rest.
set(NX_PROFILE "" CACHE STRING "generate, or a .profdata file")
if (NX_PROFILE STREQUAL "generate")
    add_compile_options($<$<COMPILE_LANGUAGE:C,CXX>:-fprofile-instr-generate>)
    add_link_options(-fprofile-instr-generate)
elseif (NX_PROFILE)
    add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:-fprofile-instr-use=${NX_PROFILE};-Wno-profile-instr-unprofiled;-Wno-profile-instr-out-of-date;-Wno-profile-instr-missing>")
endif ()

# LTO for the Switch, optimizing across files: see the end of this file
option(NX_LTO "Optimize across files (ThinLTO)" OFF)
if (NX_LTO AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_compile_options($<$<COMPILE_LANGUAGE:C,CXX>:-flto=thin>)
endif ()

# No folder names of this computer in the program
get_filename_component(_root ${CMAKE_CURRENT_SOURCE_DIR}/.. ABSOLUTE)
add_compile_options(-ffile-prefix-map=${_root}/=)

# version.h and the build stamp, made the way the SDK does
file(STRINGS ${REXSDK}/CMakeLists.txt _v REGEX "^ *VERSION +[0-9.]+" LIMIT_COUNT 1)
set(REXGLUE_FULL_VERSION 0.15.0)
set(REXGLUE_NUMERIC_VERSION 0.15.0)
set(REXGLUE_FLOOR_VERSION 0.15.0)
set(REXGLUE_DERIVED_MAJOR 0)
set(REXGLUE_DERIVED_MINOR 15)
set(REXGLUE_DERIVED_PATCH 0)
set(REXGLUE_DERIVED_TWEAK 0)
set(REXGLUE_VERSION_CHANNEL release)
set(REXGLUE_BUILD_IDENTITY 0.15.0)
set(REXGLUE_BUILD_TIMESTAMP 0)
set(REX_PLATFORM switch-arm64)
if (ON_PC)
    set(REX_PLATFORM linux-amd64)
endif ()
configure_file(${REXSDK}/include/rex/version.h.in include/rex/version.h @ONLY)
configure_file(${REXSDK}/src/base/build_stamp.cpp.in generated/build_stamp.cpp @ONLY)

if (NOT ON_PC)
    # RenderDoc's header doesn't know the Switch
    file(CONFIGURE OUTPUT include/renderdoc_app.h CONTENT "#pragma once\n#define __linux__ 1\n#include \"${REXSDK_THIRDPARTY}/renderdoc/renderdoc_app.h\"\n#undef __linux__\n")
endif ()

add_library(rex-flags INTERFACE)
target_include_directories(rex-flags INTERFACE ${REXSDK}/include ${CMAKE_CURRENT_BINARY_DIR}/include ${REXSDK}/src ${REXSDK})
target_include_directories(rex-flags SYSTEM INTERFACE
    ${DEVKITPRO}/libnx/include
    ${REXSDK_THIRDPARTY} ${REXSDK_THIRDPARTY}/simde ${REXSDK_THIRDPARTY}/imgui ${REXSDK_THIRDPARTY}/tomlplusplus/include
    ${REXSDK_THIRDPARTY}/xxHash ${REXSDK_THIRDPARTY}/spdlog/include ${REXSDK_THIRDPARTY}/stb ${REXSDK_THIRDPARTY}/renderdoc)
target_compile_definitions(rex-flags INTERFACE
    REX_PHYSICAL_OFFSET_IN_CODE=0 REXGLUE_BUILD_CONFIG="Release" "IMGUI_USER_CONFIG=\"rex/ui/imgui_config.h\""
    IMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS
    SPDLOG_COMPILED_LIB SPDLOG_DISABLE_DEFAULT_LOGGER SPDLOG_USE_STD_FORMAT SPDLOG_NO_TZ_OFFSET REX_GPU_XENOS_STATIC)
target_compile_options(rex-flags INTERFACE -fno-strict-aliasing $<$<COMPILE_LANGUAGE:CXX>:-fno-char8_t>)

if (ON_PC)
    target_compile_definitions(rex-flags INTERFACE NX_STATIC_MODULES)
    target_compile_options(rex-flags INTERFACE -msse4.1)
    target_include_directories(rex-flags SYSTEM INTERFACE ${REXSDK_THIRDPARTY}/sdl3/include)
    set(HOST_DEPS "${CMAKE_CURRENT_SOURCE_DIR}/../work/hostdeps/usr" CACHE PATH "X11 and Wayland headers (tools/setup_sdk.sh)")
endif ()

# Libraries the SDK brings along
set(TP ${REXSDK_THIRDPARTY})
file(GLOB excrypt_sources ${TP}/excrypt/src/*.c ${TP}/excrypt/src/excrypt_*.cpp)
file(GLOB spdlog_sources ${TP}/spdlog/src/*.cpp)
file(GLOB disasm_sources ${TP}/disasm/*.c)
add_library(mspack STATIC ${TP}/libmspack/libmspack/mspack/lzxd.c)
target_include_directories(mspack PUBLIC ${TP}/libmspack/libmspack/mspack)
list(FILTER excrypt_sources EXCLUDE REGEX "excrypt_bn_rsa")
add_library(excrypt STATIC ${excrypt_sources})
target_include_directories(excrypt PUBLIC ${TP}/excrypt/src)
if (ON_PC)
    target_compile_options(excrypt PRIVATE -msse4.1 -maes)
endif ()
target_compile_options(excrypt PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include cstring -include algorithm>")
set_source_files_properties(${TP}/excrypt/src/excrypt_sha2.c PROPERTIES COMPILE_OPTIONS "-Dmin(a,b)=((a)<(b)?(a):(b))")
add_library(tlsf STATIC ${TP}/tlsf/tlsf.c)
target_include_directories(tlsf PUBLIC ${TP}/tlsf)
add_library(disasm STATIC ${disasm_sources})
target_include_directories(disasm PUBLIC ${TP}/disasm)
file(GLOB imgui_sources ${TP}/imgui/*.cpp)
add_library(imgui STATIC ${imgui_sources})
target_link_libraries(imgui PUBLIC rex-flags)
add_library(xxhash STATIC ${TP}/xxHash/xxhash.c)
add_library(spdlog STATIC ${spdlog_sources})
target_include_directories(spdlog PUBLIC ${TP}/spdlog/include)
target_compile_definitions(spdlog PRIVATE SPDLOG_COMPILED_LIB SPDLOG_DISABLE_DEFAULT_LOGGER SPDLOG_USE_STD_FORMAT SPDLOG_NO_TZ_OFFSET)

# glslang, which the shader translation writes its SPIR-V with
set(ENABLE_GLSLANG_BINARIES OFF)
set(SKIP_GLSLANG_INSTALL ON)
set(BUILD_SHARED_LIBS OFF)
set(ENABLE_HLSL OFF CACHE BOOL "" FORCE)
set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
set(ENABLE_RTTI ON CACHE BOOL "" FORCE)
set(ENABLE_EXCEPTIONS ON CACHE BOOL "" FORCE)
set(ENABLE_CTEST OFF CACHE BOOL "" FORCE)
set(BUILD_EXTERNAL OFF CACHE BOOL "" FORCE)
if (NOT ON_PC)
    set(UNIX ON) # its part for the system's threads: the Switch has pthreads too
endif ()
add_subdirectory(${TP}/glslang glslang EXCLUDE_FROM_ALL)
set(glslang_libs glslang MachineIndependent GenericCodeGen OSDependent SPIRV)

if (NOT ON_PC)
# FFmpeg, only for the sound decoder (XMA). The file list comes from the SDK's own build.
foreach (lib libavutil libavcodec)
    file(STRINGS ${TP}/CMakeLists.txt lines REGEX "FFMPEG_DIR}/${lib}/(aarch64/)?[A-Za-z0-9_]+\\.[cS]")
    set(sources)
    foreach (line IN LISTS lines)
        string(REGEX MATCHALL "${lib}/(aarch64/)?[A-Za-z0-9_]+\\.[cS]" found "${line}")
        foreach (file IN LISTS found)
            list(APPEND sources ${TP}/FFmpeg/${file})
        endforeach ()
    endforeach ()
    if (lib STREQUAL "libavcodec")
        list(APPEND sources ${TP}/FFmpeg/libavcodec/aarch64/idctdsp_init_aarch64.c ${TP}/FFmpeg/libavcodec/aarch64/simple_idct_neon.S)
    endif ()
    add_library(${lib} STATIC ${sources})
    target_include_directories(${lib} BEFORE PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/ffmpeg-overlay)
    target_include_directories(${lib} PUBLIC ${TP}/FFmpeg PRIVATE ${TP}/FFmpeg/compat/atomics/gcc)
    target_compile_definitions(${lib} PRIVATE HAVE_AV_CONFIG_H _USE_MATH_DEFINES HAVE_NEON=1 HAVE_ARMV8=1 HAVE_INLINE_ASM=1)
endforeach ()
foreach (file codec_list parser_list bsf_list)
    configure_file(${TP}/ffmpeg-overlay/${file}.c ffmpeg-overlay/libavcodec/${file}.c COPYONLY)
endforeach ()
# FFmpeg's config.h picks a file by system and doesn't know the Switch
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/ffmpeg-overlay/config.h "#include \"${TP}/FFmpeg/config_linux_aarch64.h\"\n#include \"${CMAKE_CURRENT_SOURCE_DIR}/platform/ffmpeg_config_nx.h\"\n")
target_link_libraries(libavcodec PUBLIC libavutil)
else ()
    foreach (lib libavutil libavcodec)
        add_library(${lib} STATIC IMPORTED)
        set_target_properties(${lib} PROPERTIES IMPORTED_LOCATION ${SDK_BUILD}/lib${lib}.a INTERFACE_INCLUDE_DIRECTORIES ${TP}/FFmpeg)
    endforeach ()
endif ()
foreach (lib imgui mspack excrypt tlsf disasm xxhash spdlog libavutil libavcodec ${glslang_libs})
    get_target_property(imported ${lib} IMPORTED)
    if (NOT imported)
        target_compile_options(${lib} PRIVATE -w)
    endif ()
endforeach ()

# rex_module(<name> <folder> [EXCLUDE regex] [RECURSE] [EXTRA files]): one SDK module as a static library.
# A module's entry points have the same names in every module, so they get the module's name at the end.
function (rex_module name folder)
    cmake_parse_arguments(M "RECURSE" "EXCLUDE" "EXTRA" ${ARGN})
    if (M_RECURSE)
        file(GLOB_RECURSE sources CONFIGURE_DEPENDS ${REXSDK}/src/${folder}/*.cpp)
    else ()
        file(GLOB sources CONFIGURE_DEPENDS ${REXSDK}/src/${folder}/*.cpp)
    endif ()
    if (ON_PC)
        list(FILTER sources EXCLUDE REGEX "(_win|_win32|_mac|/(dynlib|memory|mapped_memory|threading|socket|host_file)_posix)\\.cpp$")
    else ()
        list(FILTER sources EXCLUDE REGEX "(_posix|_win|_win32|_mac)\\.cpp$")
    endif ()
    if (M_EXCLUDE)
        list(FILTER sources EXCLUDE REGEX "${M_EXCLUDE}")
    endif ()
    add_library(${name} STATIC ${sources} ${M_EXTRA})
    target_link_libraries(${name} PUBLIC rex-flags)
    string(MAKE_C_IDENTIFIER ${name} id)
    # All modules end up in one program, so their entry points need different names
    target_compile_definitions(${name} PRIVATE ReXCreateInterface=ReXCreateInterface_${id}
        ReXEnumerateInterfaces=ReXEnumerateInterfaces_${id} ReXBuildIdentity=ReXBuildIdentity_${id})
    target_precompile_headers(${name} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${REXSDK}/include/rex/platform.h>)
endfunction ()

file(GLOB platform_sources CONFIGURE_DEPENDS platform/*.cpp)
if (ON_PC)
    # The parts that work with stand-ins for the kernel
    set(platform_sources platform/memory_nx.cpp platform/threading_nx.cpp platform/files_nx.cpp platform/socket_nx.cpp platform/modules_nx.cpp platform/stats_nx.cpp)
    set_source_files_properties(${platform_sources} PROPERTIES SKIP_PRECOMPILE_HEADERS ON INCLUDE_DIRECTORIES ${CMAKE_CURRENT_SOURCE_DIR}/tests/shim)
    set_source_files_properties(platform/memory_nx.cpp PROPERTIES COMPILE_OPTIONS
        "-DSHARED_HEAP;-includecstdlib;-includefilesystem;-includememory;-includemap;-includevector")
    file(GLOB pc_only ${REXSDK}/src/base/exception_handler_posix.cpp ${REXSDK}/src/base/fiber_posix.cpp)
    set_source_files_properties(${pc_only} PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
endif ()
file(GLOB vulkan_sources CONFIGURE_DEPENDS ${REXSDK}/src/gpu/xenos/host/vulkan/*.cpp ${REXSDK}/src/gpu/xenos/pipeline/shader/spirv*.cpp)
rex_module(rexbase base RECURSE EXTRA ${CMAKE_CURRENT_BINARY_DIR}/generated/build_stamp.cpp ${platform_sources})
rex_module(rexxenos xenos)
rex_module(rexppc ppc)
rex_module(rexfilesystem filesystem)
rex_module(rexgpu gpu)
# The graphics: what the drivers share, the one without a picture, and the Vulkan one (on the Switch over dkvk)
rex_module(rexgpu-xenos-base gpu/xenos RECURSE EXCLUDE "/(vulkan|d3d12|null)/|/spirv|/dxbc")
rex_module(rexgpu-xenos-null gpu/xenos/null)
rex_module(rexgpu-xenos-vulkan gpu/xenos/vulkan EXTRA ${vulkan_sources})
rex_module(rexapu apu)
rex_module(rexhid hid)
rex_module(rexui ui RECURSE EXCLUDE "/sdl3/")
rex_module(rexkernel kernel RECURSE)
target_compile_definitions(rexkernel PRIVATE REX_WATCHED_PAGES_CAN_BE_GONE=1) # platform/memory_nx.cpp
rex_module(rexxam xam RECURSE)
rex_module(rexxbdm xbdm)
rex_module(rexapp app)

target_link_libraries(rexbase PUBLIC spdlog xxhash)
target_link_libraries(rexfilesystem PUBLIC mspack excrypt)
if (ON_PC)
    target_link_libraries(rexgpu-xenos-base PUBLIC disasm)
endif () # GPL (binutils), and nothing on the Switch uses it: kept out of the program for sure
target_link_libraries(rexgpu-xenos-vulkan PUBLIC SPIRV)
target_include_directories(rexgpu-xenos-vulkan SYSTEM PRIVATE ${TP}/Vulkan-Headers/include ${TP}/VulkanMemoryAllocator/include ${TP}/glslang)
target_link_libraries(rexkernel PUBLIC excrypt tlsf libavcodec)
target_link_libraries(rexui PUBLIC imgui)

if (ON_PC)
    target_include_directories(rexgpu-xenos-vulkan SYSTEM PRIVATE ${HOST_DEPS}/include)
    foreach (system ui hid apu)
        rex_module(rex${system}-sdl3 ${system}/sdl3)
    endforeach ()
    if (NX_PROFILE STREQUAL "generate")
        # The game compiled here, as for the Switch, and its counts written every 20 seconds
        include(${GAME_CODE}/generated/default/sources.cmake)
        list(FILTER GENERATED_SOURCES EXCLUDE REGEX "naughtybear_register")
        add_library(game OBJECT ${GENERATED_SOURCES} ${GAME_CODE}/src/pad_script.cpp)
        target_link_libraries(game PUBLIC rex-flags)
        target_include_directories(game PUBLIC ${GAME_CODE} ${GAME_CODE}/generated/default)
        target_compile_options(game PRIVATE -mcmodel=medium -fasynchronous-unwind-tables -g0 -w)
        target_precompile_headers(game PRIVATE ${GAME_CODE}/generated/default/naughtybear_pch.h)
        set(game_objects $<TARGET_OBJECTS:game> tests/static/write_profile.cpp)
    else ()
        file(GLOB game_objects ${GAME_OBJECTS}/naughtybear_recompiled.dir/Release/generated/default/*.cpp.o)
        list(FILTER game_objects EXCLUDE REGEX "naughtybear_register")
        list(APPEND game_objects ${GAME_OBJECTS}/naughtybear_common.dir/Release/src/pad_script.cpp.o)
        set_source_files_properties(${game_objects} PROPERTIES EXTERNAL_OBJECT ON GENERATED ON)
    endif ()
    add_executable(naughty-bear-static tests/static/main.cpp src/register.cpp src/hooks.cpp src/port_menu.cpp ${game_objects})
    # Extra sources for tests on the PC, such as call counters made by a script (NB_EXTRA_SOURCES=a.cpp;b.cpp)
    if(NB_EXTRA_SOURCES)
        target_sources(naughty-bear-static PRIVATE ${NB_EXTRA_SOURCES})
    endif()
    target_include_directories(naughty-bear-static PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${GAME_CODE})
    target_link_libraries(naughty-bear-static PRIVATE rex-flags -Wl,--whole-archive
        rexapp rexkernel rexxam rexxbdm rexfilesystem rexgpu rexgpu-xenos-base rexgpu-xenos-null rexgpu-xenos-vulkan rexxenos rexppc rexapu rexhid rexui
        rexui-sdl3 rexhid-sdl3 rexapu-sdl3 rexbase -Wl,--no-whole-archive
        -Wl,--start-group imgui spdlog xxhash mspack excrypt tlsf disasm ${glslang_libs} libavcodec libavutil -Wl,--end-group
        ${SDK_BUILD}/libSDL3.so.0 -l:libX11-xcb.so.1 pthread rt dl)
    target_link_options(naughty-bear-static PRIVATE -fuse-ld=lld-21)
    return()
endif ()

target_compile_definitions(rexgpu-xenos-vulkan PRIVATE VULKAN_HPP_ENABLE_DYNAMIC_LOADER_TOOL=0)

# The Switch's own drivers, in place of SDL's
foreach (driver ui:ui hid:input apu:audio)
    string(REPLACE ":" ";" driver ${driver})
    list(GET driver 0 system)
    list(GET driver 1 file)
    rex_module(rex${system}-nx none EXTRA drivers/${file}_nx.cpp)
endforeach ()

# dkvk: the Vulkan that the graphics use, on top of deko3d. It turns shaders into GLSL with SPIRV-Cross and compiles
# those with uam, so both are in the program (tools/setup_nx.sh gets them).
set(SPIRV_CROSS "${CMAKE_CURRENT_SOURCE_DIR}/../work/SPIRV-Cross" CACHE PATH "SPIRV-Cross")
set(UAM "${CMAKE_CURRENT_SOURCE_DIR}/../work/uam" CACHE PATH "uam with nx/patches/uam.patch, built in build-nx")
option(DEKO3D_CHECKS "The deko3d that checks its input and reports errors of the GPU in the log" ON)
add_library(spirv-cross STATIC ${SPIRV_CROSS}/spirv_cross.cpp ${SPIRV_CROSS}/spirv_cfg.cpp ${SPIRV_CROSS}/spirv_cross_parsed_ir.cpp
    ${SPIRV_CROSS}/spirv_parser.cpp ${SPIRV_CROSS}/spirv_glsl.cpp)
target_include_directories(spirv-cross SYSTEM PUBLIC ${SPIRV_CROSS})
target_compile_options(spirv-cross PRIVATE -w)
file(GLOB dkvk_sources CONFIGURE_DEPENDS dkvk/*.cpp)
add_library(dkvk STATIC ${dkvk_sources})
target_include_directories(dkvk SYSTEM PRIVATE ${TP}/Vulkan-Headers/include ${UAM}/source ${DEVKITPRO}/libnx/include)
target_link_libraries(dkvk PUBLIC spirv-cross)
set(dkvk_libs dkvk spirv-cross ${UAM}/build-nx/libuam.a ${DEVKITPRO}/libnx/lib/libdeko3d$<$<BOOL:${DEKO3D_CHECKS}>:d>.a)

# The recompiled game, made by tools in pc/ from the player's own copy
include(${GAME_CODE}/generated/default/sources.cmake)
list(FILTER GENERATED_SOURCES EXCLUDE REGEX "naughtybear_register")
add_library(game OBJECT ${GENERATED_SOURCES} src/register.cpp src/hooks.cpp)
target_link_libraries(game PUBLIC rex-flags)
target_include_directories(game PUBLIC ${GAME_CODE} ${GAME_CODE}/generated/default)
target_compile_options(game PRIVATE -fasynchronous-unwind-tables -g0 -w)
target_precompile_headers(game PRIVATE ${GAME_CODE}/generated/default/naughtybear_pch.h)

execute_process(COMMAND git describe --always --dirty WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    OUTPUT_VARIABLE commit OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
add_library(port OBJECT src/main.cpp src/loading_screen.cpp src/loading_image.cpp src/port_menu.cpp)
set_source_files_properties(src/loading_screen.cpp PROPERTIES COMPILE_DEFINITIONS "PORT_BUILD=\"0.1.0 ${commit}\"")
target_include_directories(port PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${GAME_CODE} ${GAME_CODE}/generated/default)
target_link_libraries(port PRIVATE rex-flags)
# The modules whole: much of the runtime registers itself at startup, and nothing else refers to it
set(whole rexapp rexkernel rexxam rexxbdm rexfilesystem rexgpu rexgpu-xenos-base rexgpu-xenos-null rexgpu-xenos-vulkan rexxenos
    rexppc rexapu rexhid rexui rexui-nx rexhid-nx rexapu-nx rexbase)
set(rest dkvk spirv-cross imgui spdlog xxhash mspack excrypt tlsf ${glslang_libs} libavcodec libavutil)
if (TARGET OGLCompiler)
    list(APPEND rest OGLCompiler) # glslang brings it along, and LTO needs every library named
endif ()
set(prebuilt ${UAM}/build-nx/libuam.a ${DEVKITPRO}/libnx/lib/libdeko3d$<$<BOOL:${DEKO3D_CHECKS}>:d>.a)
if (NX_LTO)
    # lld does the optimizing across files and makes one object of everything Clang compiled; devkitA64's linker then
    # links that with libnx as always. Nothing is dropped here, as every symbol stays visible in that object.
    set(files)
    foreach (lib IN LISTS whole rest)
        list(APPEND files $<TARGET_FILE:${lib}>)
    endforeach ()
    set(whole_files ${files})
    list(LENGTH whole n)
    list(SUBLIST whole_files 0 ${n} whole_files)
    list(SUBLIST files ${n} -1 rest_files)
    cmake_host_system_information(RESULT cores QUERY NUMBER_OF_LOGICAL_CORES)
    add_custom_command(OUTPUT naughty-bear-lto.o
        COMMAND ld.lld-${NX_CLANG} -r --thinlto-jobs=${cores} "$<FILTER:$<TARGET_OBJECTS:game>,EXCLUDE,\\.pch$>"
            "$<FILTER:$<TARGET_OBJECTS:port>,EXCLUDE,\\.pch$>"
            --whole-archive ${whole_files} --no-whole-archive --start-group ${rest_files} --end-group -o naughty-bear-lto.o
        # The files, not only the targets: a target alone orders the build but does not redo this when its objects change
        DEPENDS game port ${whole} ${rest} $<TARGET_OBJECTS:game> $<TARGET_OBJECTS:port> ${files}
        COMMAND_EXPAND_LISTS VERBATIM)
    set_source_files_properties(${CMAKE_CURRENT_BINARY_DIR}/naughty-bear-lto.o PROPERTIES EXTERNAL_OBJECT ON GENERATED ON)
    add_executable(naughty-bear-nx ${CMAKE_CURRENT_BINARY_DIR}/naughty-bear-lto.o)
    set_target_properties(naughty-bear-nx PROPERTIES LINKER_LANGUAGE CXX)
    target_link_libraries(naughty-bear-nx PRIVATE -Wl,--start-group ${prebuilt} ${DEVKITPRO}/libnx/lib/libnx.a -Wl,--end-group)
else ()
    add_executable(naughty-bear-nx $<TARGET_OBJECTS:port>)
    target_link_libraries(naughty-bear-nx PRIVATE game -Wl,--whole-archive ${whole} -Wl,--no-whole-archive
        -Wl,--start-group ${rest} ${prebuilt} ${DEVKITPRO}/libnx/lib/libnx.a -Wl,--end-group)
endif ()
# Every thread needs its thread pointer set, libnx's own threads too (platform/tls_nx.cpp)
# and dkvk logs why the GPU service refuses a flush (dkvk/device.cpp)
target_link_options(naughty-bear-nx PRIVATE -Wl,--wrap=threadCreate -Wl,--wrap=nvGpuChannelKickoff -Wl,-Map,naughty-bear-nx.map)

set(port_version 0.1.0)
if (NX_LTO OR NX_PROFILE)
    set(port_version 0.1.0-fast) # told apart in the Homebrew Menu
endif ()
add_custom_command(TARGET naughty-bear-nx POST_BUILD
    COMMAND ${DEVKITPRO}/tools/bin/nacptool --create "Naughty Bear" "Artificial Mind & Movement - port by HolyJoey" ${port_version} naughty-bear.nacp
    COMMAND ${DEVKITPRO}/tools/bin/elf2nro $<TARGET_FILE:naughty-bear-nx> naughty-bear.nro --nacp=naughty-bear.nacp
    BYPRODUCTS naughty-bear.nro VERBATIM)
