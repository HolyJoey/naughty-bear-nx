# Naughty Bear NX for the Switch: the runtime (rexglue-SDK) and the recompiled game in one program.
cmake_minimum_required(VERSION 3.25)
project(naughty-bear-nx LANGUAGES C CXX ASM)

set(REXSDK "${CMAKE_CURRENT_SOURCE_DIR}/../work/rexglue-nx" CACHE PATH "rexglue-SDK with nx/patches applied")
set(REXSDK_THIRDPARTY "${CMAKE_CURRENT_SOURCE_DIR}/../work/rexglue-sdk/thirdparty" CACHE PATH "Its submodules")
set(GAME_CODE "${CMAKE_CURRENT_SOURCE_DIR}/../pc" CACHE PATH "Project with generated/default")

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if (NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif ()
set(CMAKE_CXX_FLAGS_RELEASE "-O2 -DNDEBUG")
set(CMAKE_C_FLAGS_RELEASE "-O2 -DNDEBUG")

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
configure_file(${REXSDK}/include/rex/version.h.in include/rex/version.h @ONLY)
configure_file(${REXSDK}/src/base/build_stamp.cpp.in generated/build_stamp.cpp @ONLY)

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
foreach (lib imgui mspack excrypt tlsf disasm xxhash spdlog libavutil libavcodec)
    target_compile_options(${lib} PRIVATE -w)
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
    list(FILTER sources EXCLUDE REGEX "(_posix|_win|_win32|_mac)\\.cpp$")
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
rex_module(rexbase base RECURSE EXTRA ${CMAKE_CURRENT_BINARY_DIR}/generated/build_stamp.cpp ${platform_sources})
rex_module(rexxenos xenos)
rex_module(rexppc ppc)
rex_module(rexfilesystem filesystem)
rex_module(rexgpu gpu)
rex_module(rexgpu-xenos-null gpu/xenos RECURSE EXCLUDE "/(vulkan|d3d12)/|/spirv|/dxbc|renderdoc_api")
rex_module(rexapu apu)
rex_module(rexhid hid)
rex_module(rexui ui RECURSE EXCLUDE "/sdl3/")
rex_module(rexkernel kernel RECURSE)
rex_module(rexxam xam RECURSE)
rex_module(rexxbdm xbdm)
rex_module(rexapp app)

target_link_libraries(rexbase PUBLIC spdlog xxhash)
target_link_libraries(rexfilesystem PUBLIC mspack excrypt)
target_link_libraries(rexgpu-xenos-null PUBLIC disasm)
target_link_libraries(rexkernel PUBLIC excrypt tlsf libavcodec)
target_link_libraries(rexui PUBLIC imgui)

# The Switch's own drivers, in place of SDL's
foreach (driver ui:ui hid:input apu:audio)
    string(REPLACE ":" ";" driver ${driver})
    list(GET driver 0 system)
    list(GET driver 1 file)
    rex_module(rex${system}-nx none EXTRA drivers/${file}_nx.cpp)
endforeach ()

# The recompiled game, made by tools in pc/ from the player's own copy
include(${GAME_CODE}/generated/default/sources.cmake)
add_library(game OBJECT ${GENERATED_SOURCES})
target_link_libraries(game PUBLIC rex-flags)
target_include_directories(game PUBLIC ${GAME_CODE} ${GAME_CODE}/generated/default)
target_compile_options(game PRIVATE -fasynchronous-unwind-tables -g0 -w)
target_precompile_headers(game PRIVATE ${GAME_CODE}/generated/default/naughtybear_pch.h)

add_executable(naughty-bear-nx src/main.cpp)
target_include_directories(naughty-bear-nx PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
# The modules whole: much of the runtime registers itself at startup, and nothing else refers to it
target_link_libraries(naughty-bear-nx PRIVATE game rex-flags -Wl,--whole-archive
    rexapp rexkernel rexxam rexxbdm rexfilesystem rexgpu rexgpu-xenos-null rexxenos rexppc rexapu rexhid rexui
    rexui-nx rexhid-nx rexapu-nx rexbase -Wl,--no-whole-archive
    -Wl,--start-group imgui spdlog xxhash mspack excrypt tlsf disasm libavcodec libavutil
    ${DEVKITPRO}/libnx/lib/libnx.a -Wl,--end-group)
# Every thread needs its thread pointer set, libnx's own threads too (platform/tls_nx.cpp)
target_link_options(naughty-bear-nx PRIVATE -Wl,--wrap=threadCreate -Wl,-Map,naughty-bear-nx.map)

add_custom_command(TARGET naughty-bear-nx POST_BUILD
    COMMAND ${DEVKITPRO}/tools/bin/nacptool --create "Naughty Bear NX" HolyJoey 0.1.0 naughty-bear-nx.nacp
    COMMAND ${DEVKITPRO}/tools/bin/elf2nro $<TARGET_FILE:naughty-bear-nx> naughty-bear-nx.nro --nacp=naughty-bear-nx.nacp
    BYPRODUCTS naughty-bear-nx.nro VERBATIM)
