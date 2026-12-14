// The screen: surface and swapchain.
#include "objects.h"

#include <algorithm>
#include <chrono>
#include <thread>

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

VKAPI_ATTR VkResult VKAPI_CALL QueuePresentKHR(VkQueue, const VkPresentInfoKHR* info) {
  std::lock_guard lock(g_device.queue_mutex);
  for (uint32_t i = 0; i < info->swapchainCount; ++i) {
    if (const DkSwapchain swapchain = From<Swapchain>(info->pSwapchains[i])->swapchain) {
      dkQueuePresentImage(g_device.queue, swapchain, static_cast<int>(info->pImageIndices[i]));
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
