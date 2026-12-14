# Switch toolchain: Clang compiles (the SDK and the recompiled code need it), devkitA64 gives the headers and the linker.
# Needs DEVKITPRO, a folder with devkitA64 and libnx.
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES DEVKITPRO)

set(DEVKITPRO "$ENV{DEVKITPRO}" CACHE PATH "Folder with devkitA64 and libnx")
set(NX_CLANG 21 CACHE STRING "Clang version")
set(_dka "${DEVKITPRO}/devkitA64")
set(_sys "${_dka}/aarch64-none-elf")
file(GLOB _cxx LIST_DIRECTORIES TRUE "${_sys}/include/c++/*")

set(CMAKE_C_COMPILER clang-${NX_CLANG})
set(CMAKE_CXX_COMPILER clang++-${NX_CLANG})
set(CMAKE_ASM_COMPILER clang-${NX_CLANG})
set(CMAKE_C_COMPILER_TARGET aarch64-none-elf)
set(CMAKE_CXX_COMPILER_TARGET aarch64-none-elf)
set(CMAKE_ASM_COMPILER_TARGET aarch64-none-elf)
set(CMAKE_AR "${_dka}/bin/aarch64-none-elf-gcc-ar" CACHE FILEPATH "")
set(CMAKE_RANLIB "${_dka}/bin/aarch64-none-elf-gcc-ranlib" CACHE FILEPATH "")

# Thread local variables: Clang reads the thread pointer from tpidr_el0, which platform/tls_nx.cpp sets in every thread.
set(_flags "--sysroot=${_sys} --gcc-toolchain=${_dka} -Wno-multilib-not-found -D__SWITCH__ -D_GNU_SOURCE -march=armv8-a+crc+crypto -mtune=cortex-a57 -fPIE -ftls-model=local-exec -ffunction-sections -fdata-sections")
set(CMAKE_C_FLAGS_INIT "${_flags} -isystem ${_sys}/include")
set(CMAKE_CXX_FLAGS_INIT "${_flags} -isystem ${_cxx} -isystem ${_cxx}/aarch64-none-elf -isystem ${_sys}/include")
set(CMAKE_ASM_FLAGS_INIT "${_flags}")

# Linked by devkitA64's GCC, so its startup files, libstdc++ and libnx's linker script fit together
set(CMAKE_CXX_LINK_EXECUTABLE "${CMAKE_COMMAND} -E env DEVKITPRO=${DEVKITPRO} ${_dka}/bin/aarch64-none-elf-g++ -specs=${DEVKITPRO}/libnx/switch.specs -march=armv8-a+crc+crypto -mtp=soft -fPIE <LINK_FLAGS> <OBJECTS> -o <TARGET> <LINK_LIBRARIES>")
set(CMAKE_EXECUTABLE_SUFFIX .elf)
set(CMAKE_FIND_ROOT_PATH "${_sys}" "${DEVKITPRO}/libnx" "${DEVKITPRO}/portlibs/switch")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
