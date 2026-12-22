// A program's sections and symbols, as sdk/include/rex/system/module.h has them, without the runtime's memory
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <rex/system/binary_types.h>

namespace rex::memory {
class Memory;
}

namespace rex::runtime {

class Module {
 public:
  explicit Module(memory::Memory* memory) : memory_(memory) {}
  virtual ~Module() = default;

  memory::Memory* memory() const { return memory_; }
  virtual const std::string& name() const = 0;
  virtual bool is_executable() const = 0;
  virtual bool ContainsAddress(uint32_t address) { return address >= base_address() && address - base_address() < image_size(); }
  virtual uint32_t base_address() const { return 0; }
  virtual uint32_t image_size() const { return 0; }
  virtual uint32_t entry_point() const { return 0; }
  virtual uint32_t export_table_address() const { return 0; }
  virtual uint32_t exception_directory_rva() const { return 0; }
  virtual uint32_t exception_directory_size() const { return 0; }
  virtual uint32_t exception_directory_address() const { return 0; }
  virtual std::span<const BinarySection> binary_sections() const { return binary_sections_; }
  virtual const BinarySection* FindSectionByAddress(uint32_t address) const {
    for (const BinarySection& s : binary_sections())
      if (address >= s.virtual_address && address - s.virtual_address < s.virtual_size) return &s;
    return nullptr;
  }
  virtual std::span<const BinarySymbol> binary_symbols() const { return binary_symbols_; }

 protected:
  memory::Memory* memory_ = nullptr;
  std::vector<BinarySection> binary_sections_;
  std::vector<BinarySymbol> binary_symbols_;
};

}  // namespace rex::runtime
