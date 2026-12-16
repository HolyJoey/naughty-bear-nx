// Stands in for libvulkan.so.1 on a PC: passes everything to the real one, but answers questions about the GPU the
// way dkvk does on the Switch (dkvk/profile.h). With DKVK_DUMP=<folder> it also saves every shader for tests/gpu/shaders.sh.
// With DKVK_ROUNDTRIP=<folder> every shader is passed through dkvk's GLSL (tests/gpu/roundtrip.cpp) and glslang first.
#include "../../dkvk/profile.h"

#include <dlfcn.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <vector>
#include <mutex>
#include <set>
#include <string>

namespace {

void* Real() {
  static void* lib = [] {
    void* l = dlopen("/usr/lib/x86_64-linux-gnu/libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!l) {
      fprintf(stderr, "dkvk filter: %s\n", dlerror());
      abort();
    }
    fprintf(stderr, "dkvk filter: the GPU is presented as the Switch's\n");
    return l;
  }();
  return lib;
}

VkInstance g_instance;

PFN_vkGetInstanceProcAddr RealGet() {
  static auto get = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(Real(), "vkGetInstanceProcAddr"));
  return get;
}

template <typename T>
T Next(const char* name) {
  return reinterpret_cast<T>(RealGet()(g_instance, name));
}
#define NEXT(name) Next<PFN_##name>(#name)

VkResult CreateInstance(const VkInstanceCreateInfo* info, const VkAllocationCallbacks* a, VkInstance* out) {
  VkResult r = reinterpret_cast<PFN_vkCreateInstance>(RealGet()(nullptr, "vkCreateInstance"))(info, a, out);
  if (r == VK_SUCCESS) {
    g_instance = *out;
  }
  return r;
}

void GetProperties(VkPhysicalDevice d, VkPhysicalDeviceProperties* p) {
  NEXT(vkGetPhysicalDeviceProperties)(d, p);
  p->apiVersion = dkvk::kApiVersion;
  strcpy(p->deviceName, dkvk::kDeviceName);
  dkvk::FillLimits(p->limits);
}

void GetProperties2(VkPhysicalDevice d, VkPhysicalDeviceProperties2* p) {
  NEXT(vkGetPhysicalDeviceProperties2)(d, p);
  p->properties.apiVersion = dkvk::kApiVersion;
  strcpy(p->properties.deviceName, dkvk::kDeviceName);
  dkvk::FillLimits(p->properties.limits);
}

void GetFeatures(VkPhysicalDevice, VkPhysicalDeviceFeatures* f) { dkvk::FillFeatures(*f); }

void GetFeatures2(VkPhysicalDevice d, VkPhysicalDeviceFeatures2* f) {
  NEXT(vkGetPhysicalDeviceFeatures2)(d, f);
  dkvk::FillFeatures(f->features);
}

void GetFormat(VkPhysicalDevice, VkFormat format, VkFormatProperties* p) { dkvk::FillFormat(format, *p); }

VkResult EnumerateExtensions(VkPhysicalDevice, const char*, uint32_t* count, VkExtensionProperties* out) {
  uint32_t total = std::size(dkvk::kDeviceExtensions);
  if (out) {
    total = std::min(total, *count);
    for (uint32_t i = 0; i < total; ++i) {
      out[i] = {};
      strcpy(out[i].extensionName, dkvk::kDeviceExtensions[i]);
      out[i].specVersion = 1;
    }
  }
  *count = total;
  return VK_SUCCESS;
}

