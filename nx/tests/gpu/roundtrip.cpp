// Turns a SPIR-V shader into the GLSL dkvk makes for the Switch, but for Vulkan (same sets and bindings), so the
// PC's GPU can draw with what our conversion makes: tells faults of the conversion from those of uam.
// roundtrip <in.spv> <out.glsl>
#include "../../dkvk/spirv_glsl.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

int main(int argc, char** argv) {
  if (argc != 3) {
    return 2;
  }
  std::ifstream in(argv[1], std::ios::binary);
  std::vector<char> bytes((std::istreambuf_iterator<char>(in)), {});
  std::vector<uint32_t> code(bytes.size() / 4);
  memcpy(code.data(), bytes.data(), code.size() * 4);
  dkvk::GlslShader shader;
  std::string error;
  if (!dkvk::ToGlsl(code.data(), code.size(), "main", shader, error, true)) {
    fprintf(stderr, "roundtrip: %s\n", error.c_str());
    return 1;
  }
  std::ofstream(argv[2]) << shader.source;
  return 0;
}
