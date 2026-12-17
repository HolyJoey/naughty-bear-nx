// Memory, buffers, images, samplers and descriptor sets.
#include "objects.h"
#include "profile.h"

#include <algorithm>
#include <cstring>

namespace dkvk {

namespace {

#define RGBA DkImageSwizzle_Red, DkImageSwizzle_Green, DkImageSwizzle_Blue, DkImageSwizzle_Alpha

constexpr Format kFormats[] = {
    {VK_FORMAT_R8_UNORM, DkImageFormat_R8_Unorm, 1, 1, {RGBA}},
    {VK_FORMAT_R8_SNORM, DkImageFormat_R8_Snorm, 1, 1, {RGBA}},
    {VK_FORMAT_R8G8_UNORM, DkImageFormat_RG8_Unorm, 1, 2, {RGBA}},
    {VK_FORMAT_R8G8_SNORM, DkImageFormat_RG8_Snorm, 1, 2, {RGBA}},
    {VK_FORMAT_R8G8B8A8_UNORM, DkImageFormat_RGBA8_Unorm, 1, 4, {RGBA}},
    {VK_FORMAT_R8G8B8A8_SNORM, DkImageFormat_RGBA8_Snorm, 1, 4, {RGBA}},
    {VK_FORMAT_R8G8B8A8_SRGB, DkImageFormat_RGBA8_Unorm_sRGB, 1, 4, {RGBA}},
    {VK_FORMAT_A8B8G8R8_UNORM_PACK32, DkImageFormat_RGBA8_Unorm, 1, 4, {RGBA}},
    {VK_FORMAT_B8G8R8A8_UNORM, DkImageFormat_BGRA8_Unorm, 1, 4, {RGBA}},
    {VK_FORMAT_A2B10G10R10_UNORM_PACK32, DkImageFormat_RGB10A2_Unorm, 1, 4, {RGBA}},
    // Vulkan names packed formats from the highest bit, deko3d from the lowest
    {VK_FORMAT_R5G6B5_UNORM_PACK16, DkImageFormat_BGR565_Unorm, 1, 2, {RGBA}},
    {VK_FORMAT_A1R5G5B5_UNORM_PACK16, DkImageFormat_BGR5A1_Unorm, 1, 2, {RGBA}},
    {VK_FORMAT_B4G4R4A4_UNORM_PACK16, DkImageFormat_RGBA4_Unorm, 1, 2,
     {DkImageSwizzle_Green, DkImageSwizzle_Blue, DkImageSwizzle_Alpha, DkImageSwizzle_Red}},
    {VK_FORMAT_R16_UNORM, DkImageFormat_R16_Unorm, 1, 2, {RGBA}},
    {VK_FORMAT_R16_SNORM, DkImageFormat_R16_Snorm, 1, 2, {RGBA}},
    {VK_FORMAT_R16_SFLOAT, DkImageFormat_R16_Float, 1, 2, {RGBA}},
    {VK_FORMAT_R16G16_UNORM, DkImageFormat_RG16_Unorm, 1, 4, {RGBA}},
    {VK_FORMAT_R16G16_SNORM, DkImageFormat_RG16_Snorm, 1, 4, {RGBA}},
    {VK_FORMAT_R16G16_SFLOAT, DkImageFormat_RG16_Float, 1, 4, {RGBA}},
    {VK_FORMAT_R16G16_UINT, DkImageFormat_RG16_Uint, 1, 4, {RGBA}},
    {VK_FORMAT_R16G16B16A16_UNORM, DkImageFormat_RGBA16_Unorm, 1, 8, {RGBA}},
    {VK_FORMAT_R16G16B16A16_SNORM, DkImageFormat_RGBA16_Snorm, 1, 8, {RGBA}},
    {VK_FORMAT_R16G16B16A16_SFLOAT, DkImageFormat_RGBA16_Float, 1, 8, {RGBA}},
    {VK_FORMAT_R16G16B16A16_UINT, DkImageFormat_RGBA16_Uint, 1, 8, {RGBA}},
    {VK_FORMAT_R32_SFLOAT, DkImageFormat_R32_Float, 1, 4, {RGBA}},
    {VK_FORMAT_R32_UINT, DkImageFormat_R32_Uint, 1, 4, {RGBA}},
    {VK_FORMAT_R32G32_SFLOAT, DkImageFormat_RG32_Float, 1, 8, {RGBA}},
    {VK_FORMAT_R32G32_UINT, DkImageFormat_RG32_Uint, 1, 8, {RGBA}},
    {VK_FORMAT_R32G32B32A32_SFLOAT, DkImageFormat_RGBA32_Float, 1, 16, {RGBA}},
    {VK_FORMAT_BC1_RGBA_UNORM_BLOCK, DkImageFormat_RGBA_BC1, 4, 8, {RGBA}},
    {VK_FORMAT_BC2_UNORM_BLOCK, DkImageFormat_RGBA_BC2, 4, 16, {RGBA}},
    {VK_FORMAT_BC3_UNORM_BLOCK, DkImageFormat_RGBA_BC3, 4, 16, {RGBA}},
    {VK_FORMAT_BC4_UNORM_BLOCK, DkImageFormat_R_BC4_Unorm, 4, 8, {RGBA}},
    {VK_FORMAT_BC5_UNORM_BLOCK, DkImageFormat_RG_BC5_Unorm, 4, 16, {RGBA}},
    {VK_FORMAT_D24_UNORM_S8_UINT, DkImageFormat_Z24S8, 1, 4, {RGBA}},
    {VK_FORMAT_D32_SFLOAT_S8_UINT, DkImageFormat_ZF32_X24S8, 1, 8, {RGBA}},
};

#undef RGBA

// The memory types of GetPhysicalDeviceMemoryProperties
enum : uint32_t { kMemoryDirect, kMemoryCached, kMemoryImage };

}  // namespace

const Format* FindFormat(VkFormat format) {
  for (const Format& f : kFormats) {
    if (f.vk == format) {
      return &f;
    }
  }
  return nullptr;
}

// --- memory ---

VkResult CreateMemory(uint32_t size, uint32_t flags, Memory& out) {
  DkMemBlockMaker maker;
  dkMemBlockMakerDefaults(&maker, g_device.device, AlignUp(size, DK_MEMBLOCK_ALIGNMENT));
  maker.flags = flags;
  out.block = dkMemBlockCreate(&maker);
  if (!out.block) {
    Log("no memory for %u bytes of kind %x", size, flags);
    return VK_ERROR_OUT_OF_DEVICE_MEMORY;
  }
  out.gpu = dkMemBlockGetGpuAddr(out.block);
  out.cached = flags & DkMemBlockFlags_CpuCached;
  if (flags & DkMemBlockFlags_CpuAccessMask) {
    out.cpu = static_cast<uint8_t*>(dkMemBlockGetCpuAddr(out.block));
  }
  return VK_SUCCESS;
}

void DestroyMemory(Memory& memory) {
  if (memory.block) {
    dkMemBlockDestroy(memory.block);
  }
  memory = {};
}

Chunk ChunkPool::Take() {
  {
    std::lock_guard lock(mutex_);
    if (!free_.empty()) {
      const Chunk chunk = free_.back();
      free_.pop_back();
      return chunk;
    }
  }
  Memory memory;
  CreateMemory(size, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, memory);
  return {memory.block, memory.gpu, memory.cpu};
}

void ChunkPool::Give(std::vector<Chunk>& chunks) {
  std::lock_guard lock(mutex_);
  free_.insert(free_.end(), chunks.begin(), chunks.end());
  chunks.clear();
}

void ChunkPool::Clear() {
  std::lock_guard lock(mutex_);
  for (const Chunk& chunk : free_) {
    dkMemBlockDestroy(chunk.block);
  }
  free_.clear();
}

template <typename Descriptor>
void DescriptorTable<Descriptor>::Create(uint32_t descriptors) {
  Memory memory;
  CreateMemory(descriptors * sizeof(Descriptor), DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, memory);
  block_ = memory.block;
  cpu_ = reinterpret_cast<Descriptor*>(memory.cpu);
  gpu = memory.gpu;
  count = descriptors;
  next_ = 0;
  free_.clear();
}

template <typename Descriptor>
void DescriptorTable<Descriptor>::Destroy() {
  if (block_) {
    dkMemBlockDestroy(block_);
  }
  block_ = nullptr;
}

template <typename Descriptor>
uint32_t DescriptorTable<Descriptor>::Add(const Descriptor& descriptor) {
  std::lock_guard lock(mutex_);
  uint32_t id;
  if (!free_.empty()) {
    id = free_.back();
    free_.pop_back();
  } else if (next_ < count) {
    id = next_++;
  } else {
    Log("no more room for descriptors of %zu bytes", sizeof(Descriptor));
    return 0;
  }
  memcpy(&cpu_[id], &descriptor, sizeof(Descriptor));
  return id;
}

template <typename Descriptor>
void DescriptorTable<Descriptor>::Remove(uint32_t id) {
  if (id) {
    std::lock_guard lock(mutex_);
    free_.push_back(id);
  }
}

template class DescriptorTable<DkImageDescriptor>;
template class DescriptorTable<DkSamplerDescriptor>;

static VKAPI_ATTR VkResult VKAPI_CALL AllocateMemory(VkDevice, const VkMemoryAllocateInfo* info,
                                                     const VkAllocationCallbacks*, VkDeviceMemory* out) {
  static constexpr uint32_t kFlags[] = {
      DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached,
      DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuCached,
      DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image,
  };
  if (info->allocationSize > 0xFFFFF000u) {
    return VK_ERROR_OUT_OF_DEVICE_MEMORY;
  }
  auto memory = std::make_unique<Memory>();
  if (const VkResult result = CreateMemory(static_cast<uint32_t>(info->allocationSize), kFlags[info->memoryTypeIndex], *memory)) {
    return result;
  }
  *out = To<VkDeviceMemory>(memory.release());
  return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL FreeMemory(VkDevice, VkDeviceMemory handle, const VkAllocationCallbacks*) {
  if (auto* memory = From<Memory>(handle)) {
    DestroyMemory(*memory);
    delete memory;
  }
}

static VKAPI_ATTR VkResult VKAPI_CALL MapMemory(VkDevice, VkDeviceMemory memory, VkDeviceSize offset, VkDeviceSize,
                                                VkMemoryMapFlags, void** out) {
  uint8_t* cpu = From<Memory>(memory)->cpu;
  *out = cpu + offset;
  return cpu ? VK_SUCCESS : VK_ERROR_MEMORY_MAP_FAILED;
}

static VKAPI_ATTR void VKAPI_CALL UnmapMemory(VkDevice, VkDeviceMemory) {}

static VKAPI_ATTR VkResult VKAPI_CALL FlushMappedMemoryRanges(VkDevice, uint32_t count, const VkMappedMemoryRange* ranges) {
  for (uint32_t i = 0; i < count; ++i) {
    const Memory& memory = *From<Memory>(ranges[i].memory);
    if (memory.cached) {
      const uint32_t size = dkMemBlockGetSize(memory.block), offset = static_cast<uint32_t>(ranges[i].offset);
      dkMemBlockFlushCpuCache(memory.block, offset, static_cast<uint32_t>(std::min<VkDeviceSize>(ranges[i].size, size - offset)));
    }
  }
  return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL InvalidateMappedMemoryRanges(VkDevice device, uint32_t count,
                                                                   const VkMappedMemoryRange* ranges) {
  // Writing back also forgets, and there's nothing to write back in memory that only the GPU writes
  return FlushMappedMemoryRanges(device, count, ranges);
}

static VKAPI_ATTR void VKAPI_CALL GetPhysicalDeviceMemoryProperties(VkPhysicalDevice, VkPhysicalDeviceMemoryProperties* p) {
  *p = {};
  p->memoryHeapCount = 1;
  p->memoryHeaps[0] = {1ull << 30, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
  p->memoryTypeCount = 3;
  p->memoryTypes[kMemoryDirect] = {VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                       VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0};
  p->memoryTypes[kMemoryCached] = {VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT, 0};
  p->memoryTypes[kMemoryImage] = {VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0};
}

static VKAPI_ATTR void VKAPI_CALL GetPhysicalDeviceMemoryProperties2(VkPhysicalDevice device, VkPhysicalDeviceMemoryProperties2* p) {
  GetPhysicalDeviceMemoryProperties(device, &p->memoryProperties);
}

// --- buffers ---

static VKAPI_ATTR VkResult VKAPI_CALL CreateBuffer(VkDevice, const VkBufferCreateInfo* info, const VkAllocationCallbacks*,
                                                   VkBuffer* out) {
  auto* buffer = new Buffer;
  buffer->size = info->size;
  *out = To<VkBuffer>(buffer);
  return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL DestroyBuffer(VkDevice, VkBuffer buffer, const VkAllocationCallbacks*) {
  delete From<Buffer>(buffer);
}

static VKAPI_ATTR void VKAPI_CALL GetBufferMemoryRequirements(VkDevice, VkBuffer buffer, VkMemoryRequirements* r) {
  r->alignment = DK_UNIFORM_BUF_ALIGNMENT;
  r->size = (From<Buffer>(buffer)->size + r->alignment - 1) & ~(r->alignment - 1);
  r->memoryTypeBits = 1u << kMemoryDirect | 1u << kMemoryCached;
}

static void ClearDedicated(void* next) {
  for (auto* s = static_cast<VkBaseOutStructure*>(next); s; s = s->pNext) {
    if (s->sType == VK_STRUCTURE_TYPE_MEMORY_DEDICATED_REQUIREMENTS) {
      auto* d = reinterpret_cast<VkMemoryDedicatedRequirements*>(s);
      d->prefersDedicatedAllocation = d->requiresDedicatedAllocation = VK_FALSE;
    }
  }
}

static VKAPI_ATTR void VKAPI_CALL GetBufferMemoryRequirements2(VkDevice device, const VkBufferMemoryRequirementsInfo2* info,
                                                               VkMemoryRequirements2* r) {
  GetBufferMemoryRequirements(device, info->buffer, &r->memoryRequirements);
  ClearDedicated(r->pNext);
}

static VKAPI_ATTR VkResult VKAPI_CALL BindBufferMemory(VkDevice, VkBuffer handle, VkDeviceMemory memory, VkDeviceSize offset) {
  auto* buffer = From<Buffer>(handle);
  buffer->memory = From<Memory>(memory);
  buffer->offset = static_cast<uint32_t>(offset);
  buffer->gpu = buffer->memory->gpu + offset;
  return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL BindBufferMemory2(VkDevice device, uint32_t count, const VkBindBufferMemoryInfo* infos) {
  for (uint32_t i = 0; i < count; ++i) {
    BindBufferMemory(device, infos[i].buffer, infos[i].memory, infos[i].memoryOffset);
  }
  return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL CreateBufferView(VkDevice, const VkBufferViewCreateInfo* info,
                                                       const VkAllocationCallbacks*, VkBufferView* out) {
  const Buffer& buffer = *From<Buffer>(info->buffer);
  const Format* format = FindFormat(info->format);
  if (!format) {
    return VK_ERROR_FORMAT_NOT_SUPPORTED;
  }
  const VkDeviceSize range = info->range == VK_WHOLE_SIZE ? buffer.size - info->offset : info->range;
  DkImageLayoutMaker maker;
  dkImageLayoutMakerDefaults(&maker, g_device.device);
  maker.type = DkImageType_Buffer;
  maker.format = format->dk;
  maker.dimensions[0] = static_cast<uint32_t>(range / format->block_bytes);
  DkImageLayout layout;
  dkImageLayoutInitialize(&layout, &maker);

  auto* view = new BufferView;
  dkImageInitialize(&view->image, &layout, buffer.memory->block, buffer.offset + static_cast<uint32_t>(info->offset));
  DkImageView image_view;
  dkImageViewDefaults(&image_view, &view->image);
  std::copy_n(format->swizzle, 4, image_view.swizzle);
  DkImageDescriptor descriptor;
  dkImageDescriptorInitialize(&descriptor, &image_view, false, false);
  view->id = g_device.images.Add(descriptor);
  RegisterTexelId(view->id, buffer.gpu + info->offset, static_cast<uint32_t>(range), info->format);
  *out = To<VkBufferView>(view);
  return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL DestroyBufferView(VkDevice, VkBufferView handle, const VkAllocationCallbacks*) {
  if (auto* view = From<BufferView>(handle)) {
    ForgetId(view->id);
    g_device.images.Remove(view->id);
    delete view;
  }
}

// --- images ---

VkResult InitImage(Image& image) {
  DkImageLayoutMaker maker;
  dkImageLayoutMakerDefaults(&maker, g_device.device);
  if (image.type == VK_IMAGE_TYPE_3D) {
    maker.type = DkImageType_3D;
  } else if (image.samples != VK_SAMPLE_COUNT_1_BIT) {
    maker.type = image.layers > 1 ? DkImageType_2DMSArray : DkImageType_2DMS;
  } else {
    maker.type = image.layers > 1 ? DkImageType_2DArray : DkImageType_2D;
  }
  maker.format = image.format->dk;
  maker.msMode = image.samples == VK_SAMPLE_COUNT_4_BIT   ? DkMsMode_4x
                 : image.samples == VK_SAMPLE_COUNT_2_BIT ? DkMsMode_2x
                                                          : DkMsMode_1x;
  maker.dimensions[0] = image.extent.width;
  maker.dimensions[1] = image.extent.height;
  maker.dimensions[2] = image.type == VK_IMAGE_TYPE_3D ? image.extent.depth : image.layers;
  maker.mipLevels = image.mips;
  const VkFormatFeatureFlags features = OptimalFeatures(image.format->vk);
  const bool can_render = features & (VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT);
  // Clearing an image also draws into it
  if (can_render && image.usage & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
                                   VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
    maker.flags |= DkImageFlags_UsageRender;
  }
  if (image.usage & VK_IMAGE_USAGE_STORAGE_BIT) {
    maker.flags |= DkImageFlags_UsageLoadStore;
  }
  // vkCmdBlitImage runs on the 2D engine, which deko3d allows only for images made for it; the flag changes nothing
  // else, so every 2D image whose format can have it does. In deko3d's format table that is all but the 3-channel
  // 32-bit formats (our libdeko3d has no dkImageFormatGetFlags to ask).
  const bool can_2d = maker.format < DkImageFormat_RGB32_Float || maker.format > DkImageFormat_RGB32_Sint;
  if (image.type != VK_IMAGE_TYPE_3D && can_2d &&
      image.usage & (VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
    maker.flags |= DkImageFlags_Usage2DEngine;
  }
  dkImageLayoutInitialize(&image.layout, &maker);
  return dkImageLayoutGetSize(&image.layout) ? VK_SUCCESS : VK_ERROR_FORMAT_NOT_SUPPORTED;
}

static VKAPI_ATTR VkResult VKAPI_CALL CreateImage(VkDevice, const VkImageCreateInfo* info, const VkAllocationCallbacks*,
                                                  VkImage* out) {
  auto image = std::make_unique<Image>();
  image->format = FindFormat(info->format);
  if (!image->format) {
    Log("image format %d isn't supported", info->format);
    return VK_ERROR_FORMAT_NOT_SUPPORTED;
  }
  image->extent = info->extent;
  image->mips = info->mipLevels;
  image->layers = info->arrayLayers;
  image->type = info->imageType;
  image->samples = info->samples;
  image->usage = info->usage;
  if (const VkResult result = InitImage(*image)) {
    return result;
  }
  *out = To<VkImage>(image.release());
  return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL DestroyImage(VkDevice, VkImage image, const VkAllocationCallbacks*) {
  ForgetImage(From<Image>(image));
  delete From<Image>(image);
}

static VKAPI_ATTR void VKAPI_CALL GetImageMemoryRequirements(VkDevice, VkImage image, VkMemoryRequirements* r) {
  const DkImageLayout* layout = &From<Image>(image)->layout;
  r->size = dkImageLayoutGetSize(layout);
  r->alignment = dkImageLayoutGetAlignment(layout);
  r->memoryTypeBits = 1u << kMemoryImage;
}

static VKAPI_ATTR void VKAPI_CALL GetImageMemoryRequirements2(VkDevice device, const VkImageMemoryRequirementsInfo2* info,
                                                              VkMemoryRequirements2* r) {
  GetImageMemoryRequirements(device, info->image, &r->memoryRequirements);
  ClearDedicated(r->pNext);
}

static VKAPI_ATTR VkResult VKAPI_CALL BindImageMemory(VkDevice, VkImage handle, VkDeviceMemory memory, VkDeviceSize offset) {
  auto* image = From<Image>(handle);
  dkImageInitialize(&image->image, &image->layout, From<Memory>(memory)->block, static_cast<uint32_t>(offset));
  return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL BindImageMemory2(VkDevice device, uint32_t count, const VkBindImageMemoryInfo* infos) {
  for (uint32_t i = 0; i < count; ++i) {
    BindImageMemory(device, infos[i].image, infos[i].memory, infos[i].memoryOffset);
  }
  return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL CreateImageView(VkDevice, const VkImageViewCreateInfo* info,
                                                      const VkAllocationCallbacks*, VkImageView* out) {
  auto* image = From<Image>(info->image);
  const Format* format = FindFormat(info->format);
  if (!format) {
    Log("view format %d isn't supported", info->format);
    return VK_ERROR_FORMAT_NOT_SUPPORTED;
  }
  const bool ms = image->samples != VK_SAMPLE_COUNT_1_BIT;
  DkImageView v;
  dkImageViewDefaults(&v, &image->image);
  switch (info->viewType) {
    case VK_IMAGE_VIEW_TYPE_1D: v.type = DkImageType_1D; break;
    case VK_IMAGE_VIEW_TYPE_1D_ARRAY: v.type = DkImageType_1DArray; break;
    case VK_IMAGE_VIEW_TYPE_2D: v.type = ms ? DkImageType_2DMS : DkImageType_2D; break;
    case VK_IMAGE_VIEW_TYPE_2D_ARRAY: v.type = ms ? DkImageType_2DMSArray : DkImageType_2DArray; break;
    case VK_IMAGE_VIEW_TYPE_3D: v.type = DkImageType_3D; break;
    case VK_IMAGE_VIEW_TYPE_CUBE: v.type = DkImageType_Cubemap; break;
    case VK_IMAGE_VIEW_TYPE_CUBE_ARRAY: v.type = DkImageType_CubemapArray; break;
    default: return VK_ERROR_FORMAT_NOT_SUPPORTED;
  }
  if (format != image->format) {
    v.format = format->dk;
  }
  const VkImageSubresourceRange& range = info->subresourceRange;
  v.mipLevelOffset = static_cast<uint8_t>(range.baseMipLevel);
  v.mipLevelCount = static_cast<uint8_t>(range.levelCount == VK_REMAINING_MIP_LEVELS ? image->mips - range.baseMipLevel
                                                                                     : range.levelCount);
  if (image->type != VK_IMAGE_TYPE_3D) {
    v.layerOffset = static_cast<uint16_t>(range.baseArrayLayer);
    v.layerCount = static_cast<uint16_t>(
        range.layerCount == VK_REMAINING_ARRAY_LAYERS ? image->layers - range.baseArrayLayer : range.layerCount);
  }
  if (range.aspectMask == VK_IMAGE_ASPECT_STENCIL_BIT) {
    v.dsSource = DkDsSource_Stencil;
  }

  auto* view = new ImageView;
  view->image = image;
  view->target = v;
  const VkComponentSwizzle swizzles[] = {info->components.r, info->components.g, info->components.b, info->components.a};
  for (int i = 0; i < 4; ++i) {
    switch (swizzles[i]) {
      case VK_COMPONENT_SWIZZLE_IDENTITY: v.swizzle[i] = format->swizzle[i]; break;
      case VK_COMPONENT_SWIZZLE_ZERO: v.swizzle[i] = DkImageSwizzle_Zero; break;
      case VK_COMPONENT_SWIZZLE_ONE: v.swizzle[i] = DkImageSwizzle_One; break;
      default: v.swizzle[i] = format->swizzle[swizzles[i] - VK_COMPONENT_SWIZZLE_R]; break;
    }
  }
  DkImageDescriptor descriptor;
  if (image->usage & VK_IMAGE_USAGE_SAMPLED_BIT) {
    dkImageDescriptorInitialize(&descriptor, &v, false, false);
    view->sampled_id = g_device.images.Add(descriptor);
    RegisterImageId(view->sampled_id, image);
  }
  if (image->usage & VK_IMAGE_USAGE_STORAGE_BIT) {
    dkImageDescriptorInitialize(&descriptor, &view->target, true, false);
    view->storage_id = g_device.images.Add(descriptor);
    RegisterImageId(view->storage_id, image);
  }
  *out = To<VkImageView>(view);
  return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL DestroyImageView(VkDevice, VkImageView handle, const VkAllocationCallbacks*) {
  if (auto* view = From<ImageView>(handle)) {
    ForgetId(view->sampled_id);
    ForgetId(view->storage_id);
    g_device.images.Remove(view->sampled_id);
    g_device.images.Remove(view->storage_id);
    delete view;
  }
}

static VKAPI_ATTR VkResult VKAPI_CALL CreateSampler(VkDevice, const VkSamplerCreateInfo* info, const VkAllocationCallbacks*,
                                                    VkSampler* out) {
  const auto wrap = [](VkSamplerAddressMode mode) {
    switch (mode) {
      case VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT: return DkWrapMode_MirroredRepeat;
      case VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE: return DkWrapMode_ClampToEdge;
      case VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER: return DkWrapMode_ClampToBorder;
      case VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE: return DkWrapMode_MirrorClampToEdge;
      default: return DkWrapMode_Repeat;
    }
  };
  DkSampler s;
  dkSamplerDefaults(&s);
  s.minFilter = info->minFilter == VK_FILTER_LINEAR ? DkFilter_Linear : DkFilter_Nearest;
  s.magFilter = info->magFilter == VK_FILTER_LINEAR ? DkFilter_Linear : DkFilter_Nearest;
  s.mipFilter = info->mipmapMode == VK_SAMPLER_MIPMAP_MODE_LINEAR ? DkMipFilter_Linear : DkMipFilter_Nearest;
  s.wrapMode[0] = wrap(info->addressModeU);
  s.wrapMode[1] = wrap(info->addressModeV);
  s.wrapMode[2] = wrap(info->addressModeW);
  s.lodClampMin = info->minLod;
  s.lodClampMax = info->maxLod;
  s.lodBias = info->mipLodBias;
  if (info->compareEnable) {
    s.compareEnable = true;
    s.compareOp = static_cast<DkCompareOp>(info->compareOp + 1);
  }
  if (info->anisotropyEnable) {
    s.maxAnisotropy = info->maxAnisotropy;
  }
  switch (info->borderColor) {
    case VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE:
      for (auto& c : s.borderColor) c.value_f = 1.0f;
      break;
    case VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK: s.borderColor[3].value_f = 1.0f; break;
    case VK_BORDER_COLOR_INT_OPAQUE_WHITE:
      for (auto& c : s.borderColor) c.value_ui = 1;
      break;
    case VK_BORDER_COLOR_INT_OPAQUE_BLACK: s.borderColor[3].value_ui = 1; break;
    default: break;
  }
  DkSamplerDescriptor descriptor;
  dkSamplerDescriptorInitialize(&descriptor, &s);
  auto* sampler = new Sampler;
  sampler->id = g_device.samplers.Add(descriptor);
  *out = To<VkSampler>(sampler);
  return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL DestroySampler(VkDevice, VkSampler handle, const VkAllocationCallbacks*) {
  if (auto* sampler = From<Sampler>(handle)) {
    g_device.samplers.Remove(sampler->id);
    delete sampler;
  }
}

// --- descriptor sets ---

static VKAPI_ATTR VkResult VKAPI_CALL CreateDescriptorSetLayout(VkDevice, const VkDescriptorSetLayoutCreateInfo* info,
                                                                const VkAllocationCallbacks*, VkDescriptorSetLayout* out) {
  auto* layout = new SetLayout;
  for (uint32_t i = 0; i < info->bindingCount; ++i) {
    const VkDescriptorSetLayoutBinding& b = info->pBindings[i];
    if (layout->bindings.size() <= b.binding) {
      layout->bindings.resize(b.binding + 1);
    }
    layout->bindings[b.binding].type = b.descriptorType;
    layout->bindings[b.binding].count = b.descriptorCount;
  }
  for (SetLayout::Binding& b : layout->bindings) {
    b.first = layout->descriptor_count;
    layout->descriptor_count += b.count;
    if (b.count && (b.type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC || b.type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC)) {
      b.dynamic = layout->dynamic_count;
      layout->dynamic_count += b.count;
    }
  }
  *out = To<VkDescriptorSetLayout>(layout);
  return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL DestroyDescriptorSetLayout(VkDevice, VkDescriptorSetLayout layout, const VkAllocationCallbacks*) {
  delete From<SetLayout>(layout);
}

static VKAPI_ATTR VkResult VKAPI_CALL CreatePipelineLayout(VkDevice, const VkPipelineLayoutCreateInfo* info,
                                                           const VkAllocationCallbacks*, VkPipelineLayout* out) {
  auto* layout = new PipelineLayout;
  for (uint32_t i = 0; i < info->setLayoutCount; ++i) {
    layout->sets.push_back(From<SetLayout>(info->pSetLayouts[i]));
  }
  *out = To<VkPipelineLayout>(layout);
  return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL DestroyPipelineLayout(VkDevice, VkPipelineLayout layout, const VkAllocationCallbacks*) {
  delete From<PipelineLayout>(layout);
}

static VKAPI_ATTR VkResult VKAPI_CALL CreateDescriptorPool(VkDevice, const VkDescriptorPoolCreateInfo*,
                                                           const VkAllocationCallbacks*, VkDescriptorPool* out) {
  *out = To<VkDescriptorPool>(new DescriptorPool);
  return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL DestroyDescriptorPool(VkDevice, VkDescriptorPool pool, const VkAllocationCallbacks*) {
  delete From<DescriptorPool>(pool);
}

static VKAPI_ATTR VkResult VKAPI_CALL ResetDescriptorPool(VkDevice, VkDescriptorPool pool, VkDescriptorPoolResetFlags) {
  From<DescriptorPool>(pool)->sets.clear();
  return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL AllocateDescriptorSets(VkDevice, const VkDescriptorSetAllocateInfo* info,
                                                             VkDescriptorSet* out) {
  auto* pool = From<DescriptorPool>(info->descriptorPool);
  for (uint32_t i = 0; i < info->descriptorSetCount; ++i) {
    auto set = std::make_unique<DescriptorSet>();
    set->layout = From<SetLayout>(info->pSetLayouts[i]);
    set->descriptors = std::make_unique<Descriptor[]>(set->layout->descriptor_count);
    out[i] = To<VkDescriptorSet>(set.get());
    pool->sets.push_back(std::move(set));
  }
  return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL UpdateDescriptorSets(VkDevice, uint32_t count, const VkWriteDescriptorSet* writes, uint32_t,
                                                       const VkCopyDescriptorSet*) {
  for (uint32_t i = 0; i < count; ++i) {
    const VkWriteDescriptorSet& w = writes[i];
    const auto* set = From<DescriptorSet>(w.dstSet);
    Descriptor* out = &set->descriptors[set->layout->bindings[w.dstBinding].first + w.dstArrayElement];
    for (uint32_t j = 0; j < w.descriptorCount; ++j, ++out) {
      switch (w.descriptorType) {
        case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
        case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC:
        case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:
        case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC: {
          const VkDescriptorBufferInfo& b = w.pBufferInfo[j];
          if (const auto* buffer = From<Buffer>(b.buffer)) {
            out->address = buffer->gpu + b.offset;
            out->size = static_cast<uint32_t>(b.range == VK_WHOLE_SIZE ? buffer->size - b.offset : b.range);
          } else {
            *out = {};
          }
          break;
        }
        case VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER:
        case VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER: {
          const auto* view = From<BufferView>(w.pTexelBufferView[j]);
          out->image = view ? view->id : 0;
          break;
        }
        default: {
          const VkDescriptorImageInfo& b = w.pImageInfo[j];
          if (w.descriptorType != VK_DESCRIPTOR_TYPE_SAMPLER) {
            const auto* view = From<ImageView>(b.imageView);
            out->image = !view ? 0 : w.descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_IMAGE ? view->storage_id : view->sampled_id;
          }
          if (w.descriptorType == VK_DESCRIPTOR_TYPE_SAMPLER || w.descriptorType == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER) {
            const auto* sampler = From<Sampler>(b.sampler);
            out->sampler = sampler ? sampler->id : 0;
          }
        }
      }
    }
  }
}

const std::vector<Entry> kResourceFunctions = {
    DKVK_ENTRY(AllocateMemory),
    DKVK_ENTRY(FreeMemory),
    DKVK_ENTRY(MapMemory),
    DKVK_ENTRY(UnmapMemory),
    DKVK_ENTRY(FlushMappedMemoryRanges),
    DKVK_ENTRY(InvalidateMappedMemoryRanges),
    DKVK_ENTRY(GetPhysicalDeviceMemoryProperties),
    DKVK_ENTRY(GetPhysicalDeviceMemoryProperties2),
    DKVK_ENTRY(CreateBuffer),
    DKVK_ENTRY(DestroyBuffer),
    DKVK_ENTRY(GetBufferMemoryRequirements),
    DKVK_ENTRY(GetBufferMemoryRequirements2),
    DKVK_ENTRY(BindBufferMemory),
    DKVK_ENTRY(BindBufferMemory2),
    DKVK_ENTRY(CreateBufferView),
    DKVK_ENTRY(DestroyBufferView),
    DKVK_ENTRY(CreateImage),
    DKVK_ENTRY(DestroyImage),
    DKVK_ENTRY(GetImageMemoryRequirements),
    DKVK_ENTRY(GetImageMemoryRequirements2),
    DKVK_ENTRY(BindImageMemory),
    DKVK_ENTRY(BindImageMemory2),
    DKVK_ENTRY(CreateImageView),
    DKVK_ENTRY(DestroyImageView),
    DKVK_ENTRY(CreateSampler),
    DKVK_ENTRY(DestroySampler),
    DKVK_ENTRY(CreateDescriptorSetLayout),
    DKVK_ENTRY(DestroyDescriptorSetLayout),
    DKVK_ENTRY(CreatePipelineLayout),
    DKVK_ENTRY(DestroyPipelineLayout),
    DKVK_ENTRY(CreateDescriptorPool),
    DKVK_ENTRY(DestroyDescriptorPool),
    DKVK_ENTRY(ResetDescriptorPool),
    DKVK_ENTRY(AllocateDescriptorSets),
    DKVK_ENTRY(UpdateDescriptorSets),
};

}  // namespace dkvk
