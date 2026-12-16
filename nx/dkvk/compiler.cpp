// SPIR-V -> GLSL (spirv_glsl.cpp) -> Maxwell code (uam).
#include "shader_cache.h"

#include "spirv_cross.hpp"
#include "uam_lib.h"

#include <pthread.h>

namespace dkvk {

namespace {

struct Job {
  const uint32_t* code;
  size_t words;
  CompiledShader* out;
  std::string* error;
  bool ok = false;
};

uamlib::Stage StageOf(spv::ExecutionModel model) {
  switch (model) {
    case spv::ExecutionModelVertex: return uamlib::STAGE_VERTEX;
    case spv::ExecutionModelTessellationControl: return uamlib::STAGE_TESS_CTRL;
    case spv::ExecutionModelTessellationEvaluation: return uamlib::STAGE_TESS_EVAL;
    case spv::ExecutionModelGeometry: return uamlib::STAGE_GEOMETRY;
    case spv::ExecutionModelFragment: return uamlib::STAGE_FRAGMENT;
    default: return uamlib::STAGE_COMPUTE;
  }
}

bool Compile(Job& job) try {
  const auto entry = spirv_cross::Compiler(job.code, job.words).get_entry_points_and_stages()[0];
  GlslShader glsl;
  if (!ToGlsl(job.code, job.words, entry.name.c_str(), glsl, *job.error)) {
    return false;
  }
  uamlib::set_mul_zero_wins(true);
  // No dual issue: uam pairs instructions that Maxwell then runs wrongly (the bear's skinning shaders, which read
  // bones from memory, threw some of its vertices across the screen in some frames; Godot lost colour channels)
  uamlib::set_options(3, 0);
  job.out->dksh = uamlib::compile(StageOf(entry.execution_model), glsl.source.c_str());
  if (job.out->dksh.empty()) {
    *job.error = "uam failed";
    return false;
  }
  job.out->slots = std::move(glsl.slots);
  job.out->push_constant_slot = glsl.push_constant_slot;
  job.out->push_constant_size = glsl.push_constant_size;
  return true;
} catch (const std::exception& e) {
  *job.error = e.what();
  return false;
}

void* Run(void* arg) {
  auto* job = static_cast<Job*>(arg);
  job->ok = Compile(*job);
  return nullptr;
}

}  // namespace

bool CompileShader(const uint32_t* code, size_t words, CompiledShader& out, std::string& error) {
  static std::mutex mutex;  // uam keeps global state
  std::lock_guard lock(mutex);
  Job job{code, words, &out, &error};
  // uam goes deep into long shaders, deeper than the stack of the threads that ask
  pthread_attr_t attributes;
  pthread_attr_init(&attributes);
  pthread_attr_setstacksize(&attributes, 8 << 20);
  pthread_t thread;
  const int result = pthread_create(&thread, &attributes, Run, &job);
  pthread_attr_destroy(&attributes);
  if (result) {
    error = "no thread for uam";
    return false;
  }
  pthread_join(thread, nullptr);
  return job.ok;
}

}  // namespace dkvk
