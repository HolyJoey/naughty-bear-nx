// The code generator's view of the runtime, without the runtime: what sdk/src/codegen asks of it, and no more. This
// folder comes before sdk/include, so the generator's own files are compiled as they are. The game's program is loaded
// by ../../light_runtime.cpp from its header (default.xex) and its unpacked image.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <rex/memory.h>
#include <rex/system/export_resolver.h>
#include <rex/system/module.h>

namespace rex {

using X_STATUS = uint32_t;
#ifndef X_STATUS_SUCCESS
#define X_STATUS_SUCCESS ((rex::X_STATUS)0x00000000L)
#endif
#ifndef X_STATUS_UNSUCCESSFUL
#define X_STATUS_UNSUCCESSFUL ((rex::X_STATUS)0xC0000001L)
#endif

class Runtime;

namespace runtime {
class XexModule : public Module {
 public:
  struct Version { uint32_t major, minor, build, qfe; };
  struct ExecutionInfo {
    uint32_t title_id, media_id, version_value;
    Version version() const { return {version_value >> 28, version_value >> 24 & 15, version_value >> 8 & 0xFFFF, version_value & 0xFF}; }
  };
  explicit XexModule(memory::Memory* memory) : Module(memory) {}
  bool Load(const std::string& xex_path, const std::string& image_path, ExportResolver& resolver);
  const std::string& name() const override { return name_; }
  bool is_executable() const override { return true; }
  uint32_t base_address() const override { return base_; }
  uint32_t image_size() const override { return size_; }
  uint32_t entry_point() const override { return entry_; }
  uint32_t export_table_address() const override { return export_table_; }
  uint32_t exception_directory_rva() const override { return exception_rva_; }
  uint32_t exception_directory_size() const override { return exception_size_; }
  uint32_t exception_directory_address() const override { return base_ + exception_rva_; }
  std::span<const BinarySection> binary_sections() const override { return binary_sections_; }
  std::span<const BinarySymbol> binary_symbols() const override { return binary_symbols_; }
  uint32_t pe_time_date_stamp() const { return time_; }
  const ExecutionInfo* opt_execution_info() const { return nullptr; }  // only shown by the command line's progress

 private:
  std::string name_ = "default";
  uint32_t base_ = 0, size_ = 0, entry_ = 0, export_table_ = 0, exception_rva_ = 0, exception_size_ = 0, time_ = 0;
};
}  // namespace runtime

namespace system {
template <typename T>
using object_ref = std::shared_ptr<T>;

class UserModule {
 public:
  explicit UserModule(memory::Memory* memory) : xex_(memory) {}
  runtime::XexModule* xex_module() { return &xex_; }

 private:
  runtime::XexModule xex_;
};

class KernelState {
 public:
  object_ref<UserModule> GetExecutableModule() { return executable_; }
  object_ref<UserModule> LoadUserModule(std::string_view, bool) { return nullptr; }  // no DLLs in this game
  void SetExecutable(object_ref<UserModule> module) { executable_ = std::move(module); }

 private:
  object_ref<UserModule> executable_;
};
}  // namespace system

struct RuntimeConfig {
  std::function<void(Runtime*, system::KernelState*)> kernel_init;
  bool tool_mode = false;
};

class Runtime {
 public:
  explicit Runtime(std::string game_root) : game_root_(std::move(game_root)) {}
  X_STATUS Setup(const RuntimeConfig& config);
  X_STATUS LoadXexImage(std::string_view guest_path);
  system::KernelState* kernel_state() { return &kernel_state_; }
  memory::Memory* memory() { return &memory_; }
  runtime::ExportResolver* export_resolver() { return &resolver_; }

 private:
  std::string game_root_;
  memory::Memory memory_;
  system::KernelState kernel_state_;
  runtime::ExportResolver resolver_;
};

}  // namespace rex
