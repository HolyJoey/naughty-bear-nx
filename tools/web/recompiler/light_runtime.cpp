// Loads the game's program for the code generator: default.xex's header and, next to it, default.xex.image, its image
// decrypted and unpacked (by the page or by build_pack.py's helper). Everything as sdk/src/system/xex_module.cpp leaves it.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>

#include <rex/logging.h>
#include <rex/math.h>
#include <rex/runtime.h>
#include <rex/string.h>

namespace {

std::vector<uint8_t> ReadFile(const std::string& path) {
  std::vector<uint8_t> data;
  if (std::FILE* f = std::fopen(path.c_str(), "rb")) {
    std::fseek(f, 0, SEEK_END);
    data.resize(size_t(std::max(0L, std::ftell(f))));
    std::rewind(f);
    if (std::fread(data.data(), 1, data.size(), f) != data.size()) data.clear();
    std::fclose(f);
  }
  return data;
}

template <typename T>
T Be(const uint8_t* p) {
  T v = 0;
  for (size_t i = 0; i < sizeof(T); ++i) v = T(v << 8 | p[i]);
  return v;
}
template <typename T>
T Le(const uint8_t* p) {
  T v;
  std::memcpy(&v, p, sizeof v);
  return v;
}

// The kernel's variables: where the runtime puts them (the first thing in its memory, so always the same), which it
// writes into the program's import table. The tools after the generator read the image with them in it.
struct KernelVariable {
  const char* library;
  uint16_t ordinal;
  uint32_t address;
};
constexpr KernelVariable kKernelVariables[] = {
    {"xboxkrnl.exe", 0x01BE, 0xFFCAE000}, {"xboxkrnl.exe", 0x01BF, 0xFFCAD000}, {"xboxkrnl.exe", 0x0266, 0x30003000},
    {"xboxkrnl.exe", 0x0059, 0x30002000}, {"xboxkrnl.exe", 0x001B, 0x30000000}, {"xboxkrnl.exe", 0x0158, 0x30009000},
    {"xboxkrnl.exe", 0x01C0, 0xFFCAC000}, {"xboxkrnl.exe", 0x01C1, 0xFFCAB000}, {"xboxkrnl.exe", 0x01AE, 0x30008000},
    {"xboxkrnl.exe", 0x0156, 0x30004000}, {"xboxkrnl.exe", 0x0193, 0x30006000}, {"xboxkrnl.exe", 0x00AD, 0x3000A000},
};

}  // namespace

namespace rex::runtime {

bool XexModule::Load(const std::string& xex_path, const std::string& image_path, ExportResolver& resolver) {
  const std::vector<uint8_t> x = ReadFile(xex_path);
  std::vector<uint8_t>& m = memory_->image;
  m = ReadFile(image_path);
  if (x.size() < 0x200 || std::memcmp(x.data(), "XEX2", 4) || m.size() < 0x1000) return false;
  const uint32_t header_size = Be<uint32_t>(&x[8]), security = Be<uint32_t>(&x[0x10]), count = Be<uint32_t>(&x[0x14]);
  if (header_size > x.size() || security + 0x184 > header_size || 0x18 + uint64_t(count) * 8 > header_size) return false;
  size_ = Be<uint32_t>(&x[security + 4]);
  base_ = Be<uint32_t>(&x[security + 0x110]);
  export_table_ = Be<uint32_t>(&x[security + 0x160]);
  uint32_t imports = 0;
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t key = Be<uint32_t>(&x[0x18 + 8 * i]), value = Be<uint32_t>(&x[0x1C + 8 * i]);
    if (key == 0x00010201) base_ = value;
    if (key == 0x00010100) entry_ = value;
    if (key == 0x000103FF) imports = value;
  }
  m.resize(size_);
  memory_->base = base_;

  // The PE header (little endian): the sections, and where the unwind table is
  const uint32_t pe = Le<uint32_t>(&m[0x3C]);
  if (std::memcmp(m.data(), "MZ", 2) || pe + 0xF8 > m.size() || std::memcmp(&m[pe], "PE\0\0", 4)) return false;
  const uint16_t sections = Le<uint16_t>(&m[pe + 6]), optional = Le<uint16_t>(&m[pe + 20]);
  time_ = Le<uint32_t>(&m[pe + 8]);
  exception_rva_ = Le<uint32_t>(&m[pe + 24 + 96 + 3 * 8]);
  exception_size_ = Le<uint32_t>(&m[pe + 24 + 96 + 3 * 8 + 4]);
  for (uint16_t i = 0; i < sections; ++i) {
    const uint8_t* s = &m[pe + 24 + optional + 40 * i];
    BinarySection section;
    section.name.assign(reinterpret_cast<const char*>(s), strnlen(reinterpret_cast<const char*>(s), 8));
    section.virtual_size = Le<uint32_t>(s + 8);
    const uint32_t rva = Le<uint32_t>(s + 12), flags = Le<uint32_t>(s + 36);
    section.virtual_address = base_ + rva;
    section.host_data = m.data() + std::min<size_t>(rva, m.size());
    section.executable = flags & 0x20000000;
    section.writable = flags & 0x80000000;
    binary_sections_.push_back(std::move(section));
  }

