// Compiles saved shaders (.spv) the way dkvk does and puts them in a cache file for it.
// shaders <cache file> <folder for the GLSL, or -> <files...>
#include "../../dkvk/shader_cache.h"

#include "spirv_cross.hpp"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>

int main(int argc, char** argv) {
  dkvk::ShaderCache cache;
  cache.Load(argv[1]);
  int good = 0, bad = 0;
  for (int i = 3; i < argc; ++i) {
    std::ifstream f(argv[i], std::ios::binary);
    const std::string bytes{std::istreambuf_iterator<char>(f), {}};
    std::vector<uint32_t> code(bytes.size() / 4);
    memcpy(code.data(), bytes.data(), code.size() * 4);
    const uint64_t key = dkvk::ShaderKey(code.data(), code.size());
    if (cache.Find(key)) {
      ++good;
      continue;
    }
    std::string error;
    if (strcmp(argv[2], "-")) {
      dkvk::GlslShader glsl;
      const auto entry = spirv_cross::Compiler(code).get_entry_points_and_stages()[0];
      dkvk::ToGlsl(code.data(), code.size(), entry.name.c_str(), glsl, error);
      char name[32];
      snprintf(name, sizeof(name), "/%016llx.glsl", static_cast<unsigned long long>(key));
      std::ofstream(argv[2] + std::string(name)) << glsl.source;
    }
    dkvk::CompiledShader shader;
    if (!dkvk::CompileShader(code.data(), code.size(), shader, error)) {
      printf("%s: %s\n", argv[i], error.c_str());
      ++bad;
      continue;
    }
    cache.Add(key, std::move(shader), argv[1]);
    ++good;
  }
  printf("%d good, %d bad\n", good, bad);
  return bad != 0;
}