VkResult CreateShaderModule(VkDevice d, const VkShaderModuleCreateInfo* info, const VkAllocationCallbacks* a,
                            VkShaderModule* out) {
  static const char* folder = getenv("DKVK_DUMP");
  if (folder) {
    uint64_t hash = 0xcbf29ce484222325;
    for (size_t i = 0; i < info->codeSize / 4; ++i) {
      hash = (hash ^ info->pCode[i]) * 0x100000001b3;
    }
    static std::mutex mutex;
    static std::set<uint64_t> seen;
    std::lock_guard lock(mutex);
    if (seen.insert(hash).second) {
      char name[32];
      snprintf(name, sizeof(name), "/%016lx.spv", hash);
      if (FILE* f = fopen((folder + std::string(name)).c_str(), "wb")) {
        fwrite(info->pCode, 1, info->codeSize, f);
        fclose(f);
      }
    }
  }
  static const char* roundtrip = getenv("DKVK_ROUNDTRIP");
  if (roundtrip) {
    uint64_t hash = 0xcbf29ce484222325;
    for (size_t i = 0; i < info->codeSize / 4; ++i) {
      hash = (hash ^ info->pCode[i]) * 0x100000001b3;
    }
    char name[64];
    snprintf(name, sizeof(name), "/%016lx", hash);
    const std::string base = roundtrip + std::string(name);
    std::ifstream done(base + ".out.spv", std::ios::binary);
    if (!done) {
      if (FILE* f = fopen((base + ".spv").c_str(), "wb")) {
        fwrite(info->pCode, 1, info->codeSize, f);
        fclose(f);
      }
      const std::string tool = getenv("DKVK_ROUNDTRIP_TOOL");
      const std::string command = tool + " " + base + ".spv " + base + ".glsl && glslangValidator -V --target-env vulkan1.1 -S " +
                                  "$(grep -q gl_Position " + base + ".glsl && echo vert || (grep -q gl_GlobalInvocationID\\|local_size " +
                                  base + ".glsl && echo comp || echo frag)) " + base + ".glsl -o " + base + ".out.spv > " + base + ".txt 2>&1";
      if (system(command.c_str()) != 0) {
        fprintf(stderr, "dkvk filter: roundtrip of %016lx failed (%s.txt), using the original\n", (unsigned long)hash, base.c_str());
        return NEXT(vkCreateShaderModule)(d, info, a, out);
      }
      done.open(base + ".out.spv", std::ios::binary);
    }
    std::vector<char> bytes((std::istreambuf_iterator<char>(done)), {});
    VkShaderModuleCreateInfo copy = *info;
    copy.codeSize = bytes.size();
    copy.pCode = reinterpret_cast<const uint32_t*>(bytes.data());
    return NEXT(vkCreateShaderModule)(d, &copy, a, out);
  }
  return NEXT(vkCreateShaderModule)(d, info, a, out);
}

PFN_vkVoidFunction Override(const char* name) {
#define OVERRIDE(vk, fn) \
  if (!strcmp(name, vk)) return reinterpret_cast<PFN_vkVoidFunction>(fn);
  OVERRIDE("vkGetPhysicalDeviceProperties", GetProperties)
  OVERRIDE("vkGetPhysicalDeviceProperties2", GetProperties2)
  OVERRIDE("vkGetPhysicalDeviceFeatures", GetFeatures)
  OVERRIDE("vkGetPhysicalDeviceFeatures2", GetFeatures2)
  OVERRIDE("vkGetPhysicalDeviceFormatProperties", GetFormat)
  OVERRIDE("vkEnumerateDeviceExtensionProperties", EnumerateExtensions)
  OVERRIDE("vkCreateShaderModule", CreateShaderModule)
  return nullptr;
}

PFN_vkVoidFunction GetDeviceProc(VkDevice d, const char* name) {
  if (auto f = Override(name)) {
    return f;
  }
  return NEXT(vkGetDeviceProcAddr)(d, name);
}

}  // namespace

extern "C" __attribute__((visibility("default"))) PFN_vkVoidFunction vkGetInstanceProcAddr(VkInstance i, const char* name) {
  if (!strcmp(name, "vkCreateInstance")) {
    return reinterpret_cast<PFN_vkVoidFunction>(CreateInstance);
  }
  if (!strcmp(name, "vkGetDeviceProcAddr")) {
    return reinterpret_cast<PFN_vkVoidFunction>(GetDeviceProc);
  }
  if (auto f = Override(name)) {
    return f;
  }
  return RealGet()(i, name);
}

extern "C" __attribute__((visibility("default"))) void vkDestroyInstance(VkInstance i, const VkAllocationCallbacks* a) {
  reinterpret_cast<PFN_vkDestroyInstance>(dlsym(Real(), "vkDestroyInstance"))(i, a);
}