  // The imports: the kernel's functions by the place of their call stub, its variables filled in
  if (!imports) return true;
  const uint32_t size = Be<uint32_t>(&x[imports]), names_size = Be<uint32_t>(&x[imports + 4]), names = Be<uint32_t>(&x[imports + 8]);
  std::vector<std::string> libraries;
  for (uint32_t at = 0; at < names_size && libraries.size() < names;) {
    libraries.emplace_back(reinterpret_cast<const char*>(&x[imports + 12 + at]));
    at = (at + uint32_t(libraries.back().size()) + 1 + 3) & ~3u;
  }
  for (uint32_t at = 12 + names_size; at < size;) {
    const uint8_t* library = &x[imports + at];
    const uint32_t length = Be<uint32_t>(library);
    const uint16_t index = Be<uint16_t>(library + 0x24) & 0xFF, records = Be<uint16_t>(library + 0x26);
    if (!length || index >= libraries.size()) break;
    const std::string name = rex::string::utf8_find_base_name_from_guest_path(libraries[index]);
    std::map<uint16_t, uint32_t> stubs;
    for (uint16_t i = 0; i < records; ++i) {
      const uint32_t address = Be<uint32_t>(library + 0x28 + 4 * i);
      if (!address) continue;
      if (address < base_ || address - base_ + 4 > m.size()) return false;
      uint8_t* const slot = &m[address - base_];
      const uint32_t value = Be<uint32_t>(slot);
      const uint16_t ordinal = value & 0xFFFF;
      uint32_t& stub = stubs[ordinal];
      if (value >> 24 == 1) stub = address;
      const Export* e = value >> 24 == 0 ? resolver.GetExportByOrdinal(name, ordinal) : nullptr;
      if (!e || e->type != Export::Type::kVariable) continue;
      const auto* v = std::find_if(std::begin(kKernelVariables), std::end(kKernelVariables), [&](const KernelVariable& k) {
        return k.ordinal == ordinal && rex::string::utf8_find_base_name_from_guest_path(k.library) == name;
      });
      if (v == std::end(kKernelVariables)) {
        REXLOG_ERROR("the place of {}'s variable {:#x} ({}) isn't known", name, ordinal, e->name);
        return false;
      }
      for (int b = 0; b < 4; ++b) slot[b] = uint8_t(v->address >> (24 - 8 * b));
    }
    for (const auto& [ordinal, stub] : stubs)
      binary_symbols_.push_back({fmt::format("{}@{}", name, ordinal), stub, 16, BinarySymbolType::Import});
    at += length;
  }
  return true;
}

}  // namespace rex::runtime

namespace rex {

X_STATUS Runtime::Setup(const RuntimeConfig&) {
  static std::vector<runtime::Export> all[3] = {{
#include "kernel/export_table_pre.inc"
#include "kernel/xboxkrnl/export_table.inc"
#include "kernel/export_table_post.inc"
                                                },
                                                {
#include "kernel/export_table_pre.inc"
#include "kernel/xam/export_table.inc"
#include "kernel/export_table_post.inc"
                                                },
                                                {
#include "kernel/export_table_pre.inc"
#include "kernel/xbdm/export_table.inc"
#include "kernel/export_table_post.inc"
                                                }};
  static std::vector<runtime::Export*> tables[3];
  const char* const names[] = {"xboxkrnl.exe", "xam.xex", "xbdm.xex"};
  for (int i = 0; i < 3; ++i) {
    tables[i].clear();
    for (runtime::Export& e : all[i]) {
      if (tables[i].size() <= e.ordinal) tables[i].resize(e.ordinal + 1);
      tables[i][e.ordinal] = &e;
    }
    resolver_.RegisterTable(names[i], &tables[i]);
  }
  return X_STATUS_SUCCESS;
}

X_STATUS Runtime::LoadXexImage(std::string_view guest_path) {
  std::string path(guest_path.substr(guest_path.find(':') + 2));
  std::replace(path.begin(), path.end(), '\\', '/');
  path = game_root_ + "/" + path;
  auto module = std::make_shared<system::UserModule>(&memory_);
  if (!module->xex_module()->Load(path, path + ".image", resolver_)) return X_STATUS_UNSUCCESSFUL;
  kernel_state_.SetExecutable(std::move(module));
  return X_STATUS_SUCCESS;
}

}  // namespace rex

// ---- What the generator's files use of the platform layer
#include <cstdlib>
#include <optional>

#include <rex/filesystem.h>

namespace rex::filesystem {
std::FILE* OpenFile(const std::filesystem::path& path, const std::string_view mode) {
  return std::fopen(path.string().c_str(), std::string(mode).c_str());
}
}  // namespace rex::filesystem
namespace rex::platform::env {
std::optional<std::string> get(std::string_view name) {
  const char* v = std::getenv(std::string(name).c_str());
  return v ? std::optional<std::string>(v) : std::nullopt;
}
}  // namespace rex::platform::env
namespace rex::thread {
void set_current_thread_name(std::string_view) {}
}  // namespace rex::thread
namespace rex::syscount {
void Census(unsigned, uint64_t) {}
}  // namespace rex::syscount
