#include "shader_cache.h"

#include <cstdio>
#include <cstring>

namespace dkvk {

namespace {

constexpr char kMagic[8] = {'D', 'K', 'V', 'K', 'S', 'H', 'D', 'R'};

struct FileHeader {
  char magic[8];
  uint32_t version;
  uint32_t reserved;
};

struct Record {
  uint64_t key;
  uint32_t dksh_size;
  uint16_t push_constant_size;
  uint8_t push_constant_slot;
  uint8_t slot_count;
};
static_assert(sizeof(Record) == 16 && sizeof(SlotUse) == 6);

struct Closer {
  void operator()(FILE* f) const { fclose(f); }
};
using File = std::unique_ptr<FILE, Closer>;

bool HasHeader(FILE* f) {
  FileHeader header;
  return fread(&header, sizeof(header), 1, f) == 1 && !memcmp(header.magic, kMagic, sizeof(kMagic)) &&
         header.version == kCacheVersion;
}

}  // namespace

size_t ShaderCache::Load(const std::string& path) {
  File f(fopen(path.c_str(), "rb"));
  if (!f) {
    return 0;
  }
  setvbuf(f.get(), nullptr, _IOFBF, 1 << 20);
  if (!HasHeader(f.get())) {
    return 0;
  }
  size_t added = 0;
  Record record;
  std::lock_guard lock(mutex_);
  while (fread(&record, sizeof(record), 1, f.get()) == 1) {
    CompiledShader shader;
    shader.slots.resize(record.slot_count);
    shader.push_constant_slot = record.push_constant_slot;
    shader.push_constant_size = record.push_constant_size;
    if (record.dksh_size > (16u << 20)) {
      break;
    }
    shader.dksh.resize(record.dksh_size);
    if (fread(shader.slots.data(), sizeof(SlotUse), shader.slots.size(), f.get()) != shader.slots.size() ||
        fread(shader.dksh.data(), 1, shader.dksh.size(), f.get()) != shader.dksh.size()) {
      break;  // cut off while it was written
    }
    added += shaders_.try_emplace(record.key, std::make_shared<const CompiledShader>(std::move(shader))).second;
  }
  return added;
}

std::shared_ptr<const CompiledShader> ShaderCache::Find(uint64_t key) {
  std::lock_guard lock(mutex_);
  const auto it = shaders_.find(key);
  return it == shaders_.end() ? nullptr : it->second;
}

std::shared_ptr<const CompiledShader> ShaderCache::Add(uint64_t key, CompiledShader shader, const std::string& path) {
  std::lock_guard lock(mutex_);
  const auto [it, is_new] = shaders_.try_emplace(key);
  if (!is_new) {
    return it->second;
  }
  it->second = std::make_shared<const CompiledShader>(std::move(shader));
  const CompiledShader& s = *it->second;
  if (!path.empty()) {
    bool good = false;
    if (File old{fopen(path.c_str(), "rb")}) {
      good = HasHeader(old.get());
    }
    if (File f{fopen(path.c_str(), good ? "ab" : "wb")}) {
      std::string bytes;
      if (!good) {
        FileHeader header{{}, kCacheVersion, 0};
        memcpy(header.magic, kMagic, sizeof(kMagic));
        bytes.append(reinterpret_cast<const char*>(&header), sizeof(header));
      }
      const Record record{key, static_cast<uint32_t>(s.dksh.size()), static_cast<uint16_t>(s.push_constant_size),
                          s.push_constant_slot, static_cast<uint8_t>(s.slots.size())};
      bytes.append(reinterpret_cast<const char*>(&record), sizeof(record));
      bytes.append(reinterpret_cast<const char*>(s.slots.data()), s.slots.size() * sizeof(SlotUse));
      bytes.append(reinterpret_cast<const char*>(s.dksh.data()), s.dksh.size());
      fwrite(bytes.data(), 1, bytes.size(), f.get());
    }
  }
  return it->second;
}

}  // namespace dkvk
