// Shaders, pipelines and render passes.
#include "objects.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <unordered_map>

namespace dkvk {

namespace {

// --- shaders ---

/// Code for the GPU, which has a part of its address space for it. Shaders stay loaded.
class CodeMemory {
 public:
  bool Add(const uint8_t* code, uint32_t size, DkMemBlock& block, uint32_t& offset) {
    size = AlignUp(size, DK_SHADER_CODE_ALIGNMENT);
    if (!memory_.block || used_ + size > dkMemBlockGetSize(memory_.block) - DK_SHADER_CODE_UNUSABLE_SIZE) {
      memory_ = {};
      if (CreateMemory(std::max(4u << 20, size + DK_SHADER_CODE_UNUSABLE_SIZE),
                       DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code, memory_)) {
        return false;
      }
      used_ = 0;
    }
    memcpy(memory_.cpu + used_, code, size);
    block = memory_.block;
    offset = used_;
    used_ += size;
    return true;
  }

 private:
  Memory memory_;
  uint32_t used_ = 0;
};

// From deko3d's shader files (.dksh)
struct DkshHeader {
  uint32_t magic, header_size, control_size, code_size, programs_offset, program_count;
};
constexpr uint32_t kPerSampleByte = 27;  // in the program header: whether it runs for each sample

struct LoadedShader {
  std::shared_ptr<const CompiledShader> compiled;
  DkShader shader;
};

ShaderCache g_cache;
CodeMemory g_code;
std::mutex g_code_mutex;
std::unordered_map<uint64_t, LoadedShader> g_loaded;  // by key, with the lowest bit for per-sample

std::shared_ptr<const CompiledShader> GetCompiled(const ShaderModule& module) {
  static std::once_flag once;
  std::call_once(once, [] {
    const size_t made = g_cache.Load(g_options.shader_file), added = g_cache.Load(g_options.new_shader_file);
    Log("%zu finished shaders, and %zu made on this device", made, added);
  });
  if (auto shader = g_cache.Find(module.key)) {
    return shader;
  }
  const auto start = std::chrono::steady_clock::now();
  CompiledShader shader;
  std::string error;
  if (!CompileShader(module.code.data(), module.code.size(), shader, error)) {
    Log("shader %016llx: %s", static_cast<unsigned long long>(module.key), error.c_str());
    return nullptr;
  }
  Log("shader %016llx compiled in %lld ms", static_cast<unsigned long long>(module.key),
      static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count()));
  return g_cache.Add(module.key, std::move(shader), g_options.new_shader_file);
}

const LoadedShader* LoadShader(const ShaderModule& module, bool per_sample) {
  const uint64_t key = (module.key & ~1ull) | per_sample;
  {
    std::lock_guard lock(g_code_mutex);
    if (const auto it = g_loaded.find(key); it != g_loaded.end()) {
      return &it->second;
    }
  }
  auto compiled = GetCompiled(module);
  if (!compiled) {
    return nullptr;
  }
  const uint8_t* dksh = compiled->dksh.data();
  DkshHeader header;
  memcpy(&header, dksh, sizeof(header));
  std::vector<uint8_t> control(dksh, dksh + header.control_size);
  if (per_sample) {
    control[header.programs_offset + kPerSampleByte] = 1;
  }

  std::lock_guard lock(g_code_mutex);
  const auto [it, is_new] = g_loaded.try_emplace(key);
  if (is_new) {
    it->second.compiled = std::move(compiled);
    DkMemBlock block;
    uint32_t offset;
    if (!g_code.Add(dksh + header.control_size, header.code_size, block, offset)) {
      g_loaded.erase(it);
      return nullptr;
    }
    DkShaderMaker maker;
    dkShaderMakerDefaults(&maker, block, offset);
    maker.control = control.data();
    dkShaderInitialize(&it->second.shader, &maker);
  }
  return &it->second;
}

VKAPI_ATTR VkResult VKAPI_CALL CreateShaderModule(VkDevice, const VkShaderModuleCreateInfo* info, const VkAllocationCallbacks*,
                                                  VkShaderModule* out) {
  auto* module = new ShaderModule;
  module->code.assign(info->pCode, info->pCode + info->codeSize / 4);
  module->key = ShaderKey(module->code.data(), module->code.size());
  *out = To<VkShaderModule>(module);
  return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL DestroyShaderModule(VkDevice, VkShaderModule module, const VkAllocationCallbacks*) {
  delete From<ShaderModule>(module);
}

DkStage StageOf(VkShaderStageFlagBits stage) {
  switch (stage) {
    case VK_SHADER_STAGE_VERTEX_BIT: return DkStage_Vertex;
    case VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT: return DkStage_TessCtrl;
    case VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT: return DkStage_TessEval;
    case VK_SHADER_STAGE_GEOMETRY_BIT: return DkStage_Geometry;
    case VK_SHADER_STAGE_FRAGMENT_BIT: return DkStage_Fragment;
    default: return DkStage_Compute;
  }
}

bool AddStage(Pipeline& pipeline, const VkPipelineShaderStageCreateInfo& info, const PipelineLayout& layout, bool per_sample) {
  const DkStage index = StageOf(info.stage);
  if (info.pSpecializationInfo && info.pSpecializationInfo->mapEntryCount) {
    Log("specialization constants aren't supported");
  }
  const LoadedShader* loaded = LoadShader(*From<ShaderModule>(info.module), per_sample && index == DkStage_Fragment);
  if (!loaded) {
    return false;
  }
  Stage& stage = pipeline.stages[index];
  stage.present = true;
  stage.shader = loaded->shader;
  stage.key = From<ShaderModule>(info.module)->key;
  stage.push_constant_slot = loaded->compiled->push_constant_slot;
  stage.push_constant_size = std::min(loaded->compiled->push_constant_size, kMaxPushConstants);
  for (const SlotUse& use : loaded->compiled->slots) {
    const SetLayout::Binding& binding = layout.sets[use.set]->bindings[use.binding];
    SlotSource source{use.kind, use.slot, use.set};
    source.index = static_cast<uint16_t>(binding.first);
    if (binding.type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC || binding.type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC) {
      source.dynamic = static_cast<uint8_t>(binding.dynamic);
    }
    stage.sets |= 1u << use.set;
    if (use.sampler_set != kNone) {
      source.sampler_set = use.sampler_set;
      source.sampler_index = static_cast<uint16_t>(layout.sets[use.sampler_set]->bindings[use.sampler_binding].first);
      stage.sets |= 1u << use.sampler_set;
    }
    stage.slots.push_back(source);
  }
  pipeline.stage_mask |= 1u << index;
  return true;
}

// --- pipelines ---

DkBlendFactor BlendFactor(VkBlendFactor factor) {
  static constexpr DkBlendFactor kFactors[] = {
      DkBlendFactor_Zero,        DkBlendFactor_One,           DkBlendFactor_SrcColor,         DkBlendFactor_InvSrcColor,
      DkBlendFactor_DstColor,    DkBlendFactor_InvDstColor,   DkBlendFactor_SrcAlpha,         DkBlendFactor_InvSrcAlpha,
      DkBlendFactor_DstAlpha,    DkBlendFactor_InvDstAlpha,   DkBlendFactor_ConstColor,       DkBlendFactor_InvConstColor,
      DkBlendFactor_ConstAlpha,  DkBlendFactor_InvConstAlpha, DkBlendFactor_SrcAlphaSaturate, DkBlendFactor_Src1Color,
      DkBlendFactor_InvSrc1Color, DkBlendFactor_Src1Alpha,    DkBlendFactor_InvSrc1Alpha};
  return kFactors[factor];
}

DkVtxAttribState Attribute(const VkVertexInputAttributeDescription& a) {
  DkVtxAttribState s{};
  s.bufferId = a.binding;
  s.offset = a.offset;
  s.type = DkVtxAttribType_Float;
  switch (a.format) {
    case VK_FORMAT_R32_SFLOAT: s.size = DkVtxAttribSize_1x32; break;
    case VK_FORMAT_R32G32_SFLOAT: s.size = DkVtxAttribSize_2x32; break;
    case VK_FORMAT_R32G32B32_SFLOAT: s.size = DkVtxAttribSize_3x32; break;
    case VK_FORMAT_R32G32B32A32_SFLOAT: s.size = DkVtxAttribSize_4x32; break;
    case VK_FORMAT_R8G8B8A8_UNORM:
      s.size = DkVtxAttribSize_4x8;
      s.type = DkVtxAttribType_Unorm;
      break;
    default:
      Log("vertex format %d isn't supported", a.format);
      s.size = DkVtxAttribSize_4x32;
  }
  return s;
}

bool IsDynamic(const VkGraphicsPipelineCreateInfo& info, VkDynamicState state) {
  if (!info.pDynamicState) {
    return false;
  }
  const VkDynamicState* states = info.pDynamicState->pDynamicStates;
  return std::find(states, states + info.pDynamicState->dynamicStateCount, state) != states + info.pDynamicState->dynamicStateCount;
}

std::unique_ptr<Pipeline> CreateGraphics(const VkGraphicsPipelineCreateInfo& info) {
  auto pipeline = std::make_unique<Pipeline>();
  Pipeline& p = *pipeline;
  const VkPipelineMultisampleStateCreateInfo* ms = info.pMultisampleState;
  const bool per_sample = ms && ms->rasterizationSamples != VK_SAMPLE_COUNT_1_BIT && ms->sampleShadingEnable;
  for (uint32_t i = 0; i < info.stageCount; ++i) {
    if (!AddStage(p, info.pStages[i], *From<PipelineLayout>(info.layout), per_sample)) {
      return nullptr;
    }
  }

  static constexpr DkPrimitive kPrimitives[] = {
      DkPrimitive_Points,         DkPrimitive_Lines,         DkPrimitive_LineStrip,          DkPrimitive_Triangles,
      DkPrimitive_TriangleStrip,  DkPrimitive_TriangleFan,   DkPrimitive_LinesAdjacency,     DkPrimitive_LineStripAdjacency,
      DkPrimitive_TrianglesAdjacency, DkPrimitive_TriangleStripAdjacency, DkPrimitive_Patches};
  p.primitive = kPrimitives[info.pInputAssemblyState->topology];
  p.restart = info.pInputAssemblyState->primitiveRestartEnable;
  if (info.pTessellationState) {
    p.patch_size = info.pTessellationState->patchControlPoints;
  }

  const VkPipelineVertexInputStateCreateInfo& input = *info.pVertexInputState;
  for (uint32_t i = 0; i < input.vertexAttributeDescriptionCount; ++i) {
    const VkVertexInputAttributeDescription& a = input.pVertexAttributeDescriptions[i];
    for (; p.attribute_count <= a.location; ++p.attribute_count) {
      p.attributes[p.attribute_count] = DkVtxAttribState{.isFixed = 1, .size = DkVtxAttribSize_1x32, .type = DkVtxAttribType_Float};
    }
    p.attributes[a.location] = Attribute(a);
  }
  for (uint32_t i = 0; i < input.vertexBindingDescriptionCount; ++i) {
    const VkVertexInputBindingDescription& b = input.pVertexBindingDescriptions[i];
    p.buffers[b.binding] = {b.stride, b.inputRate == VK_VERTEX_INPUT_RATE_INSTANCE ? 1u : 0u};
    p.buffer_count = std::max(p.buffer_count, b.binding + 1);
  }

  const VkPipelineRasterizationStateCreateInfo& r = *info.pRasterizationState;
  dkRasterizerStateDefaults(&p.rasterizer);
  p.rasterizer.rasterizerEnable = !r.rasterizerDiscardEnable;
  p.rasterizer.depthClampEnable = r.depthClampEnable;
  p.rasterizer.polygonModeFront = p.rasterizer.polygonModeBack = r.polygonMode == VK_POLYGON_MODE_LINE    ? DkPolygonMode_Line
                                                                 : r.polygonMode == VK_POLYGON_MODE_POINT ? DkPolygonMode_Point
                                                                                                          : DkPolygonMode_Fill;
  p.rasterizer.cullMode = static_cast<DkFace>(r.cullMode);  // the same bits
  p.rasterizer.frontFace = r.frontFace == VK_FRONT_FACE_CLOCKWISE ? DkFrontFace_CW : DkFrontFace_CCW;
  p.rasterizer.provokingVertex = DkProvokingVertex_First;
  p.rasterizer.depthBiasEnableMask = r.depthBiasEnable ? DkPolygonFlag_All : 0;
  p.bias[0] = r.depthBiasConstantFactor;
  p.bias[1] = r.depthBiasClamp;
  p.bias[2] = r.depthBiasSlopeFactor;
  p.dynamic_bias = IsDynamic(info, VK_DYNAMIC_STATE_DEPTH_BIAS);

  dkMultisampleStateDefaults(&p.multisample);
  if (ms) {
    p.multisample.mode = p.multisample.rasterizerMode = ms->rasterizationSamples == VK_SAMPLE_COUNT_4_BIT   ? DkMsMode_4x
                                                        : ms->rasterizationSamples == VK_SAMPLE_COUNT_2_BIT ? DkMsMode_2x
                                                                                                            : DkMsMode_1x;
    p.multisample.alphaToCoverageEnable = ms->alphaToCoverageEnable;
    if (ms->pSampleMask) {
      p.sample_mask = ms->pSampleMask[0] & 0xFFFF;
    }
  }
  dkMultisampleStateSetLocations(&p.multisample, nullptr, 0);

  dkColorStateDefaults(&p.color);
  dkColorWriteStateDefaults(&p.color_write);
  for (DkBlendState& blend : p.blend) {
    dkBlendStateDefaults(&blend);
  }
  if (const VkPipelineColorBlendStateCreateInfo* blend = info.pColorBlendState) {
    for (uint32_t i = 0; i < std::min<uint32_t>(blend->attachmentCount, DK_MAX_RENDER_TARGETS); ++i) {
      const VkPipelineColorBlendAttachmentState& a = blend->pAttachments[i];
      dkColorStateSetBlendEnable(&p.color, i, a.blendEnable);
      dkColorWriteStateSetMask(&p.color_write, i, a.colorWriteMask);  // the same bits
      if (a.blendEnable) {
        dkBlendStateSetOps(&p.blend[i], static_cast<DkBlendOp>(a.colorBlendOp + 1), static_cast<DkBlendOp>(a.alphaBlendOp + 1));
        dkBlendStateSetFactors(&p.blend[i], BlendFactor(a.srcColorBlendFactor), BlendFactor(a.dstColorBlendFactor),
                               BlendFactor(a.srcAlphaBlendFactor), BlendFactor(a.dstAlphaBlendFactor));
      }
    }
    std::copy_n(blend->blendConstants, 4, p.blend_constants);
  }
  p.dynamic_blend = IsDynamic(info, VK_DYNAMIC_STATE_BLEND_CONSTANTS);

  // Vulkan counts compare and stencil operations from 0, deko3d from 1
  dkDepthStencilStateDefaults(&p.depth_stencil);
  p.depth_stencil.depthTestEnable = p.depth_stencil.depthWriteEnable = 0;
  if (const VkPipelineDepthStencilStateCreateInfo* d = info.pDepthStencilState) {
    DkDepthStencilState& s = p.depth_stencil;
    s.depthTestEnable = d->depthTestEnable;
    s.depthWriteEnable = d->depthTestEnable && d->depthWriteEnable;
    s.stencilTestEnable = d->stencilTestEnable;
    s.depthCompareOp = static_cast<DkCompareOp>(d->depthCompareOp + 1);
    s.stencilFrontFailOp = static_cast<DkStencilOp>(d->front.failOp + 1);
    s.stencilFrontPassOp = static_cast<DkStencilOp>(d->front.passOp + 1);
    s.stencilFrontDepthFailOp = static_cast<DkStencilOp>(d->front.depthFailOp + 1);
    s.stencilFrontCompareOp = static_cast<DkCompareOp>(d->front.compareOp + 1);
    s.stencilBackFailOp = static_cast<DkStencilOp>(d->back.failOp + 1);
    s.stencilBackPassOp = static_cast<DkStencilOp>(d->back.passOp + 1);
    s.stencilBackDepthFailOp = static_cast<DkStencilOp>(d->back.depthFailOp + 1);
    s.stencilBackCompareOp = static_cast<DkCompareOp>(d->back.compareOp + 1);
    const VkStencilOpState* faces[] = {&d->front, &d->back};
    for (int i = 0; i < 2; ++i) {
      p.stencil_compare[i] = static_cast<uint8_t>(faces[i]->compareMask);
      p.stencil_write[i] = static_cast<uint8_t>(faces[i]->writeMask);
      p.stencil_reference[i] = static_cast<uint8_t>(faces[i]->reference);
    }
  }
  p.dynamic_compare = IsDynamic(info, VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK);
  p.dynamic_write = IsDynamic(info, VK_DYNAMIC_STATE_STENCIL_WRITE_MASK);
  p.dynamic_reference = IsDynamic(info, VK_DYNAMIC_STATE_STENCIL_REFERENCE);
  return pipeline;
}

VKAPI_ATTR VkResult VKAPI_CALL CreateGraphicsPipelines(VkDevice, VkPipelineCache, uint32_t count, const VkGraphicsPipelineCreateInfo* infos,
                                                       const VkAllocationCallbacks*, VkPipeline* out) {
  VkResult result = VK_SUCCESS;
  for (uint32_t i = 0; i < count; ++i) {
    auto pipeline = CreateGraphics(infos[i]);
    if (!pipeline) {
      result = VK_ERROR_UNKNOWN;
    }
    out[i] = To<VkPipeline>(pipeline.release());
  }
  return result;
}

VKAPI_ATTR VkResult VKAPI_CALL CreateComputePipelines(VkDevice, VkPipelineCache, uint32_t count, const VkComputePipelineCreateInfo* infos,
                                                      const VkAllocationCallbacks*, VkPipeline* out) {
  VkResult result = VK_SUCCESS;
  for (uint32_t i = 0; i < count; ++i) {
    auto pipeline = std::make_unique<Pipeline>();
    pipeline->compute = true;
    if (!AddStage(*pipeline, infos[i].stage, *From<PipelineLayout>(infos[i].layout), false)) {
      pipeline.reset();
      result = VK_ERROR_UNKNOWN;
    }
    out[i] = To<VkPipeline>(pipeline.release());
  }
  return result;
}

VKAPI_ATTR void VKAPI_CALL DestroyPipeline(VkDevice, VkPipeline pipeline, const VkAllocationCallbacks*) {
  delete From<Pipeline>(pipeline);
}

// --- render passes ---

VKAPI_ATTR VkResult VKAPI_CALL CreateRenderPass(VkDevice, const VkRenderPassCreateInfo* info, const VkAllocationCallbacks*,
                                                VkRenderPass* out) {
  auto* pass = new RenderPass;
  pass->attachments.assign(info->pAttachments, info->pAttachments + info->attachmentCount);
  const VkSubpassDescription& subpass = info->pSubpasses[0];
  for (uint32_t i = 0; i < subpass.colorAttachmentCount; ++i) {
    pass->colors.push_back(subpass.pColorAttachments[i].attachment);
  }
  if (subpass.pDepthStencilAttachment) {
    pass->depth = subpass.pDepthStencilAttachment->attachment;
  }
  for (uint32_t i = 0; i < info->dependencyCount; ++i) {
    pass->waits_before |= info->pDependencies[i].srcSubpass == VK_SUBPASS_EXTERNAL;
    pass->waits_after |= info->pDependencies[i].dstSubpass == VK_SUBPASS_EXTERNAL;
  }
  *out = To<VkRenderPass>(pass);
  return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL DestroyRenderPass(VkDevice, VkRenderPass pass, const VkAllocationCallbacks*) { delete From<RenderPass>(pass); }

VKAPI_ATTR VkResult VKAPI_CALL CreateFramebuffer(VkDevice, const VkFramebufferCreateInfo* info, const VkAllocationCallbacks*,
                                                 VkFramebuffer* out) {
  auto* framebuffer = new Framebuffer;
  for (uint32_t i = 0; i < info->attachmentCount; ++i) {
    framebuffer->views.push_back(From<ImageView>(info->pAttachments[i]));
  }
  *out = To<VkFramebuffer>(framebuffer);
  return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL DestroyFramebuffer(VkDevice, VkFramebuffer framebuffer, const VkAllocationCallbacks*) {
  delete From<Framebuffer>(framebuffer);
}

}  // namespace

const std::vector<Entry> kPipelineFunctions = {
    DKVK_ENTRY(CreateShaderModule),
    DKVK_ENTRY(DestroyShaderModule),
    DKVK_ENTRY(CreateGraphicsPipelines),
    DKVK_ENTRY(CreateComputePipelines),
    DKVK_ENTRY(DestroyPipeline),
    DKVK_ENTRY(CreateRenderPass),
    DKVK_ENTRY(DestroyRenderPass),
    DKVK_ENTRY(CreateFramebuffer),
    DKVK_ENTRY(DestroyFramebuffer),
};

}  // namespace dkvk
