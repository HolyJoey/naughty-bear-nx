// The instance, the device, the queue and what waits for it.
#include "objects.h"
#include "profile.h"

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <string_view>
#include <thread>
#include <unordered_map>

#ifdef __SWITCH__
#include <switch.h>
#endif

namespace dkvk {

std::atomic<uint64_t> g_fence_wait_ns{0};
std::atomic<uint64_t> g_submit_ns{0};

Device g_device;
Options g_options;

void Setup(Options options) { g_options = std::move(options); }

void Log(const char* format, ...) {
  char text[1024];
  va_list args;
  va_start(args, format);
  vsnprintf(text, sizeof(text), format, args);
  va_end(args);
  if (g_options.log) {
    g_options.log(text);
  } else {
    fprintf(stderr, "dkvk: %s\n", text);
  }
}

#ifdef __SWITCH__
// deko3d says only "kickoff failed" when the GPU service refuses a flush; this logs its error code. Linked with
// --wrap=nvGpuChannelKickoff (CMakeLists.txt).
extern "C" Result __real_nvGpuChannelKickoff(NvGpuChannel* channel);
extern "C" Result __wrap_nvGpuChannelKickoff(NvGpuChannel* channel) {
  const uint32_t entries = channel->num_entries;
  const Result result = __real_nvGpuChannelKickoff(channel);
  if (R_FAILED(result)) {
    static std::atomic<int> count{0};
    if (++count <= 20) {
      Log("GPU flush of %u entries refused: 0x%x (module %u, description %u)", entries, result, R_MODULE(result),
          R_DESCRIPTION(result));
    }
    TrailReport();
  }
  return result;
}
#endif

namespace {

// Handles that stand for the one thing there is
int g_instance, g_physical_device;

constexpr const char* kInstanceExtensions[] = {
    VK_KHR_SURFACE_EXTENSION_NAME,
#ifdef __SWITCH__
    "VK_NN_vi_surface",
#else
    "VK_KHR_xcb_surface",
    "VK_KHR_wayland_surface",
#endif
};

void OnMessage(void*, const char* context, DkResult result, const char* message) {
  static std::atomic<int> count{0};
  const int n = ++count;
  if (n <= 200) {
    Log("deko3d %s in %s: %s (%d)%s", result == DkResult_Success ? "note" : "error", context, message ? message : "", result,
        n == 200 ? "; that's enough of these" : "");
  }
}

template <typename T>
VkResult List(const T* items, uint32_t total, uint32_t* count, T* out) {
  if (!out) {
    *count = total;
    return VK_SUCCESS;
  }
  const uint32_t n = std::min(*count, total);
  std::copy_n(items, n, out);
  *count = n;
  return n < total ? VK_INCOMPLETE : VK_SUCCESS;
}

VkResult ListExtensions(const char* const* names, uint32_t total, uint32_t* count, VkExtensionProperties* out) {
  std::vector<VkExtensionProperties> list(total);
  for (uint32_t i = 0; i < total; ++i) {
    snprintf(list[i].extensionName, sizeof(list[i].extensionName), "%s", names[i]);
    list[i].specVersion = 1;
  }
  return List(list.data(), total, count, out);
}

// --- instance ---

VKAPI_ATTR VkResult VKAPI_CALL EnumerateInstanceVersion(uint32_t* version) {
  *version = kApiVersion;
  return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL EnumerateInstanceExtensionProperties(const char*, uint32_t* count, VkExtensionProperties* out) {
  return ListExtensions(kInstanceExtensions, std::size(kInstanceExtensions), count, out);
}

VKAPI_ATTR VkResult VKAPI_CALL EnumerateInstanceLayerProperties(uint32_t* count, VkLayerProperties*) {
  *count = 0;
  return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL CreateInstance(const VkInstanceCreateInfo*, const VkAllocationCallbacks*, VkInstance* out) {
  *out = To<VkInstance>(&g_instance);
  return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL DestroyInstance(VkInstance, const VkAllocationCallbacks*) {}

VKAPI_ATTR VkResult VKAPI_CALL EnumeratePhysicalDevices(VkInstance, uint32_t* count, VkPhysicalDevice* out) {
  const auto device = To<VkPhysicalDevice>(&g_physical_device);
  return List(&device, 1, count, out);
}

VKAPI_ATTR void VKAPI_CALL GetPhysicalDeviceFeatures(VkPhysicalDevice, VkPhysicalDeviceFeatures* f) { FillFeatures(*f); }

VKAPI_ATTR void VKAPI_CALL GetPhysicalDeviceFeatures2(VkPhysicalDevice, VkPhysicalDeviceFeatures2* f) {
  FillFeatures(f->features);
  for (auto* s = static_cast<VkBaseOutStructure*>(f->pNext); s; s = s->pNext) {
    if (s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES) {
      reinterpret_cast<VkPhysicalDeviceDynamicRenderingFeatures*>(s)->dynamicRendering = VK_TRUE;
    }
  }
}

VKAPI_ATTR void VKAPI_CALL GetPhysicalDeviceProperties(VkPhysicalDevice, VkPhysicalDeviceProperties* p) {
  *p = {};
  p->apiVersion = kApiVersion;
  p->driverVersion = VK_MAKE_API_VERSION(0, 0, 1, 0);
  p->vendorID = 0x10DE;
  p->deviceID = 0x92B;
  p->deviceType = VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
  snprintf(p->deviceName, sizeof(p->deviceName), "%s", kDeviceName);
  p->limits.bufferImageGranularity = 1;
  p->limits.maxMemoryAllocationCount = 4096;
  p->limits.maxBoundDescriptorSets = kMaxSets;
  p->limits.maxColorAttachments = DK_MAX_RENDER_TARGETS;
  p->limits.maxViewports = 1;
  p->limits.maxTexelBufferElements = 1 << 27;
  p->limits.minMemoryMapAlignment = 4096;
  FillLimits(p->limits);
}

VKAPI_ATTR void VKAPI_CALL GetPhysicalDeviceProperties2(VkPhysicalDevice d, VkPhysicalDeviceProperties2* p) {
  GetPhysicalDeviceProperties(d, &p->properties);
}

VKAPI_ATTR void VKAPI_CALL GetPhysicalDeviceFormatProperties(VkPhysicalDevice, VkFormat format, VkFormatProperties* p) {
  FillFormat(format, *p);
}

VKAPI_ATTR void VKAPI_CALL GetPhysicalDeviceQueueFamilyProperties(VkPhysicalDevice, uint32_t* count, VkQueueFamilyProperties* out) {
  const VkQueueFamilyProperties family{VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT, 1, 64, {1, 1, 1}};
  List(&family, 1, count, out);
}

VKAPI_ATTR VkResult VKAPI_CALL EnumerateDeviceExtensionProperties(VkPhysicalDevice, const char*, uint32_t* count,
                                                                  VkExtensionProperties* out) {
  return ListExtensions(kDeviceExtensions, std::size(kDeviceExtensions), count, out);
}

// --- device ---

VKAPI_ATTR VkResult VKAPI_CALL CreateDevice(VkPhysicalDevice, const VkDeviceCreateInfo*, const VkAllocationCallbacks*, VkDevice* out) {
  Device& d = g_device;
  DkDeviceMaker device_maker;
  dkDeviceMakerDefaults(&device_maker);
  device_maker.cbDebug = OnMessage;
  d.device = dkDeviceCreate(&device_maker);
  if (!d.device) {
    return VK_ERROR_INITIALIZATION_FAILED;
  }

  DkQueueMaker queue_maker;
  dkQueueMakerDefaults(&queue_maker, d.device);
  queue_maker.flags = DkQueueFlags_Graphics | DkQueueFlags_Compute | DkQueueFlags_HighPrio |
                      DkQueueFlags_DisableZcull;  // an optimization for later
  queue_maker.commandMemorySize = 4 << 20;
  queue_maker.flushThreshold = 256 << 10;
  queue_maker.perWarpScratchMemorySize = 32 << 10;  // for shaders that need more registers than there are
  d.queue = dkQueueCreate(&queue_maker);
  if (!d.queue) {
    return VK_ERROR_INITIALIZATION_FAILED;
  }

  d.images.Create(16384);
  d.samplers.Create(2048);

  // Number 0 of both tables: a black pixel
  DkImageLayoutMaker layout_maker;
  dkImageLayoutMakerDefaults(&layout_maker, d.device);
  layout_maker.format = DkImageFormat_RGBA8_Unorm;
  layout_maker.dimensions[0] = layout_maker.dimensions[1] = 1;
  DkImageLayout layout;
  dkImageLayoutInitialize(&layout, &layout_maker);
  if (const VkResult result = CreateMemory(static_cast<uint32_t>(dkImageLayoutGetSize(&layout)),
                                           DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image |
                                               DkMemBlockFlags_ZeroFillInit,
                                           d.blank_memory)) {
    return result;
  }
  dkImageInitialize(&d.blank, &layout, d.blank_memory.block, 0);
  DkImageView view;
  dkImageViewDefaults(&view, &d.blank);
  DkImageDescriptor image_descriptor;
  dkImageDescriptorInitialize(&image_descriptor, &view, false, false);
  d.images.Add(image_descriptor);
  DkSampler sampler;
  dkSamplerDefaults(&sampler);
  DkSamplerDescriptor sampler_descriptor;
  dkSamplerDescriptorInitialize(&sampler_descriptor, &sampler);
  d.samplers.Add(sampler_descriptor);

  *out = To<VkDevice>(&d);
  return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL DestroyDevice(VkDevice, const VkAllocationCallbacks*) {
  Device& d = g_device;
  dkQueueWaitIdle(d.queue);
  dkQueueDestroy(d.queue);
  d.command_chunks.Clear();
  d.data_chunks.Clear();
  d.images.Destroy();
  d.samplers.Destroy();
  DestroyMemory(d.blank_memory);
  // The device itself stays: the shaders' memory belongs to it, and the program is about to end
  d.queue = nullptr;
}

VKAPI_ATTR void VKAPI_CALL GetDeviceQueue(VkDevice, uint32_t, uint32_t, VkQueue* out) { *out = To<VkQueue>(&g_device); }

// --- fences and semaphores ---

VKAPI_ATTR VkResult VKAPI_CALL CreateFence(VkDevice, const VkFenceCreateInfo* info, const VkAllocationCallbacks*, VkFence* out) {
  auto* fence = new Fence;
  fence->state = info->flags & VK_FENCE_CREATE_SIGNALED_BIT ? Fence::kSignaled : Fence::kUnsignaled;
  *out = To<VkFence>(fence);
  return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL DestroyFence(VkDevice, VkFence fence, const VkAllocationCallbacks*) { delete From<Fence>(fence); }

VKAPI_ATTR VkResult VKAPI_CALL ResetFences(VkDevice, uint32_t count, const VkFence* fences) {
  for (uint32_t i = 0; i < count; ++i) {
    From<Fence>(fences[i])->state = Fence::kUnsignaled;
  }
  return VK_SUCCESS;
}

/// Negative: as long as it takes.
VkResult Wait(Fence& fence, int64_t timeout_ns) {
  using Clock = std::chrono::steady_clock;
  const auto start = Clock::now();
  for (;;) {
    const int state = fence.state.load(std::memory_order_acquire);
    if (state == Fence::kSignaled) {
      return VK_SUCCESS;
    }
    const int64_t left = timeout_ns < 0 ? 1000000000 : timeout_ns - (Clock::now() - start).count();
    if (state == Fence::kSubmitted) {
      const DkResult result = dkFenceWait(&fence.fence, std::max<int64_t>(left, 0));
      if (result == DkResult_Success) {
        fence.state.store(Fence::kSignaled, std::memory_order_release);
        return VK_SUCCESS;
      }
      if (result != DkResult_Timeout || dkQueueIsInErrorState(g_device.queue)) {
        return VK_ERROR_DEVICE_LOST;
      }
    } else if (left > 0) {
      std::this_thread::sleep_for(std::chrono::microseconds(100));  // not handed in yet
    }
    if (timeout_ns >= 0 && (Clock::now() - start).count() >= timeout_ns) {
      return VK_TIMEOUT;
    }
  }
}

VKAPI_ATTR VkResult VKAPI_CALL GetFenceStatus(VkDevice, VkFence fence) {
  const VkResult result = Wait(*From<Fence>(fence), 0);
  return result == VK_TIMEOUT ? VK_NOT_READY : result;
}

VkResult WaitForFencesTimed(VkDevice, uint32_t count, const VkFence* fences, VkBool32 all, uint64_t timeout);

VKAPI_ATTR VkResult VKAPI_CALL WaitForFences(VkDevice device, uint32_t count, const VkFence* fences, VkBool32 all, uint64_t timeout) {
  const auto began = std::chrono::steady_clock::now();
  const VkResult result = WaitForFencesTimed(device, count, fences, all, timeout);
  g_fence_wait_ns += static_cast<uint64_t>((std::chrono::steady_clock::now() - began).count());
  return result;
}

VkResult WaitForFencesTimed(VkDevice, uint32_t count, const VkFence* fences, VkBool32 all, uint64_t timeout) {
  const int64_t total = timeout > INT64_MAX ? -1 : static_cast<int64_t>(timeout);
  const auto start = std::chrono::steady_clock::now();
  const auto left = [&] {
    return total < 0 ? total : std::max<int64_t>(0, total - (std::chrono::steady_clock::now() - start).count());
  };
  if (all || count == 1) {
    for (uint32_t i = 0; i < count; ++i) {
      if (const VkResult result = Wait(*From<Fence>(fences[i]), left())) {
        return result;
      }
    }
    return VK_SUCCESS;
  }
  for (;;) {
    for (uint32_t i = 0; i < count; ++i) {
      const VkResult result = Wait(*From<Fence>(fences[i]), 0);
      if (result != VK_TIMEOUT) {
        return result;
      }
    }
    if (!left()) {
      return VK_TIMEOUT;
    }
    std::this_thread::sleep_for(std::chrono::microseconds(100));
  }
}

VKAPI_ATTR VkResult VKAPI_CALL CreateSemaphore(VkDevice, const VkSemaphoreCreateInfo*, const VkAllocationCallbacks*, VkSemaphore* out) {
  *out = To<VkSemaphore>(new Semaphore);
  return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL DestroySemaphore(VkDevice, VkSemaphore semaphore, const VkAllocationCallbacks*) {
  delete From<Semaphore>(semaphore);
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetInstanceProcAddr(VkInstance, const char* name);
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetDeviceProcAddr(VkDevice, const char* name) { return GetInstanceProcAddr(nullptr, name); }

PFN_vkVoidFunction Find(std::string_view name) {
  static const auto functions = [] {
    std::unordered_map<std::string_view, PFN_vkVoidFunction> map;
    for (const auto* list : {&kDeviceFunctions, &kResourceFunctions, &kPipelineFunctions, &kCommandFunctions, &kScreenFunctions}) {
      for (const Entry& entry : *list) {
        map.emplace(entry.name, entry.function);
      }
    }
    return map;
  }();
  const auto it = functions.find(name);
  return it == functions.end() ? nullptr : it->second;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetInstanceProcAddr(VkInstance, const char* name) {
  const auto function = Find(name);
  if (!function) {
    Log("%s isn't here", name);
  }
  return function;
}

}  // namespace

const std::vector<Entry> kDeviceFunctions = {
    DKVK_ENTRY(GetInstanceProcAddr),
    DKVK_ENTRY(GetDeviceProcAddr),
    DKVK_ENTRY(EnumerateInstanceVersion),
    DKVK_ENTRY(EnumerateInstanceExtensionProperties),
    DKVK_ENTRY(EnumerateInstanceLayerProperties),
    DKVK_ENTRY(CreateInstance),
    DKVK_ENTRY(DestroyInstance),
    DKVK_ENTRY(EnumeratePhysicalDevices),
    DKVK_ENTRY(GetPhysicalDeviceFeatures),
    DKVK_ENTRY(GetPhysicalDeviceFeatures2),
    DKVK_ENTRY(GetPhysicalDeviceProperties),
    DKVK_ENTRY(GetPhysicalDeviceProperties2),
    DKVK_ENTRY(GetPhysicalDeviceFormatProperties),
    DKVK_ENTRY(GetPhysicalDeviceQueueFamilyProperties),
    DKVK_ENTRY(EnumerateDeviceExtensionProperties),
    DKVK_ENTRY(CreateDevice),
    DKVK_ENTRY(DestroyDevice),
    DKVK_ENTRY(GetDeviceQueue),
    DKVK_ENTRY(CreateFence),
    DKVK_ENTRY(DestroyFence),
    DKVK_ENTRY(ResetFences),
    DKVK_ENTRY(GetFenceStatus),
    DKVK_ENTRY(WaitForFences),
    DKVK_ENTRY(CreateSemaphore),
    DKVK_ENTRY(DestroySemaphore),
};

}  // namespace dkvk

extern "C" void* dkvkGetSymbol(const char* name) { return reinterpret_cast<void*>(dkvk::Find(name)); }
