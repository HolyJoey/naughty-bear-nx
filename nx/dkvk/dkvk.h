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
  // If this folder exists, the images a few pictures draw into (and the picture itself) are saved there, raw, to see
  // where a picture goes wrong. Named f<picture>_<n>_<width>x<height>_<VkFormat>.raw.
  std::string capture_dir;
};

/// Before the runtime starts.
void Setup(Options options);

}  // namespace dkvk

/// vkGetInstanceProcAddr and vkDestroyInstance, like dlsym on a Vulkan library.
extern "C" void* dkvkGetSymbol(const char* name);
