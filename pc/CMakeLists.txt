# naughtybear - ReXGlue Recompiled Project
#
# The SDK package provides rexglue_project and the rexglue_setup_* functions.

cmake_minimum_required(VERSION 3.25)
project(naughtybear LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if (REXSDK_DIR)
  add_subdirectory("${REXSDK_DIR}" rexglue-sdk)
else ()
  find_package(rexglue 0.15.0 REQUIRED CONFIG)
endif ()
rexglue_project(naughtybear OUTPUT_DIR generated/default)

# Host sources. src/main.cpp stays on the executable.
set(NAUGHTYBEAR_HOST_SOURCES src/naughtybear_hooks.cpp)

# OBJECT and never STATIC, an archive drops the REX_EXPORT symbols.
add_library(naughtybear_common OBJECT ${NAUGHTYBEAR_HOST_SOURCES})
rexglue_setup_host_library(naughtybear_common)

if (WIN32)
  add_executable(naughtybear WIN32 src/main.cpp)
else ()
  add_executable(naughtybear src/main.cpp)
endif ()

rexglue_setup_target(naughtybear)
target_link_libraries(naughtybear PRIVATE naughtybear_common)
