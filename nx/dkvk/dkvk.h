// dkvk: the part of Vulkan that the runtime's graphics backend uses, on top of deko3d.
//
// Only what that backend calls is here, and it trusts the backend to call it correctly: no validation, one device, one
// queue. platform/modules_nx.cpp gives the runtime these functions in place of a Vulkan library.
#pragma once

#include <string>

namespace dkvk {

struct Options {
  std::string shader_file;      // finished shaders made on a PC
  std::string new_shader_file;  // where shaders compiled on this device are kept
  void (*log)(const char* message) = nullptr;
  bool (*has_picture)() = nullptr;     // until this says yes, nothing goes to the screen
  void (*take_screen)() = nullptr;     // called once, when dkvk needs the screen for itself
  // If this folder exists, the picture on the screen is saved there every 10 seconds (f<picture>_99_...). With a folder
  // "full" in it, also every image a few pictures draw into and read, to see where a picture goes wrong (minutes
  // each). Raw, named f<picture>_<n>_<width>x<height>_<VkFormat>.raw.
  std::string capture_dir;
  // If this file exists, the GPU finishes every draw before the next, to log where it stops (dkvk/trail.cpp)
  std::string trail_file;
  // If this file exists, the log lists every 5 s what took the most GPU time (dkvk/profile.cpp)
  std::string profile_file;
  // If this file exists, the GPU finishes everything before each draw, dispatch and copy, waits for the copy engine
  // and drops its caches, and each submit waits until the GPU is idle: a test of whether a fault comes from the order
  // of work or from the CPU writing what the GPU still reads (dkvk/trail.cpp). Slow.
  std::string safe_file;
  // A test: draws go to the top left quarter of their targets, to measure how much of the GPU's time depends on the
  // number of pixels. The picture is wrong.
  std::string quarter_file;
};

/// Before the runtime starts.
void Setup(Options options);

}  // namespace dkvk

/// vkGetInstanceProcAddr and vkDestroyInstance, like dlsym on a Vulkan library.
extern "C" void* dkvkGetSymbol(const char* name);
