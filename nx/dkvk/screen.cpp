// The screen: surface and swapchain.
#include "objects.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

#include <sys/stat.h>

#ifdef __SWITCH__
#include <switch.h>
#include <vulkan/vulkan_vi.h>
#endif

namespace dkvk {

namespace {

constexpr uint32_t kMinImages = 2, kMaxImages = 3;

#ifdef __SWITCH__
VKAPI_ATTR VkResult VKAPI_CALL CreateViSurfaceNN(VkInstance, const VkViSurfaceCreateInfoNN* info, const VkAllocationCallbacks*,
                                                 VkSurfaceKHR* out) {
  *out = To<VkSurfaceKHR>(new Surface{info->window});
  return VK_SUCCESS;
}

VkExtent2D ScreenSize() {
  return appletGetOperationMode() == AppletOperationMode_Console ? VkExtent2D{1920, 1080} : VkExtent2D{1280, 720};
}
#else
// tests/gpu/deko3d_standin.cpp: any window will do, nothing is shown
VKAPI_ATTR VkResult VKAPI_CALL CreateAnySurface(VkInstance, const void*, const VkAllocationCallbacks*, VkSurfaceKHR* out) {
  static int window;
  *out = To<VkSurfaceKHR>(new Surface{&window});
  return VK_SUCCESS;
}

VkExtent2D ScreenSize() { return {1280, 720}; }
#endif

VKAPI_ATTR void VKAPI_CALL DestroySurfaceKHR(VkInstance, VkSurfaceKHR surface, const VkAllocationCallbacks*) { delete From<Surface>(surface); }

VKAPI_ATTR VkResult VKAPI_CALL GetPhysicalDeviceSurfaceSupportKHR(VkPhysicalDevice, uint32_t, VkSurfaceKHR, VkBool32* out) {
  *out = VK_TRUE;
  return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL GetPhysicalDeviceSurfaceCapabilitiesKHR(VkPhysicalDevice, VkSurfaceKHR, VkSurfaceCapabilitiesKHR* c) {
  *c = {};
  c->minImageCount = kMinImages;
  c->maxImageCount = kMaxImages;
  c->currentExtent = ScreenSize();
  c->minImageExtent = {1, 1};
  c->maxImageExtent = {1920, 1080};
  c->maxImageArrayLayers = 1;
  c->supportedTransforms = c->currentTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
  c->supportedCompositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
  c->supportedUsageFlags = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
  return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL GetPhysicalDeviceSurfaceFormatsKHR(VkPhysicalDevice, VkSurfaceKHR, uint32_t* count, VkSurfaceFormatKHR* out) {
  if (out && *count) {
    out[0] = {VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
  }
  *count = 1;
  return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL GetPhysicalDeviceSurfacePresentModesKHR(VkPhysicalDevice, VkSurfaceKHR, uint32_t* count, VkPresentModeKHR* out) {
  if (out && *count) {
    out[0] = VK_PRESENT_MODE_FIFO_KHR;
  }
  *count = 1;
  return VK_SUCCESS;
}

void Destroy(Swapchain& s) {
  {
    std::lock_guard lock(g_device.queue_mutex);
    dkQueueWaitIdle(g_device.queue);
  }
  if (s.swapchain) {
    dkSwapchainDestroy(s.swapchain);
  }
  s.swapchain = nullptr;
  s.window = nullptr;
  DestroyMemory(s.memory);
}

VKAPI_ATTR VkResult VKAPI_CALL CreateSwapchainKHR(VkDevice, const VkSwapchainCreateInfoKHR* info, const VkAllocationCallbacks*,
                                                  VkSwapchainKHR* out) {
  if (auto* old = From<Swapchain>(info->oldSwapchain)) {
    Destroy(*old);  // the window has room for one
  }
  auto s = std::make_unique<Swapchain>();
  s->screen = ScreenSize();
  const uint32_t count = std::clamp(info->minImageCount, kMinImages, kMaxImages);
  uint32_t image_size = 0;
  for (uint32_t i = 0; i < count; ++i) {
    auto image = std::make_unique<Image>();
    image->format = FindFormat(info->imageFormat);
    image->extent = {info->imageExtent.width, info->imageExtent.height, 1};
    image->usage = info->imageUsage;
    DkImageLayoutMaker maker;
    dkImageLayoutMakerDefaults(&maker, g_device.device);
    maker.flags = DkImageFlags_UsageRender | DkImageFlags_UsagePresent;
    maker.format = image->format->dk;
    maker.dimensions[0] = image->extent.width;
    maker.dimensions[1] = image->extent.height;
    dkImageLayoutInitialize(&image->layout, &maker);
    image_size = AlignUp(static_cast<uint32_t>(dkImageLayoutGetSize(&image->layout)),
                         std::max<uint32_t>(dkImageLayoutGetAlignment(&image->layout), DK_MEMBLOCK_ALIGNMENT));
    s->images.push_back(std::move(image));
  }
  if (const VkResult result = CreateMemory(image_size * count, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image, s->memory)) {
    return result;
  }
  for (uint32_t i = 0; i < count; ++i) {
    dkImageInitialize(&s->images[i]->image, &s->images[i]->layout, s->memory.block, i * image_size);
  }
  s->window = From<Surface>(info->surface)->window;
  *out = To<VkSwapchainKHR>(s.release());
  return VK_SUCCESS;
}

/// Puts the images on the screen.
bool TakeScreen(Swapchain& s) {
  if (g_options.take_screen) {
    std::exchange(g_options.take_screen, nullptr)();
  }
  std::vector<const DkImage*> images;
  for (const auto& image : s.images) {
    images.push_back(&image->image);
  }
  DkSwapchainMaker maker;
  dkSwapchainMakerDefaults(&maker, g_device.device, s.window, images.data(), static_cast<uint32_t>(images.size()));
  s.swapchain = dkSwapchainCreate(&maker);
  if (!s.swapchain) {
    Log("the screen isn't available");
    return false;
  }
  dkSwapchainSetSwapInterval(s.swapchain, 1);
  Log("%ux%u pictures on the screen", s.images[0]->extent.width, s.images[0]->extent.height);
  return true;
}

VKAPI_ATTR void VKAPI_CALL DestroySwapchainKHR(VkDevice, VkSwapchainKHR handle, const VkAllocationCallbacks*) {
  if (auto* s = From<Swapchain>(handle)) {
    if (s->window) {
      Destroy(*s);
    }
    delete s;
  }
}

VKAPI_ATTR VkResult VKAPI_CALL GetSwapchainImagesKHR(VkDevice, VkSwapchainKHR handle, uint32_t* count, VkImage* out) {
  const auto* s = From<Swapchain>(handle);
  const auto total = static_cast<uint32_t>(s->images.size());
  if (!out) {
    *count = total;
    return VK_SUCCESS;
  }
  *count = std::min(*count, total);
  for (uint32_t i = 0; i < *count; ++i) {
    out[i] = To<VkImage>(s->images[i].get());
  }
  return *count < total ? VK_INCOMPLETE : VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL AcquireNextImageKHR(VkDevice, VkSwapchainKHR handle, uint64_t, VkSemaphore semaphore_handle,
                                                   VkFence fence_handle, uint32_t* index) {
  auto* s = From<Swapchain>(handle);
  if (!s->window) {
    return VK_ERROR_OUT_OF_DATE_KHR;
  }
  // In or out of the dock: the runtime makes a new swapchain of the new size
  const VkExtent2D size = ScreenSize();
  if (size.width != s->screen.width || size.height != s->screen.height) {
    return VK_ERROR_OUT_OF_DATE_KHR;
  }
  if (!s->swapchain && g_options.has_picture && !g_options.has_picture()) {
    std::this_thread::sleep_for(std::chrono::milliseconds(16));
    if (auto* f = From<Fence>(fence_handle)) {
      f->state.store(Fence::kSignaled, std::memory_order_release);
    }
    *index = s->next++ % s->images.size();
    return VK_SUCCESS;
  }
  if (!s->swapchain && !TakeScreen(*s)) {
    return VK_ERROR_SURFACE_LOST_KHR;
  }
  DkFence fence;
  int slot = -1;
  dkSwapchainAcquireImage(s->swapchain, &slot, &fence);
  if (slot < 0) {
    return VK_ERROR_SURFACE_LOST_KHR;
  }
  if (auto* semaphore = From<Semaphore>(semaphore_handle)) {
    semaphore->fence = fence;
    semaphore->pending = true;
  }
  if (auto* f = From<Fence>(fence_handle)) {
    f->fence = fence;
    f->state.store(Fence::kSubmitted, std::memory_order_release);
  }
  *index = static_cast<uint32_t>(slot);
  return VK_SUCCESS;
}

}  // namespace

// --- pictures saved for checking (Options::capture_dir) ---

namespace {

struct Texel {
  DkGpuAddr address;
  uint32_t size;
  VkFormat format;
  bool operator==(const Texel&) const = default;
};

struct Capture {
  std::atomic<bool> noting{false};
  std::mutex mutex;
  std::vector<Image*> images;   // drawn into
  std::vector<Image*> read;     // sampled or stored through descriptors
  std::vector<Texel> texels;    // texel buffers read
  std::unordered_map<uint32_t, Image*> image_ids;
  std::unordered_map<uint32_t, Texel> texel_ids;
  uint64_t presents = 0;
};
Capture g_capture;
constexpr uint64_t kCaptureAt[] = {300, 900, 1800};  // pictures since the first, about 10, 30 and 60 seconds in
constexpr uint64_t kScreenEvery = 300, kScreens = 30;

/// Copies an image into memory the CPU reads and writes it to a file. Multisampled, depth and compressed images are
/// left out: only what a plain copy can read.
void Save(const Image& image, uint64_t picture, int n) {
  const Format* f = image.format;
  if (!f || image.samples != VK_SAMPLE_COUNT_1_BIT || IsDepth(f->vk) || f->block_size != 1 || image.type != VK_IMAGE_TYPE_2D) {
    Log("capture: image %d (%ux%u, format %d, %d samples) left out", n, image.extent.width, image.extent.height,
        f ? static_cast<int>(f->vk) : -1, static_cast<int>(image.samples));
    return;
  }
  const uint32_t width = image.extent.width, height = image.extent.height, row = width * f->block_bytes;
  if (row * height > (12u << 20)) {
    Log("capture: image %d (%ux%u, format %d) left out, too big", n, width, height, static_cast<int>(f->vk));
    return;
  }
  Memory pixels, commands;
  if (CreateMemory(AlignUp(row * height, DK_MEMBLOCK_ALIGNMENT), DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, pixels) ||
      CreateMemory(64 << 10, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, commands)) {
    Log("capture: no memory for image %d", n);
    DestroyMemory(pixels);
    return;
  }
  DkCmdBufMaker maker;
  dkCmdBufMakerDefaults(&maker, g_device.device);
  DkCmdBuf cmd = dkCmdBufCreate(&maker);
  dkCmdBufAddMemory(cmd, commands.block, 0, 64 << 10);
  DkImageView view;
  dkImageViewDefaults(&view, &image.image);
  const DkImageRect rect = {0, 0, 0, width, height, 1};
  const DkCopyBuf copy = {pixels.gpu, row, row * height};
  dkCmdBufCopyImageToBuffer(cmd, &view, &rect, &copy, 0);
  dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_L2Cache);
  dkQueueSubmitCommands(g_device.queue, dkCmdBufFinishList(cmd));
  dkQueueWaitIdle(g_device.queue);
  char name[512];
  std::snprintf(name, sizeof(name), "%s/f%llu_%d_%ux%u_%d.raw", g_options.capture_dir.c_str(),
                static_cast<unsigned long long>(picture), n, width, height, static_cast<int>(f->vk));
  if (FILE* file = std::fopen(name, "wb")) {
    std::fwrite(pixels.cpu, 1, row * height, file);
    std::fclose(file);
    Log("capture: %s", name);
  } else {
    Log("capture: %s could not be written", name);
  }
  dkCmdBufDestroy(cmd);
  DestroyMemory(commands);
  DestroyMemory(pixels);
}

/// Copies a texel buffer's bytes to a file.
void SaveTexels(const Texel& t, uint64_t picture, int n) {
  const uint32_t size = std::min<uint32_t>(t.size, 12u << 20);
  Memory bytes, commands;
  if (CreateMemory(AlignUp(size, DK_MEMBLOCK_ALIGNMENT), DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, bytes) ||
      CreateMemory(64 << 10, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, commands)) {
    DestroyMemory(bytes);
    return;
  }
  DkCmdBufMaker maker;
  dkCmdBufMakerDefaults(&maker, g_device.device);
  DkCmdBuf cmd = dkCmdBufCreate(&maker);
  dkCmdBufAddMemory(cmd, commands.block, 0, 64 << 10);
  dkCmdBufCopyBuffer(cmd, t.address, bytes.gpu, size);
  dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_L2Cache);
  dkQueueSubmitCommands(g_device.queue, dkCmdBufFinishList(cmd));
  dkQueueWaitIdle(g_device.queue);
  char name[512];
  std::snprintf(name, sizeof(name), "%s/f%llu_b%d_%u_%d.bin", g_options.capture_dir.c_str(),
                static_cast<unsigned long long>(picture), n, size, static_cast<int>(t.format));
  if (FILE* file = std::fopen(name, "wb")) {
    std::fwrite(bytes.cpu, 1, size, file);
    std::fclose(file);
    Log("capture: %s", name);
  }
  dkCmdBufDestroy(cmd);
  DestroyMemory(commands);
  DestroyMemory(bytes);
}

/// After each picture, with the queue's lock held.
void CaptureAfterPresent(Image* shown) {
  if (g_options.capture_dir.empty()) {
    return;
  }
  const uint64_t picture = ++g_capture.presents;
  if (g_capture.noting.exchange(false)) {
    std::vector<Image*> images, read;
    std::vector<Texel> texels;
    {
      std::lock_guard lock(g_capture.mutex);
      images.swap(g_capture.images);
      read.swap(g_capture.read);
      texels.swap(g_capture.texels);
    }
    dkQueueWaitIdle(g_device.queue);
    Log("capture: picture %llu, %zu images drawn into, %zu images and %zu texel buffers read",
        static_cast<unsigned long long>(picture), images.size(), read.size(), texels.size());
    int n = 0;
    for (Image* image : images) {
      Save(*image, picture, n++);
    }
    Save(*shown, picture, 99);
    n = 100;
    for (Image* image : read) {
      Save(*image, picture, n++);
    }
    n = 0;
    for (const Texel& t : texels) {
      SaveTexels(t, picture, n++);
    }
  }
  struct stat st;
  // What is on the screen every 10 seconds, the first 30 times: a short pause each
  if (picture % kScreenEvery == 0 && picture / kScreenEvery <= kScreens && stat(g_options.capture_dir.c_str(), &st) == 0) {
    dkQueueWaitIdle(g_device.queue);
    Save(*shown, picture, 99);
  }
  // Everything a few pictures use, if the folder has one called "full": that takes minutes each
  for (uint64_t at : kCaptureAt) {
    if (picture + 1 == at && stat((g_options.capture_dir + "/full").c_str(), &st) == 0) {
      g_capture.noting = true;
    }
  }
}

}  // namespace

void NoteDescriptors(const DescriptorSet& set, const uint32_t* dynamic_offsets) {
  if (!g_capture.noting.load(std::memory_order_relaxed)) {
    return;
  }
  std::lock_guard lock(g_capture.mutex);
  for (const SetLayout::Binding& b : set.layout->bindings) {
    const bool storage = b.type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER || b.type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
    for (uint32_t i = 0; storage && i < b.count; ++i) {
      // Storage buffers of up to 12 MB (the EDRAM's is 10): what resolves read and write
      const Descriptor& d = set.descriptors[b.first + i];
      const DkGpuAddr address = d.address + (b.type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC ? dynamic_offsets[b.dynamic + i] : 0);
      const Texel t{address, d.size, VK_FORMAT_UNDEFINED};
      if (d.address && d.size <= (12u << 20) && g_capture.texels.size() < 16 &&
          std::find(g_capture.texels.begin(), g_capture.texels.end(), t) == g_capture.texels.end()) {
        g_capture.texels.push_back(t);
      }
    }
    for (uint32_t i = 0; !storage && i < b.count; ++i) {
      const uint32_t id = set.descriptors[b.first + i].image;
      if (!id) {
        continue;
      }
      if (auto it = g_capture.image_ids.find(id); it != g_capture.image_ids.end()) {
        if (g_capture.read.size() < 64 && std::find(g_capture.read.begin(), g_capture.read.end(), it->second) == g_capture.read.end()) {
          g_capture.read.push_back(it->second);
        }
      } else if (auto t = g_capture.texel_ids.find(id); t != g_capture.texel_ids.end()) {
        if (g_capture.texels.size() < 16 && std::find(g_capture.texels.begin(), g_capture.texels.end(), t->second) == g_capture.texels.end()) {
          g_capture.texels.push_back(t->second);
        }
      }
    }
  }
}

void RegisterImageId(uint32_t id, Image* image) {
  if (g_options.capture_dir.empty()) {
    return;
  }
  std::lock_guard lock(g_capture.mutex);
  g_capture.image_ids[id] = image;
}

void RegisterTexelId(uint32_t id, DkGpuAddr address, uint32_t size, VkFormat format) {
  if (g_options.capture_dir.empty()) {
    return;
  }
  std::lock_guard lock(g_capture.mutex);
  g_capture.texel_ids[id] = {address, size, format};
}

void ForgetId(uint32_t id) {
  if (g_options.capture_dir.empty() || !id) {
    return;
  }
  std::lock_guard lock(g_capture.mutex);
  g_capture.image_ids.erase(id);
  if (auto t = g_capture.texel_ids.find(id); t != g_capture.texel_ids.end()) {
    std::erase(g_capture.texels, t->second);
    g_capture.texel_ids.erase(t);
  }
}

void ForgetImage(Image* image) {
  if (g_options.capture_dir.empty()) {
    return;
  }
  std::lock_guard lock(g_capture.mutex);
  std::erase(g_capture.images, image);
  std::erase(g_capture.read, image);
}

void NoteTarget(Image* image) {
  if (!g_capture.noting.load(std::memory_order_relaxed)) {
    return;
  }
  std::lock_guard lock(g_capture.mutex);
  if (g_capture.images.size() < 48 && std::find(g_capture.images.begin(), g_capture.images.end(), image) == g_capture.images.end()) {
    g_capture.images.push_back(image);
  }
}

namespace {

VKAPI_ATTR VkResult VKAPI_CALL QueuePresentKHR(VkQueue, const VkPresentInfoKHR* info) {
  std::lock_guard lock(g_device.queue_mutex);
  {
    ProfilePicture();
    // Every 300 pictures: how much of each the runtime spent waiting for the GPU
    static uint64_t presents = 0, waited = 0, submitting = 0;
    static auto last = std::chrono::steady_clock::now();
    if (++presents % 60 == 0) {
      const uint64_t now = g_fence_wait_ns.load(), submit = g_submit_ns.load();
      const auto tick = std::chrono::steady_clock::now();
      Log("a picture took %.1f ms; waiting for the GPU %.1f ms, submitting %.1f ms (the last 60)",
          std::chrono::duration<double, std::milli>(tick - last).count() / 60, static_cast<double>(now - waited) / 60 / 1e6,
          static_cast<double>(submit - submitting) / 60 / 1e6);
      waited = now, submitting = submit, last = tick;
    }
  }
  for (uint32_t i = 0; i < info->swapchainCount; ++i) {
    auto* s = From<Swapchain>(info->pSwapchains[i]);
    if (const DkSwapchain swapchain = s->swapchain) {
      dkQueuePresentImage(g_device.queue, swapchain, static_cast<int>(info->pImageIndices[i]));
      CaptureAfterPresent(s->images[info->pImageIndices[i]].get());
    }
    if (info->pResults) {
      info->pResults[i] = VK_SUCCESS;
    }
  }
  return dkQueueIsInErrorState(g_device.queue) ? VK_ERROR_DEVICE_LOST : VK_SUCCESS;
}

}  // namespace

const std::vector<Entry> kScreenFunctions = {
#ifdef __SWITCH__
    DKVK_ENTRY(CreateViSurfaceNN),
#else
    {"vkCreateXcbSurfaceKHR", reinterpret_cast<PFN_vkVoidFunction>(CreateAnySurface)},
    {"vkCreateWaylandSurfaceKHR", reinterpret_cast<PFN_vkVoidFunction>(CreateAnySurface)},
#endif
    DKVK_ENTRY(DestroySurfaceKHR),
    DKVK_ENTRY(GetPhysicalDeviceSurfaceSupportKHR),
    DKVK_ENTRY(GetPhysicalDeviceSurfaceCapabilitiesKHR),
    DKVK_ENTRY(GetPhysicalDeviceSurfaceFormatsKHR),
    DKVK_ENTRY(GetPhysicalDeviceSurfacePresentModesKHR),
    DKVK_ENTRY(CreateSwapchainKHR),
    DKVK_ENTRY(DestroySwapchainKHR),
    DKVK_ENTRY(GetSwapchainImagesKHR),
    DKVK_ENTRY(AcquireNextImageKHR),
    DKVK_ENTRY(QueuePresentKHR),
};

}  // namespace dkvk
