// The base's code generator alone, for a browser and for every system's build script: recompiler <manifest.toml>
// Makes the same files as `rexglue codegen --ignore-stamp <manifest.toml>`. Next to the manifest's default.xex there must
// be default.xex.image (light_runtime.cpp).
#include <cstdio>
#include <exception>

#include <rex/codegen/manifest.h>
#include <rex/codegen/project_recompiler.h>
#include <rex/version.h>

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: recompiler <manifest.toml>\n");
    return 2;
  }
  auto manifest = rex::codegen::ManifestConfig::Load(argv[1]);
  if (!manifest) {
    std::fprintf(stderr, "cannot read %s\n", argv[1]);
    return 1;
  }
  rex::codegen::ProjectRecompiler recompiler(std::move(*manifest));
  auto result = recompiler.Run({.ignoreStamp = true, .sdkVersion = REXGLUE_VERSION_FLOOR "-" REXGLUE_VERSION_CHANNEL});
  if (!result) {
    std::fprintf(stderr, "recompiling failed: %s\n", result.error().message.c_str());
    return 1;
  }
  std::printf("%zu files written\n", recompiler.writtenFiles().size());
  return 0;
}
