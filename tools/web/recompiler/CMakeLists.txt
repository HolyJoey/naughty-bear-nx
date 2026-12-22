# The code generator without the runtime (runtime.h says how). SDK_BUILD: a build folder of sdk/ (its version.h and the
# embedded templates).
cmake_minimum_required(VERSION 3.25)
project(recompiler C CXX)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
get_filename_component(SDK "${CMAKE_CURRENT_LIST_DIR}/../../../sdk" ABSOLUTE)
set(T "${SDK}/thirdparty")
file(GLOB CODEGEN CONFIGURE_DEPENDS "${SDK}/src/codegen/*.cpp" "${SDK}/src/codegen/ppc/*.cpp" "${SDK}/src/codegen/builders/*.cpp")
file(GLOB DISASM "${T}/disasm/*.c" "${T}/disasm/*.cpp")
add_executable(recompiler main.cpp light_runtime.cpp ${CODEGEN} ${DISASM}
    "${SDK}/src/system/export_resolver.cpp" "${SDK}/src/system/guest_path.cpp" "${SDK}/src/core/logging.cpp" "${SDK}/src/core/cvar.cpp"
    "${SDK}/src/core/hash.cpp" "${SDK}/src/core/utf8.cpp" "${SDK}/src/core/string_buffer.cpp"
    "${SDK}/src/core/filesystem.cpp" "${T}/fmt/src/format.cc" "${T}/fmt/src/os.cc")
target_compile_definitions(recompiler PRIVATE SPDLOG_FMT_EXTERNAL SPDLOG_NO_TZ_OFFSET)
target_include_directories(recompiler BEFORE PRIVATE include)
target_include_directories(recompiler PRIVATE "${SDK}/include" "${SDK}/src" "${SDK}/src/codegen" "${SDK_BUILD}/include"
    "${SDK_BUILD}/src/codegen/generated/templates" "${SDK_BUILD}/src/codegen/generated" "${T}" "${T}/disasm" "${T}/simde"
    "${T}/fmt/include" "${T}/spdlog/include" "${T}/xxHash" "${T}/xxhash" "${T}/tomlplusplus/include"
    "${T}/inja/single_include" "${T}/inja/third_party/include" "${T}/cli11/include")
target_compile_options(recompiler PRIVATE -fno-strict-aliasing -w)
if(EMSCRIPTEN)
    # A module for the page and for Node: its files live in its own memory; recompile.mjs puts them in and takes them out
    # rex/platform.h knows Linux; the little this program uses of it is the same here
    target_compile_definitions(recompiler PRIVATE __gnu_linux__=1)
    target_compile_options(recompiler PRIVATE -fwasm-exceptions)
    target_link_options(recompiler PRIVATE -fwasm-exceptions -sMODULARIZE=1 -sEXPORT_ES6=1 -sEXPORT_NAME=createRecompiler
        -sINVOKE_RUN=0 -sEXIT_RUNTIME=0 -sALLOW_MEMORY_GROWTH=1 -sMAXIMUM_MEMORY=4GB -sSTACK_SIZE=8MB
        -sEXPORTED_RUNTIME_METHODS=FS,callMain,ENV -sFORCE_FILESYSTEM=1 -sENVIRONMENT=web,worker,node)
    set_target_properties(recompiler PROPERTIES SUFFIX ".mjs")
endif()
