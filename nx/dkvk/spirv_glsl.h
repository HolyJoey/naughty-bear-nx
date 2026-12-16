// Turns the runtime's SPIR-V shaders into GLSL that uam (the Switch's shader compiler) accepts.
//
// deko3d has no descriptor sets: every stage has its own numbered slots for uniform buffers, storage buffers, textures
// (a texture and its sampler together) and images. Each shader gets its slots numbered here, and the list says which
// descriptor goes into which slot.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace dkvk {

enum class Slot : uint8_t { kUniform, kStorage, kTexture, kTexelBuffer, kImage };

inline constexpr uint8_t kNone = 0xFF;

struct SlotUse {
  Slot kind;
  uint8_t slot;
  uint8_t set;
  uint8_t binding;
  uint8_t sampler_set = kNone;  // kTexture: kNone when the shader only fetches texels
  uint8_t sampler_binding = kNone;
};

struct GlslShader {
  std::string source;
  std::vector<SlotUse> slots;
  uint8_t push_constant_slot = kNone;  // uniform slot for the push constants
  uint32_t push_constant_size = 0;
};

/// Returns false with the reason in error.
/// vulkan: GLSL for Vulkan with the original sets and bindings, to try the conversion on a PC's GPU (tests/gpu/roundtrip.cpp).
bool ToGlsl(const uint32_t* spirv, size_t words, const char* entry, GlslShader& out, std::string& error,
            bool vulkan = false);

}  // namespace dkvk
