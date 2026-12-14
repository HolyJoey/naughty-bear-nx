// What dkvk tells the runtime about the Switch's GPU (Tegra X1, Maxwell, through deko3d).
// tests/gpu/filter.cpp gives the same answers on a PC, so the game takes the same paths there.
#pragma once

#include <vulkan/vulkan.h>

#include <cstring>

namespace dkvk {

/// Shaders are made a little differently for this name (Features::switch_port in the runtime's shader translator).
inline constexpr char kDeviceName[] = "Tegra X1 (dkvk)";

inline constexpr uint32_t kApiVersion = VK_MAKE_API_VERSION(0, 1, 1, 0);

inline constexpr const char* kDeviceExtensions[] = {
    VK_KHR_SWAPCHAIN_EXTENSION_NAME,
    VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME,
    VK_KHR_IMAGE_FORMAT_LIST_EXTENSION_NAME,
    VK_KHR_SAMPLER_MIRROR_CLAMP_TO_EDGE_EXTENSION_NAME,
};

inline void FillFeatures(VkPhysicalDeviceFeatures& f) {
  f = {};
  f.fullDrawIndexUint32 = VK_TRUE;
  f.independentBlend = VK_TRUE;
  f.geometryShader = VK_TRUE;
  f.tessellationShader = VK_TRUE;
  f.sampleRateShading = VK_TRUE;
  f.depthClamp = VK_TRUE;
  f.depthBiasClamp = VK_TRUE;
  f.fillModeNonSolid = VK_TRUE;
  f.samplerAnisotropy = VK_TRUE;
  f.textureCompressionBC = VK_TRUE;
  f.occlusionQueryPrecise = VK_TRUE;
  f.vertexPipelineStoresAndAtomics = VK_TRUE;
  f.fragmentStoresAndAtomics = VK_TRUE;
  f.shaderClipDistance = VK_TRUE;
  f.shaderCullDistance = VK_TRUE;
  // robustBufferAccess: uam leaves the bounds checks out.
  // sparse*: deko3d has no partly filled buffers here; the runtime then makes one whole buffer.
}

inline void FillLimits(VkPhysicalDeviceLimits& l) {
  constexpr VkSampleCountFlags kSamples = VK_SAMPLE_COUNT_1_BIT | VK_SAMPLE_COUNT_2_BIT | VK_SAMPLE_COUNT_4_BIT;
  l.maxImageDimension2D = 16384;
  l.maxImageDimension3D = 2048;
  l.maxImageDimensionCube = 16384;
  l.maxImageArrayLayers = 2048;
  l.maxStorageBufferRange = 0x40000000;
  l.maxUniformBufferRange = 0x10000;
  l.maxPushConstantsSize = 256;
  l.maxSamplerAllocationCount = 1024;
  // uam: 16 uniform buffers, 16 storage buffers, 32 textures with samplers, 8 images per stage
  l.maxPerStageDescriptorSamplers = 32;
  l.maxPerStageDescriptorUniformBuffers = 16;
  l.maxPerStageDescriptorStorageBuffers = 16;
  l.maxPerStageDescriptorSampledImages = 32;
  l.maxPerStageDescriptorStorageImages = 8;
  l.maxPerStageResources = 72;
  l.maxVertexOutputComponents = 128;
  l.maxTessellationEvaluationOutputComponents = 128;
  l.maxGeometryInputComponents = 128;
  l.maxGeometryOutputComponents = 128;
  l.maxFragmentInputComponents = 128;
  l.maxFragmentCombinedOutputResources = 32;
  l.maxSamplerAnisotropy = 16.0f;
  l.maxViewportDimensions[0] = 16384;
  l.maxViewportDimensions[1] = 16384;
  l.minUniformBufferOffsetAlignment = 256;
  l.minStorageBufferOffsetAlignment = 16;
  l.minTexelBufferOffsetAlignment = 16;
  l.maxFramebufferWidth = 16384;
  l.maxFramebufferHeight = 16384;
  l.framebufferColorSampleCounts = kSamples;
  l.framebufferDepthSampleCounts = kSamples;
  l.framebufferStencilSampleCounts = kSamples;
  l.framebufferNoAttachmentsSampleCounts = kSamples;
  l.sampledImageColorSampleCounts = kSamples;
  l.sampledImageIntegerSampleCounts = kSamples;
  l.sampledImageDepthSampleCounts = kSamples;
  l.sampledImageStencilSampleCounts = kSamples;
  l.standardSampleLocations = VK_TRUE;
  l.optimalBufferCopyOffsetAlignment = 256;
  l.optimalBufferCopyRowPitchAlignment = 32;
  l.nonCoherentAtomSize = 64;
  l.timestampPeriod = 1000.0f / 614.4f;  // the GPU timer runs at 614.4 MHz
}

inline VkFormatFeatureFlags OptimalFeatures(VkFormat format) {
  constexpr VkFormatFeatureFlags kSampled =
      VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
  constexpr VkFormatFeatureFlags kLinear = kSampled | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
  constexpr VkFormatFeatureFlags kTarget = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT;
  constexpr VkFormatFeatureFlags kBlend = kTarget | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT;
  constexpr VkFormatFeatureFlags kStorage = VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT;
  switch (format) {
    case VK_FORMAT_R8_UNORM:
    case VK_FORMAT_R8_SNORM:
    case VK_FORMAT_R8G8_UNORM:
    case VK_FORMAT_R8G8_SNORM:
    case VK_FORMAT_R8G8B8A8_UNORM:
    case VK_FORMAT_R8G8B8A8_SNORM:
    case VK_FORMAT_A8B8G8R8_UNORM_PACK32:
    case VK_FORMAT_A2B10G10R10_UNORM_PACK32:
    case VK_FORMAT_R16_UNORM:
    case VK_FORMAT_R16_SNORM:
    case VK_FORMAT_R16_SFLOAT:
    case VK_FORMAT_R16G16_UNORM:
    case VK_FORMAT_R16G16_SNORM:
    case VK_FORMAT_R16G16_SFLOAT:
    case VK_FORMAT_R16G16B16A16_UNORM:
    case VK_FORMAT_R16G16B16A16_SNORM:
    case VK_FORMAT_R16G16B16A16_SFLOAT:
    case VK_FORMAT_R32_SFLOAT:
    case VK_FORMAT_R32G32_SFLOAT:
    case VK_FORMAT_R32G32B32A32_SFLOAT:
      return kLinear | kBlend | kStorage;
    case VK_FORMAT_R8G8B8A8_SRGB:
    case VK_FORMAT_B8G8R8A8_UNORM:
    case VK_FORMAT_R5G6B5_UNORM_PACK16:
    case VK_FORMAT_A1R5G5B5_UNORM_PACK16:
      return kLinear | kBlend;
    case VK_FORMAT_B4G4R4A4_UNORM_PACK16:
    case VK_FORMAT_BC1_RGBA_UNORM_BLOCK:
    case VK_FORMAT_BC2_UNORM_BLOCK:
    case VK_FORMAT_BC3_UNORM_BLOCK:
    case VK_FORMAT_BC4_UNORM_BLOCK:
    case VK_FORMAT_BC5_UNORM_BLOCK:
      return kLinear;
    case VK_FORMAT_R32_UINT:
    case VK_FORMAT_R16G16_UINT:
    case VK_FORMAT_R32G32_UINT:
    case VK_FORMAT_R16G16B16A16_UINT:
      return kSampled | kTarget | kStorage;
    case VK_FORMAT_D24_UNORM_S8_UINT:
    case VK_FORMAT_D32_SFLOAT_S8_UINT:
      return kLinear | VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT;
    default:
      return 0;
  }
}

inline void FillFormat(VkFormat format, VkFormatProperties& p) {
  p = {};
  p.optimalTilingFeatures = OptimalFeatures(format);
  if (p.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) {
    p.bufferFeatures = VK_FORMAT_FEATURE_UNIFORM_TEXEL_BUFFER_BIT;
  }
}

}  // namespace dkvk
