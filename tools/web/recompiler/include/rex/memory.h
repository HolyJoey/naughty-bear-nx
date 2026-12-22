// The guest's memory, for the code generator: the program's image and nothing else (runtime.h)
#pragma once

#include <cstdint>
#include <vector>

#include <rex/memory/utils.h>

namespace rex {
namespace memory {
class Memory {
 public:
  template <typename T>
  T TranslateVirtual(uint32_t address) const {
    return reinterpret_cast<T>(image.data() + (address - base));
  }
  uint32_t base = 0;
  mutable std::vector<uint8_t> image;
};
}  // namespace memory
}  // namespace rex
