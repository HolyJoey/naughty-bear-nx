# rexglue-lite: rexglue's code generator with a light XEX loader, no Xbox runtime. Built natively to check it against
# `rexglue codegen`, and for WebAssembly (WASI) for the builder website.
#   cmake -S tools/web/rexglue-lite -B <build> -DREXGLUE_ROOT=<rexglue 0.15.0 with rexglue-lite.patch>
#         -DREXGLUE_GENERATED=<a rexglue build folder: its include/ and src/codegen/generated/templates>
cmake_minimum_required(VERSION 3.25)
project(rexglue_lite C CXX)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(R ${REXGLUE_ROOT})
set(T ${R}/thirdparty)

file(GLOB CODEGEN ${R}/src/codegen/*.cpp ${R}/src/codegen/builder/*.cpp ${R}/src/codegen/ppc/*.cpp)
list(REMOVE_ITEM CODEGEN ${R}/src/codegen/tool_runtime.cpp)
set(BASE_DIR ${R}/src/base)
set(BASE
  ${BASE_DIR}/byte_swap.cpp ${BASE_DIR}/hash.cpp ${BASE_DIR}/path.cpp ${BASE_DIR}/utf8.cpp
  ${BASE_DIR}/utility.cpp ${BASE_DIR}/logger.cpp ${BASE_DIR}/log_sink.cpp ${BASE_DIR}/status.cpp
  ${BASE_DIR}/string_buffer.cpp ${BASE_DIR}/platform/file.cpp ${BASE_DIR}/platform/file_posix.cpp
  ${BASE_DIR}/platform/env_posix.cpp ${BASE_DIR}/log_file.cpp ${BASE_DIR}/log_sink_posix.cpp ${BASE_DIR}/host_alloc.cpp
  ${BASE_DIR}/settings/aliases.cpp ${BASE_DIR}/settings/parse.cpp ${BASE_DIR}/settings/setting.cpp
  ${BASE_DIR}/settings/settings_registry.cpp ${BASE_DIR}/settings/toml.cpp
  ${R}/src/kernel/export.cpp ${R}/src/kernel/xam/export.cpp ${R}/src/kernel/module.cpp)

add_executable(rexglue-lite main.cpp lite_stubs.cpp ${CODEGEN} ${BASE}
  ${R}/src/filesystem/xex.cpp ${R}/src/filesystem/lzx.cpp ${R}/src/codegen/ppc/ppc_dis_access.c
  ${T}/libmspack/libmspack/mspack/lzxd.c
  ${T}/excrypt/src/excrypt_aes.c ${T}/excrypt/src/excrypt_sha.c ${T}/excrypt/src/rijndael.c
  ${T}/disasm/disasm.c)
target_compile_definitions(rexglue-lite PRIVATE REX_CODEGEN_LITE SPDLOG_USE_STD_FORMAT SPDLOG_NO_TZ_OFFSET SPDLOG_DISABLE_DEFAULT_LOGGER REXGLUE_BUILD_CONFIG="Release"
  REX_PHYSICAL_OFFSET_IN_CODE=0 IMGUI_USER_CONFIG="rex/ui/imgui_config.h")
target_include_directories(rexglue-lite PRIVATE ${R}/include ${R}/src ${R}/src/kernel ${R}/src/codegen ${R}/src/codegen/builders
  ${REXGLUE_GENERATED}/include ${REXGLUE_GENERATED}/src/codegen/generated/templates
  ${T} ${T}/spdlog/include ${T}/disasm ${T}/simde ${T}/xxHash ${T}/libmspack/libmspack/mspack ${T}/excrypt/src)
target_include_directories(rexglue-lite SYSTEM PRIVATE ${T}/inja/single_include ${T}/inja/third_party/include
  ${T}/tomlplusplus/include)
if (CMAKE_SYSTEM_NAME STREQUAL "WASI")
  target_compile_definitions(rexglue-lite PRIVATE SIMDE_FLOAT16_API=1 _WASI_EMULATED_MMAN _WASI_EMULATED_SIGNAL _WASI_EMULATED_PROCESS_CLOCKS _WASI_EMULATED_GETPID)
  target_link_libraries(rexglue-lite PRIVATE wasi-emulated-mman wasi-emulated-signal wasi-emulated-process-clocks wasi-emulated-getpid)
endif ()
target_compile_options(rexglue-lite PRIVATE -fno-strict-aliasing -ffp-model=strict -fno-char8_t
  $<$<COMPILE_LANGUAGE:C>:-w>)
if (CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  set_source_files_properties(${T}/excrypt/src/excrypt_aes.c PROPERTIES COMPILE_OPTIONS "-maes")
endif ()
