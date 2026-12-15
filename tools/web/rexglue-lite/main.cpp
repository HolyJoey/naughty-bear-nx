// rexglue-lite: rexglue's code generator alone, with the light XEX loader (no Xbox runtime), for a build that runs in
// a browser. Usage: rexglue-lite <manifest.toml> [threads]. Makes the same files as `rexglue codegen <manifest>`.

#include <cstdio>
#include <cstdlib>
#include <string>
#if defined(__wasi__)
#include <unistd.h>
#endif

#include <rex/version.h>

#include "codegen/manifest.h"
#include "codegen/project_recompiler.h"

int main(int argc, char** argv) {
#if defined(__wasi__)
  // A WASI program starts in /. The page (or wasi-run.mjs) says where it was started in PWD.
  if (const char* pwd = std::getenv("PWD"); pwd && *pwd) {
    chdir(pwd);
  }
#endif
  if (argc < 2) {
    std::fprintf(stderr, "usage: rexglue-lite <manifest.toml> [threads]\n");
    return 2;
  }
  const std::filesystem::path manifest_path = argv[1];
  auto manifest = rex::codegen::ManifestConfig::Load(manifest_path);
  if (!manifest) {
    std::fprintf(stderr, "Failed to load the manifest %s\n", argv[1]);
    return 1;
  }
  rex::codegen::ProjectRecompiler recompiler(std::move(*manifest));
  rex::codegen::ProjectRecompilerOptions opts{
      .threads = argc > 2 ? static_cast<u32>(std::atoi(argv[2])) : 0u,
      .sdk_version = REXGLUE_VERSION_FLOOR "-" REXGLUE_VERSION_CHANNEL,
  };
  auto result = recompiler.Run(opts);
  if (!result) {
    std::fprintf(stderr, "Recompiling failed: %s\n", result.error().message.c_str());
    return 1;
  }
  std::printf("Codegen summary: %zu written, %zu unchanged, %zu deleted\n", recompiler.GetWrittenFiles().size(),
              recompiler.GetUnchangedFiles().size(), recompiler.GetDeletedFiles().size());
  if (!rex::codegen::ManifestConfig::WriteSDKVersionStamp(manifest_path, REXGLUE_VERSION_FLOOR)) {
    std::fprintf(stderr, "Could not stamp the manifest's sdk_version\n");
  }
  return 0;
}
