// Compiled shaders, and the file they're kept in.
//
// Compiling a shader takes uam a second on a PC and much longer on the Switch, so a file of finished shaders comes along
// (made by tests/gpu/shaders.sh from the player's own copy; like the rest of the game it is never shared). Shaders that
// aren't in it are compiled when they turn up and added to a second file.
#pragma once

#include "spirv_glsl.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace dkvk {

/// Goes up when the conversion to GLSL or uam changes, so old files are left alone.
inline constexpr uint32_t kCacheVersion = 1;

/// Names a shader by its SPIR-V. tests/gpu/filter.cpp names saved shaders the same way.
inline uint64_t ShaderKey(const uint32_t* code, size_t words) {
  uint64_t hash = 0xcbf29ce484222325;
  for (size_t i = 0; i < words; ++i) {
    hash = (hash ^ code[i]) * 0x100000001b3;
  }
  return hash;
}

struct CompiledShader {
  std::vector<SlotUse> slots;
  uint8_t push_constant_slot = kNone;
  uint32_t push_constant_size = 0;
  std::vector<uint8_t> dksh;
};

/// SPIR-V to a finished shader. Any thread; they take turns.
bool CompileShader(const uint32_t* code, size_t words, CompiledShader& out, std::string& error);

class ShaderCache {
 public:
  /// Reads a file; shaders already known stay. Returns how many were added.
  size_t Load(const std::string& path);
  std::shared_ptr<const CompiledShader> Find(uint64_t key);
  /// Keeps a shader, and adds it to the file if there is a path.
  std::shared_ptr<const CompiledShader> Add(uint64_t key, CompiledShader shader, const std::string& path);

 private:
  std::mutex mutex_;
  std::unordered_map<uint64_t, std::shared_ptr<const CompiledShader>> shaders_;
};

}  // namespace dkvk
