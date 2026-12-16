// Command buffers, queries and the queue.
#include <vector>
#include <tuple>
#include "objects.h"

#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <array>
#include <map>
#include "profile.h"

#include <algorithm>
#include <cstring>

namespace dkvk {

struct CommandBuffer {
  DkCmdBuf cmd = nullptr;
  // The finished lists. A long buffer is cut into several: each entry of the GPU's command FIFO is a piece of command
  // memory or a full barrier, and a flush of more entries than its ring holds (2048) fails on the Switch. Loading a
  // level, a frame has hundreds of texture uploads with two full barriers each.
  std::vector<DkCmdList> lists;
  uint32_t entries = 0;  // in the list being written
  // A copy (on deko3d's copy engine) since the last full barrier: only a full barrier waits for it. True at the
  // start, for copies of command buffers submitted before.
  bool copied = true;
  bool transfer_drawn = true;  // transfer work other than inline uploads since the GPU last ran dry
  bool pushes_pending = false;  // inline uploads a copy on the copy engine must wait for
  std::vector<Chunk> chunks;  // for the commands
  size_t chunks_used = 0;
  std::vector<Chunk> data;  // for push constants
  size_t data_used = 0;
  uint32_t data_at = 0;

  // What the runtime asked for
  const Pipeline* pipeline = nullptr;
  const Pipeline* compute = nullptr;
  struct Sets {
    std::array<const DescriptorSet*, kMaxSets> sets{};
    std::array<std::array<uint32_t, kMaxDynamic>, kMaxSets> offsets{};
    uint32_t changed = ~0u;  // a bit for each set
  } sets[2];                 // graphics, compute
  alignas(4) uint8_t push_constants[kMaxPushConstants] = {};
  bool push_constants_changed[2] = {true, true};
  DkGpuAddr index_address = 0;
  DkIdxFormat index_format = DkIdxFormat_Uint16;
  std::array<DkBufExtents, 4> vertex_buffers{};
  bool vertex_buffers_changed = false;
  DkScissor scissor{0, 0, 16384, 16384};
  uint8_t stencil_compare[2] = {}, stencil_write[2] = {}, stencil_reference[2] = {};
  bool stencil_changed = true;
  std::array<ImageView*, DK_MAX_RENDER_TARGETS> targets{};
  bool wait_after_pass = false;

  // What deko3d has been told. Each command buffer starts over.
  const Pipeline* bound_pipeline = nullptr;
  const Pipeline* bound_compute = nullptr;
  bool fresh = true;  // nothing yet
  DkRasterizerState rasterizer;
  DkMultisampleState multisample;
  DkColorState color;
  DkColorWriteState color_write;
  std::array<DkBlendState, DK_MAX_RENDER_TARGETS> blend;
  DkDepthStencilState depth_stencil;
  uint32_t sample_mask;
  int restart;  // -1, or the index format
  struct StageState {
    std::array<DkBufExtents, DK_NUM_UNIFORM_BUFS> uniforms;
    std::array<DkBufExtents, DK_NUM_STORAGE_BUFS> storage;
    std::array<DkResHandle, DK_NUM_TEXTURE_BINDINGS> textures;
    std::array<DkResHandle, DK_NUM_IMAGE_BINDINGS> images;
  };
  std::array<StageState, kStages> stages;

  ~CommandBuffer() {
    dkCmdBufDestroy(cmd);
    g_device.command_chunks.Give(chunks);
    g_device.data_chunks.Give(data);
  }
};

namespace {

constexpr uint32_t kEntriesPerList = 256;

/// Counts an entry of the command FIFO, and starts a new list when this one has enough.
void CountEntry(CommandBuffer& c) {
  if (++c.entries >= kEntriesPerList) {
    c.lists.push_back(dkCmdBufFinishList(c.cmd));
    c.entries = 0;
  }
}

void AddCommandMemory(void* user, DkCmdBuf cmd, size_t) {
  auto* c = static_cast<CommandBuffer*>(user);
  ++c->entries;
  if (c->chunks_used == c->chunks.size()) {
    c->chunks.push_back(g_device.command_chunks.Take());
  }
  dkCmdBufAddMemory(cmd, c->chunks[c->chunks_used++].block, 0, g_device.command_chunks.size);
}

/// Room for data the GPU reads, until the command buffer is used again.
uint8_t* TakeData(CommandBuffer& c, uint32_t size, DkGpuAddr& gpu) {
  size = AlignUp(size, DK_UNIFORM_BUF_ALIGNMENT);
  if (!c.data_used || c.data_at + size > g_device.data_chunks.size) {
    if (c.data_used == c.data.size()) {
      c.data.push_back(g_device.data_chunks.Take());
    }
    ++c.data_used;
    c.data_at = 0;
  }
  const Chunk& chunk = c.data[c.data_used - 1];
  gpu = chunk.gpu + c.data_at;
  uint8_t* cpu = chunk.cpu + c.data_at;
  c.data_at += size;
  return cpu;
}

template <typename T>
bool Update(T& now, const T& wanted, bool fresh) {
  if (!fresh && !memcmp(&now, &wanted, sizeof(T))) {
    return false;
  }
  memcpy(&now, &wanted, sizeof(T));
  return true;
}

// --- beginning and ending ---

VKAPI_ATTR VkResult VKAPI_CALL CreateCommandPool(VkDevice, const VkCommandPoolCreateInfo*, const VkAllocationCallbacks*,
                                                 VkCommandPool* out) {
  *out = To<VkCommandPool>(new CommandPool);
  return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL DestroyCommandPool(VkDevice, VkCommandPool pool, const VkAllocationCallbacks*) { delete From<CommandPool>(pool); }

VKAPI_ATTR VkResult VKAPI_CALL ResetCommandPool(VkDevice, VkCommandPool, VkCommandPoolResetFlags) {
  return VK_SUCCESS;  // beginning a command buffer does it
}

VKAPI_ATTR VkResult VKAPI_CALL AllocateCommandBuffers(VkDevice, const VkCommandBufferAllocateInfo* info, VkCommandBuffer* out) {
  auto* pool = From<CommandPool>(info->commandPool);
  for (uint32_t i = 0; i < info->commandBufferCount; ++i) {
    auto buffer = std::make_unique<CommandBuffer>();
    DkCmdBufMaker maker;
    dkCmdBufMakerDefaults(&maker, g_device.device);
    maker.userData = buffer.get();
    maker.cbAddMem = AddCommandMemory;
    buffer->cmd = dkCmdBufCreate(&maker);
    out[i] = To<VkCommandBuffer>(buffer.get());
    pool->buffers.push_back(std::move(buffer));
  }
  return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL BeginCommandBuffer(VkCommandBuffer handle, const VkCommandBufferBeginInfo*) {
  CommandBuffer& c = *From<CommandBuffer>(handle);
  dkCmdBufClear(c.cmd);
  c.lists.clear();
  c.entries = 0;
  c.copied = true;
  c.transfer_drawn = true;
  c.pushes_pending = false;
  c.chunks_used = 0;
  c.data_used = 0;
  AddCommandMemory(&c, c.cmd, 0);
  // Vulkan makes what the host wrote before a submit visible to it. The GPU's caches may still hold the old data of
  // that memory (the constants of a draw, its vertices): without this, a bear was sometimes drawn with old bones.
  dkCmdBufBarrier(c.cmd, DkBarrier_None,
                  DkInvalidateFlags_L2Cache | DkInvalidateFlags_Image | DkInvalidateFlags_Shader | DkInvalidateFlags_Descriptors);

  c.pipeline = c.compute = c.bound_pipeline = c.bound_compute = nullptr;
  c.sets[0] = c.sets[1] = {};
  c.push_constants_changed[0] = c.push_constants_changed[1] = true;
  c.vertex_buffers_changed = false;
  c.scissor = {0, 0, 16384, 16384};
  c.stencil_changed = true;
  c.targets = {};
  c.wait_after_pass = false;
  c.fresh = true;
  c.restart = -2;
  memset(c.stages.data(), 0xFF, sizeof(c.stages));

  dkCmdBufBindImageDescriptorSet(c.cmd, g_device.images.gpu, g_device.images.count);
  dkCmdBufBindSamplerDescriptorSet(c.cmd, g_device.samplers.gpu, g_device.samplers.count);
  // deko3d has Y up in clip space, Vulkan down
  const DkViewportSwizzle swizzle{DkSwizzle_PositiveX, DkSwizzle_NegativeY, DkSwizzle_PositiveZ, DkSwizzle_PositiveW};
  dkCmdBufSetViewportSwizzles(c.cmd, 0, &swizzle, 1);
  return VK_SUCCESS;
}

void WaitForCopies(CommandBuffer& c);

// The host's SetReference (0x14) waits until every engine is idle
constexpr uint32_t kHostWaitForIdle = 4u << 29 | 6u << 13 | 0x14;

/// Before a copy on the copy engine: inline uploads after which no barrier waited must be done
void CopyEngineWaits(CommandBuffer& c) {
  if (std::exchange(c.pushes_pending, false)) {
    dkCmdBufReplayCmds(c.cmd, &kHostWaitForIdle, 1);
  }
}

/// In the safe mode: everything before is finished, copies too, and the caches are dropped
void SafeWait(CommandBuffer& c) {
  if (c.copied) {
    WaitForCopies(c);
  }
  dkCmdBufReplayCmds(c.cmd, &kHostWaitForIdle, 1);
  dkCmdBufBarrier(c.cmd, DkBarrier_Primitives,
                  DkInvalidateFlags_L2Cache | DkInvalidateFlags_Image | DkInvalidateFlags_Shader | DkInvalidateFlags_Descriptors);
}

VKAPI_ATTR VkResult VKAPI_CALL EndCommandBuffer(VkCommandBuffer handle) {
  CommandBuffer& c = *From<CommandBuffer>(handle);
  // A fence signals when the 3D engine is done, not the copy engine: copies at the end would still be reading memory
  // the runtime reuses once the fence says so (a bear's vertices, half of the next frame's)
  if (c.copied) {
    WaitForCopies(c);
  }
  c.lists.push_back(dkCmdBufFinishList(c.cmd));
  return VK_SUCCESS;
}

// --- the state for draws ---

/// Sends the changed part of a stage's slots. Runs of changes go together.
template <typename T, size_t kCount, typename Bind>
void Send(std::array<T, kCount>& now, const std::array<T, kCount>& wanted, uint32_t used, Bind bind) {
  for (uint32_t i = 0; used >> i;) {
    if (!(used >> i & 1) || !memcmp(&now[i], &wanted[i], sizeof(T))) {
      ++i;
      continue;
    }
    const uint32_t first = i;
    for (; i < kCount && used >> i & 1 && memcmp(&now[i], &wanted[i], sizeof(T)); ++i) {
      memcpy(&now[i], &wanted[i], sizeof(T));
    }
    bind(first, &now[first], i - first);
    if (i >= kCount) {
      break;
    }
  }
}

void BindStage(CommandBuffer& c, const Stage& stage, DkStage index, const CommandBuffer::Sets& bound, DkGpuAddr push_constants) {
  CommandBuffer::StageState wanted;  // only the slots in use are filled
  memset(&wanted, 0, sizeof(wanted));
  uint32_t uniforms = 0, storage = 0, textures = 0, images = 0;
  for (const SlotSource& s : stage.slots) {
    const DescriptorSet* set = bound.sets[s.set];
    if (!set) {
      continue;
    }
    const Descriptor& d = set->descriptors[s.index];
    switch (s.kind) {
      case Slot::kUniform:
        wanted.uniforms[s.slot].addr = d.address + (s.dynamic != kNone ? bound.offsets[s.set][s.dynamic] : 0);
        wanted.uniforms[s.slot].size = std::min<uint32_t>(d.size, DK_UNIFORM_BUF_MAX_SIZE);
        uniforms |= 1u << s.slot;
        break;
      case Slot::kStorage:
        wanted.storage[s.slot].addr = d.address + (s.dynamic != kNone ? bound.offsets[s.set][s.dynamic] : 0);
        wanted.storage[s.slot].size = d.size;
        storage |= 1u << s.slot;
        break;
      case Slot::kTexture:
      case Slot::kTexelBuffer: {
        uint32_t sampler = 0;
        if (s.sampler_set != kNone && bound.sets[s.sampler_set]) {
          sampler = bound.sets[s.sampler_set]->descriptors[s.sampler_index].sampler;
        }
        wanted.textures[s.slot] = dkMakeTextureHandle(d.image, sampler);
        textures |= 1u << s.slot;
        break;
      }
      case Slot::kImage:
        wanted.images[s.slot] = dkMakeImageHandle(d.image);
        images |= 1u << s.slot;
        break;
    }
  }
  if (push_constants) {
    wanted.uniforms[stage.push_constant_slot].addr = push_constants;
    wanted.uniforms[stage.push_constant_slot].size = AlignUp(stage.push_constant_size, DK_UNIFORM_BUF_ALIGNMENT);
    uniforms |= 1u << stage.push_constant_slot;
  }
  CommandBuffer::StageState& now = c.stages[index];
  const DkCmdBuf cmd = c.cmd;
  Send(now.uniforms, wanted.uniforms, uniforms,
       [&](uint32_t first, const DkBufExtents* b, uint32_t n) { dkCmdBufBindUniformBuffers(cmd, index, first, b, n); });
  Send(now.storage, wanted.storage, storage,
       [&](uint32_t first, const DkBufExtents* b, uint32_t n) { dkCmdBufBindStorageBuffers(cmd, index, first, b, n); });
  Send(now.textures, wanted.textures, textures,
       [&](uint32_t first, const DkResHandle* h, uint32_t n) { dkCmdBufBindTextures(cmd, index, first, h, n); });
  Send(now.images, wanted.images, images,
       [&](uint32_t first, const DkResHandle* h, uint32_t n) { dkCmdBufBindImages(cmd, index, first, h, n); });
}

/// Brings the resources of a pipeline's stages up to date.
void BindResources(CommandBuffer& c, const Pipeline& pipeline, int point, bool pipeline_changed) {
  CommandBuffer::Sets& bound = c.sets[point];
  const bool push_changed = std::exchange(c.push_constants_changed[point], false);
  DkGpuAddr push_constants = 0;
  for (uint32_t i = 0; i < kStages; ++i) {
    const Stage& stage = pipeline.stages[i];
    if (!stage.present) {
      continue;
    }
    const bool uses_push = stage.push_constant_slot != kNone;
    const bool new_push = uses_push && (push_changed || pipeline_changed);
    if (!pipeline_changed && !new_push && !(stage.sets & bound.changed)) {
      continue;
    }
    if (new_push && !push_constants) {
      memcpy(TakeData(c, kMaxPushConstants, push_constants), c.push_constants, kMaxPushConstants);
    }
    BindStage(c, stage, static_cast<DkStage>(i), bound, new_push ? push_constants : 0);
  }
  bound.changed = 0;
}

/// deko3d's own function for this uses the colour's target factor for alpha too.
void BindBlend(DkCmdBuf cmd, uint32_t first, const DkBlendState* states, uint32_t count) {
  const auto factor = [](DkBlendFactor f) -> uint32_t { return (f & 0x1F) | (f & 0x20 ? 0xC000 : 0); };
  uint32_t words[DK_MAX_RENDER_TARGETS * 7];
  uint32_t* w = words;
  for (uint32_t i = 0; i < count; ++i) {
    const DkBlendState& s = states[i];
    *w++ = 0x20060000 | (0x781 + 8 * (first + i));  // six registers of the 3D engine from here
    *w++ = s.colorBlendOp;
    *w++ = factor(s.srcColorBlendFactor);
    *w++ = factor(s.dstColorBlendFactor);
    *w++ = s.alphaBlendOp;
    *w++ = factor(s.srcAlphaBlendFactor);
    *w++ = factor(s.dstAlphaBlendFactor);
  }
  dkCmdBufReplayCmds(cmd, words, static_cast<uint32_t>(w - words));
}

void BindPipelineState(CommandBuffer& c, const Pipeline& p) {
  const DkCmdBuf cmd = c.cmd;
  const DkShader* shaders[DkStage_MaxGraphics];
  uint32_t count = 0;
  for (uint32_t i = 0; i < DkStage_MaxGraphics; ++i) {
    if (p.stages[i].present) {
      shaders[count++] = &p.stages[i].shader;
    }
  }
  dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, shaders, count);

  if (Update(c.rasterizer, p.rasterizer, c.fresh)) dkCmdBufBindRasterizerState(cmd, &p.rasterizer);
  if (Update(c.multisample, p.multisample, c.fresh)) dkCmdBufBindMultisampleState(cmd, &p.multisample);
  if (Update(c.sample_mask, p.sample_mask, c.fresh)) dkCmdBufSetSampleMask(cmd, p.sample_mask);
  if (Update(c.color, p.color, c.fresh)) dkCmdBufBindColorState(cmd, &p.color);
  if (Update(c.color_write, p.color_write, c.fresh)) dkCmdBufBindColorWriteState(cmd, &p.color_write);
  if (Update(c.depth_stencil, p.depth_stencil, c.fresh)) dkCmdBufBindDepthStencilState(cmd, &p.depth_stencil);
  if (p.color.blendEnableMask) {
    for (uint32_t i = 0; i < DK_MAX_RENDER_TARGETS; ++i) {
      if (p.color.blendEnableMask >> i & 1) {
        BindBlend(cmd, i, &p.blend[i], 1);
      }
    }
  }
  if (p.patch_size) {
    dkCmdBufSetPatchSize(cmd, p.patch_size);
  }
  dkCmdBufBindVtxAttribState(cmd, p.attributes.data(), p.attribute_count);
  dkCmdBufBindVtxBufferState(cmd, p.buffers.data(), p.buffer_count);

  if (!p.dynamic_bias && p.rasterizer.depthBiasEnableMask) {
    dkCmdBufSetDepthBias(cmd, p.bias[0], p.bias[1], p.bias[2]);
  }
  if (!p.dynamic_blend && p.color.blendEnableMask) {
    dkCmdBufSetBlendConst(cmd, p.blend_constants[0], p.blend_constants[1], p.blend_constants[2], p.blend_constants[3]);
  }
  for (int i = 0; i < 2; ++i) {
    if (!p.dynamic_compare) c.stencil_compare[i] = p.stencil_compare[i];
    if (!p.dynamic_write) c.stencil_write[i] = p.stencil_write[i];
    if (!p.dynamic_reference) c.stencil_reference[i] = p.stencil_reference[i];
  }
  if (p.depth_stencil.stencilTestEnable) {
    c.stencil_changed = true;
  }
  c.fresh = false;
}

/// Returns false when there's nothing to draw with.
bool PrepareDraw(CommandBuffer& c, bool indexed) {
  const Pipeline* p = c.pipeline;
  if (!p) {
    return false;
  }
  const bool changed = p != c.bound_pipeline;
  if (changed) {
    BindPipelineState(c, *p);
    c.bound_pipeline = p;
  }
  BindResources(c, *p, 0, changed);
  if (c.vertex_buffers_changed && p->buffer_count) {
    dkCmdBufBindVtxBuffers(c.cmd, 0, c.vertex_buffers.data(), p->buffer_count);
    c.vertex_buffers_changed = false;
  }
  if (c.stencil_changed && p->depth_stencil.stencilTestEnable) {
    dkCmdBufSetStencil(c.cmd, DkFace_Front, c.stencil_write[0], c.stencil_reference[0], c.stencil_compare[0]);
    dkCmdBufSetStencil(c.cmd, DkFace_Back, c.stencil_write[1], c.stencil_reference[1], c.stencil_compare[1]);
    c.stencil_changed = false;
  }
  if (const int restart = indexed && p->restart ? c.index_format : -1; restart != c.restart) {
    dkCmdBufSetPrimitiveRestart(c.cmd, restart >= 0, restart == DkIdxFormat_Uint16 ? 0xFFFF : 0xFFFFFFFF);
    c.restart = restart;
  }
  return true;
}

VKAPI_ATTR void VKAPI_CALL CmdDraw(VkCommandBuffer handle, uint32_t vertices, uint32_t instances, uint32_t first_vertex,
                                   uint32_t first_instance) {
  CommandBuffer& c = *From<CommandBuffer>(handle);
  if (PrepareDraw(c, false)) {
    if (SafeOn()) {
      SafeWait(c);
    }
    dkCmdBufDraw(c.cmd, c.pipeline->primitive, vertices, instances, first_vertex, first_instance);
    TrailStep(c.cmd, c.pipeline, "draw", vertices, instances);
  }
}

VKAPI_ATTR void VKAPI_CALL CmdDrawIndexed(VkCommandBuffer handle, uint32_t indices, uint32_t instances, uint32_t first_index,
                                          int32_t vertex_offset, uint32_t first_instance) {
  CommandBuffer& c = *From<CommandBuffer>(handle);
  if (PrepareDraw(c, true)) {
    if (SafeOn()) {
      SafeWait(c);
    }
    dkCmdBufDrawIndexed(c.cmd, c.pipeline->primitive, indices, instances, first_index, vertex_offset, first_instance);
    TrailStep(c.cmd, c.pipeline, "indexed draw", indices, instances);
  }
}

VKAPI_ATTR void VKAPI_CALL CmdDispatch(VkCommandBuffer handle, uint32_t x, uint32_t y, uint32_t z) {
  CommandBuffer& c = *From<CommandBuffer>(handle);
  const Pipeline* p = c.compute;
  if (!p) {
    return;
  }
  const bool changed = p != c.bound_compute;
  if (changed) {
    const DkShader* shader = &p->stages[DkStage_Compute].shader;
    dkCmdBufBindShaders(c.cmd, DkStageFlag_Compute, &shader, 1);
    c.bound_compute = p;
  }
  BindResources(c, *p, 1, changed);
  if (SafeOn()) {
    SafeWait(c);
  }
  dkCmdBufDispatchCompute(c.cmd, x, y, z);
  TrailStep(c.cmd, p, "dispatch", x, y);
}

// --- binding ---

VKAPI_ATTR void VKAPI_CALL CmdBindPipeline(VkCommandBuffer handle, VkPipelineBindPoint point, VkPipeline pipeline) {
  CommandBuffer& c = *From<CommandBuffer>(handle);
  (point == VK_PIPELINE_BIND_POINT_COMPUTE ? c.compute : c.pipeline) = From<Pipeline>(pipeline);
}

VKAPI_ATTR void VKAPI_CALL CmdBindDescriptorSets(VkCommandBuffer handle, VkPipelineBindPoint point, VkPipelineLayout, uint32_t first,
                                                 uint32_t count, const VkDescriptorSet* sets, uint32_t, const uint32_t* offsets) {
  CommandBuffer& c = *From<CommandBuffer>(handle);
  CommandBuffer::Sets& bound = c.sets[point == VK_PIPELINE_BIND_POINT_COMPUTE];
  for (uint32_t i = 0; i < count; ++i) {
    const auto* set = From<const DescriptorSet>(sets[i]);
    bound.sets[first + i] = set;
    bound.changed |= 1u << (first + i);
    if (set) {
      NoteDescriptors(*set, offsets);
      std::copy_n(offsets, set->layout->dynamic_count, bound.offsets[first + i].data());
      offsets += set->layout->dynamic_count;
    }
  }
}

VKAPI_ATTR void VKAPI_CALL CmdPushConstants(VkCommandBuffer handle, VkPipelineLayout, VkShaderStageFlags, uint32_t offset, uint32_t size,
                                            const void* data) {
  CommandBuffer& c = *From<CommandBuffer>(handle);
  memcpy(c.push_constants + offset, data, size);
  c.push_constants_changed[0] = c.push_constants_changed[1] = true;
}

VKAPI_ATTR void VKAPI_CALL CmdBindIndexBuffer(VkCommandBuffer handle, VkBuffer buffer, VkDeviceSize offset, VkIndexType type) {
  CommandBuffer& c = *From<CommandBuffer>(handle);
  c.index_address = From<Buffer>(buffer)->gpu + offset;
  c.index_format = type == VK_INDEX_TYPE_UINT32 ? DkIdxFormat_Uint32 : DkIdxFormat_Uint16;
  dkCmdBufBindIdxBuffer(c.cmd, c.index_format, c.index_address);
}

VKAPI_ATTR void VKAPI_CALL CmdBindVertexBuffers(VkCommandBuffer handle, uint32_t first, uint32_t count, const VkBuffer* buffers,
                                                const VkDeviceSize* offsets) {
  CommandBuffer& c = *From<CommandBuffer>(handle);
  for (uint32_t i = 0; i < count; ++i) {
    const Buffer& buffer = *From<Buffer>(buffers[i]);
    c.vertex_buffers[first + i] = {buffer.gpu + offsets[i], static_cast<uint32_t>(buffer.size - offsets[i])};
  }
  c.vertex_buffers_changed = true;
}

VKAPI_ATTR void VKAPI_CALL CmdSetViewport(VkCommandBuffer handle, uint32_t first, uint32_t count, const VkViewport* viewports) {
  CommandBuffer& c = *From<CommandBuffer>(handle);
  for (uint32_t i = 0; i < count; ++i) {
    const VkViewport& v = viewports[i];
    const float k = QuarterOn() ? 0.5f : 1.0f;
    const DkViewport viewport{v.x * k, v.y * k, v.width * k, v.height * k, v.minDepth, v.maxDepth};
    dkCmdBufSetViewports(c.cmd, first + i, &viewport, 1);
  }
}

DkScissor ToScissor(const VkRect2D& r) {
  constexpr int64_t kMax = 16384;
  const int64_t x0 = std::clamp<int64_t>(r.offset.x, 0, kMax), y0 = std::clamp<int64_t>(r.offset.y, 0, kMax);
  const int64_t x1 = std::clamp<int64_t>(int64_t(r.offset.x) + r.extent.width, x0, kMax);
  const int64_t y1 = std::clamp<int64_t>(int64_t(r.offset.y) + r.extent.height, y0, kMax);
  return {static_cast<uint32_t>(x0), static_cast<uint32_t>(y0), static_cast<uint32_t>(x1 - x0), static_cast<uint32_t>(y1 - y0)};
}

VKAPI_ATTR void VKAPI_CALL CmdSetScissor(VkCommandBuffer handle, uint32_t, uint32_t count, const VkRect2D* scissors) {
  CommandBuffer& c = *From<CommandBuffer>(handle);
  if (count) {
    c.scissor = ToScissor(scissors[0]);
    if (QuarterOn()) {
      c.scissor = {c.scissor.x / 2, c.scissor.y / 2, (c.scissor.width + 1) / 2, (c.scissor.height + 1) / 2};
    }
    dkCmdBufSetScissors(c.cmd, 0, &c.scissor, 1);
  }
}

VKAPI_ATTR void VKAPI_CALL CmdSetDepthBias(VkCommandBuffer handle, float constant, float clamp, float slope) {
  dkCmdBufSetDepthBias(From<CommandBuffer>(handle)->cmd, constant, clamp, slope);
}

VKAPI_ATTR void VKAPI_CALL CmdSetBlendConstants(VkCommandBuffer handle, const float b[4]) {
  dkCmdBufSetBlendConst(From<CommandBuffer>(handle)->cmd, b[0], b[1], b[2], b[3]);
}

void SetStencil(CommandBuffer& c, uint8_t (&values)[2], VkStencilFaceFlags faces, uint32_t value) {
  if (faces & VK_STENCIL_FACE_FRONT_BIT) values[0] = static_cast<uint8_t>(value);
  if (faces & VK_STENCIL_FACE_BACK_BIT) values[1] = static_cast<uint8_t>(value);
  c.stencil_changed = true;
}

VKAPI_ATTR void VKAPI_CALL CmdSetStencilCompareMask(VkCommandBuffer handle, VkStencilFaceFlags faces, uint32_t value) {
  SetStencil(*From<CommandBuffer>(handle), From<CommandBuffer>(handle)->stencil_compare, faces, value);
}
VKAPI_ATTR void VKAPI_CALL CmdSetStencilWriteMask(VkCommandBuffer handle, VkStencilFaceFlags faces, uint32_t value) {
  SetStencil(*From<CommandBuffer>(handle), From<CommandBuffer>(handle)->stencil_write, faces, value);
}
VKAPI_ATTR void VKAPI_CALL CmdSetStencilReference(VkCommandBuffer handle, VkStencilFaceFlags faces, uint32_t value) {
  SetStencil(*From<CommandBuffer>(handle), From<CommandBuffer>(handle)->stencil_reference, faces, value);
}

// --- barriers ---

// Waits until every copy before is done: the copy engine writes a new number to memory after its earlier copies
// (a 4-byte copy, non-pipelined, that releases a semaphore), and the host waits for that number before reading on. A
// full barrier would also wait for them, but it starts an entry of the command FIFO, and with those a level load timed
// out on the Switch; the host's wait for idle alone let draws read vertices still being copied (a bear in streaks).
void WaitForCopies(CommandBuffer& c) {
  static Memory fence;
  static std::once_flag once;
  std::call_once(once, [] { CreateMemory(DK_MEMBLOCK_ALIGNMENT, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuUncached, fence); });
  if (!fence.gpu) {
    return;
  }
  static std::atomic<uint32_t> next{1};
  const uint32_t value = next++;
  const uint64_t at = fence.gpu, scratch = fence.gpu + 16;
  const auto hi = [](uint64_t a) { return static_cast<uint32_t>(a >> 32); };
  const auto lo = [](uint64_t a) { return static_cast<uint32_t>(a); };
  const auto increasing = [](uint32_t count, uint32_t subchannel, uint32_t method) {
    return 1u << 29 | count << 16 | subchannel << 13 | method;
  };
  constexpr uint32_t kCopy = 4, kHost = 6;
  // LaunchDma: non-pipelined, flush, release one word, pitch to pitch
  constexpr uint32_t kLaunch = 2 | 1 << 2 | 1 << 3 | 1 << 7 | 1 << 8;
  const uint32_t words[] = {
      increasing(3, kCopy, 0x90), hi(at), lo(at), value,                     // SetSemaphoreA, B, Payload
      increasing(4, kCopy, 0x100), hi(at), lo(at), hi(scratch), lo(scratch),  // OffsetIn, OffsetOut
      increasing(1, kCopy, 0x106), 4,                                         // LineLengthIn
      4u << 29 | kLaunch << 16 | kCopy << 13 | 0xC0,                          // LaunchDma
      increasing(4, kHost, 0x4), hi(at), lo(at), value, 1,                    // the host acquires (equal)
  };
  dkCmdBufReplayCmds(c.cmd, words, sizeof(words) / sizeof(words[0]));
  c.copied = false;
}

VKAPI_ATTR void VKAPI_CALL CmdPipelineBarrier(VkCommandBuffer handle, VkPipelineStageFlags before, VkPipelineStageFlags after,
                                              VkDependencyFlags, uint32_t memory_count, const VkMemoryBarrier* memories,
                                              uint32_t buffer_count, const VkBufferMemoryBarrier* buffers, uint32_t image_count,
                                              const VkImageMemoryBarrier* images) {
  VkAccessFlags reads = 0;
  for (uint32_t i = 0; i < memory_count; ++i) reads |= memories[i].dstAccessMask;
  for (uint32_t i = 0; i < buffer_count; ++i) reads |= buffers[i].dstAccessMask;
  for (uint32_t i = 0; i < image_count; ++i) reads |= images[i].dstAccessMask;

  constexpr VkPipelineStageFlags kTargets = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                            VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
  constexpr VkPipelineStageFlags kOther = VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_HOST_BIT;  // not the 3D engine
  CommandBuffer& c = *From<CommandBuffer>(handle);
  DkBarrier barrier;
  bool wait_for_all = false;
  if (!(before & ~VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT)) {
    barrier = DkBarrier_None;
  } else if (after & VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT) {
    barrier = DkBarrier_Full;  // the host reads the parameters from memory: it mustn't fetch ahead
  } else if (!c.copied && !((before | after) & VK_PIPELINE_STAGE_HOST_BIT) && before == VK_PIPELINE_STAGE_TRANSFER_BIT &&
             after == VK_PIPELINE_STAGE_TRANSFER_BIT) {
    // Between copies the 3D engine wrote itself (see CmdCopyBuffer): it writes them in order
    barrier = DkBarrier_None;
  } else if (before == VK_PIPELINE_STAGE_TRANSFER_BIT && !c.copied && !c.transfer_drawn &&
             !(after & VK_PIPELINE_STAGE_HOST_BIT)) {
    // After uploads the 3D engine wrote itself, as it read the command list: later draws come after them, so the
    // caches need dropping but the GPU needn't run dry (half of a level's barriers). A copy on the copy engine
    // waits for them itself (CopyEngineWaits).
    barrier = DkBarrier_None;
    c.pushes_pending = true;
  } else if ((before | after) & kOther) {
    // Copies run on deko3d's copy engine. Its full barrier also starts an entry of the GPU's command FIFO with
    // prefetch off, and with those a level load timed out on the Switch (every run that used them); the host's wait
    // for idle (what the full barrier sends, without the entry) did not. Copies the 3D engine wrote need only its
    // own wait.
    barrier = DkBarrier_Primitives;
    wait_for_all = c.copied || ((before | after) & VK_PIPELINE_STAGE_HOST_BIT);
  } else if (!(before & ~(kTargets | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT)) &&
             !(after & ~(kTargets | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT))) {
    barrier = DkBarrier_Fragments;  // in the order of the pixels
  } else {
    barrier = DkBarrier_Primitives;
  }
  if (SafeOn()) {
    if (barrier != DkBarrier_Full) {
      barrier = DkBarrier_Primitives;
    }
    wait_for_all = true;
    reads |= VK_ACCESS_SHADER_READ_BIT;
    before |= VK_PIPELINE_STAGE_HOST_BIT;
  }
  uint32_t invalidate = 0;
  if (reads & (VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_INPUT_ATTACHMENT_READ_BIT)) {
    invalidate |= DkInvalidateFlags_Image | DkInvalidateFlags_Shader;
  }
  if (reads & VK_ACCESS_UNIFORM_READ_BIT) {
    invalidate |= DkInvalidateFlags_Shader;
  }
  if (before & VK_PIPELINE_STAGE_HOST_BIT) {
    invalidate |= DkInvalidateFlags_L2Cache;
  }
  static const bool stats = getenv("DKVK_BARRIER_STATS") != nullptr;  // PC only: what the barriers are
  if (stats) {
    static std::map<std::tuple<uint32_t, uint32_t, uint32_t, int, bool, uint32_t>, uint32_t> tally;
    static uint32_t total = 0;
    ++tally[{before, after, reads, int(barrier), wait_for_all, invalidate}];
    if (++total == 200000) {
      std::vector<std::pair<uint32_t, std::tuple<uint32_t, uint32_t, uint32_t, int, bool, uint32_t>>> list;
      for (auto& [k, n] : tally) list.push_back({n, k});
      std::sort(list.rbegin(), list.rend());
      for (size_t i = 0; i < std::min<size_t>(list.size(), 16); ++i) {
        auto [b0, a0, r0, m0, w0, i0] = list[i].second;
        char line[160];
        snprintf(line, sizeof(line), "barriers: %6u before %05x after %05x reads %05x -> mode %d wait %d invalidate %x",
                 list[i].first, b0, a0, r0, m0, w0, i0);
        Log(line);
      }
      tally.clear();
      total = 0;
    }
  }
  if (barrier != DkBarrier_None || invalidate) {
    if (wait_for_all && c.copied) {
      WaitForCopies(c);
    }
    if (wait_for_all) {
      dkCmdBufReplayCmds(c.cmd, &kHostWaitForIdle, 1);
    }
    dkCmdBufBarrier(c.cmd, barrier, invalidate);
    if (barrier == DkBarrier_Primitives || barrier == DkBarrier_Full) {
      c.transfer_drawn = false;  // all before is done
      c.pushes_pending = false;
    }
    ProfileMark(c.cmd, barrier == DkBarrier_Full ? "full barrier" : "barrier");
    if (barrier == DkBarrier_Full) {
      c.copied = false;
      CountEntry(c);
    }
  }
}

// --- render targets ---

struct Target {
  ImageView* view = nullptr;
  VkAttachmentLoadOp load = VK_ATTACHMENT_LOAD_OP_LOAD;
  VkAttachmentLoadOp load_stencil = VK_ATTACHMENT_LOAD_OP_LOAD;
  VkClearValue clear{};
};

void BindTargets(CommandBuffer& c, const Target* colors, uint32_t color_count, const Target& depth, const VkRect2D& area) {
  // deko3d wants an image for every number up to the last, so the unused ones get one first and are then turned off
  const DkImageView* views[DK_MAX_RENDER_TARGETS];
  while (color_count && !colors[color_count - 1].view) {
    --color_count;
  }
  c.targets = {};
  const DkImageView* any = nullptr;
  for (uint32_t i = 0; i < color_count; ++i) {
    if ((c.targets[i] = colors[i].view)) {
      any = &colors[i].view->target;
      NoteTarget(colors[i].view->image);
    }
  }
  uint32_t off[DK_MAX_RENDER_TARGETS];
  uint32_t off_count = 0;
  for (uint32_t i = 0; i < color_count; ++i) {
    if (colors[i].view) {
      views[i] = &colors[i].view->target;
    } else {
      views[i] = any;
      off[off_count++] = 0x80000000 | (0x204 + 0x10 * i);  // the format register of this target: none
    }
  }
  dkCmdBufBindRenderTargets(c.cmd, views, color_count, depth.view ? &depth.view->target : nullptr);
  if (off_count) {
    dkCmdBufReplayCmds(c.cmd, off, off_count);
  }

  bool cleared = false;
  const auto limit = [&] {
    if (!std::exchange(cleared, true)) {
      const DkScissor scissor = ToScissor(area);
      dkCmdBufSetScissors(c.cmd, 0, &scissor, 1);
    }
  };
  for (uint32_t i = 0; i < color_count; ++i) {
    if (colors[i].view && colors[i].load == VK_ATTACHMENT_LOAD_OP_CLEAR) {
      limit();
      dkCmdBufClearColor(c.cmd, i, DkColorMask_RGBA, &colors[i].clear.color);
    }
  }
  if (depth.view) {
    const bool clear_depth = depth.load == VK_ATTACHMENT_LOAD_OP_CLEAR, clear_stencil = depth.load_stencil == VK_ATTACHMENT_LOAD_OP_CLEAR;
    if (clear_depth || clear_stencil) {
      limit();
      dkCmdBufClearDepthStencil(c.cmd, clear_depth, depth.clear.depthStencil.depth, clear_stencil ? 0xFF : 0,
                                static_cast<uint8_t>(depth.clear.depthStencil.stencil));
    }
  }
  if (cleared) {
    dkCmdBufSetScissors(c.cmd, 0, &c.scissor, 1);
  }
}

VKAPI_ATTR void VKAPI_CALL CmdBeginRenderPass(VkCommandBuffer handle, const VkRenderPassBeginInfo* info, VkSubpassContents) {
  CommandBuffer& c = *From<CommandBuffer>(handle);
  const RenderPass& pass = *From<RenderPass>(info->renderPass);
  const Framebuffer& framebuffer = *From<Framebuffer>(info->framebuffer);
  const auto target = [&](uint32_t attachment) {
    Target t;
    if (attachment != VK_ATTACHMENT_UNUSED) {
      t.view = framebuffer.views[attachment];
      t.load = pass.attachments[attachment].loadOp;
      t.load_stencil = pass.attachments[attachment].stencilLoadOp;
      if (attachment < info->clearValueCount) {
        t.clear = info->pClearValues[attachment];
      }
    }
    return t;
  };
  if (pass.waits_before) {
    dkCmdBufBarrier(c.cmd, DkBarrier_Fragments, DkInvalidateFlags_Image);
  }
  Target colors[DK_MAX_RENDER_TARGETS];
  for (size_t i = 0; i < pass.colors.size(); ++i) {
    colors[i] = target(pass.colors[i]);
  }
  BindTargets(c, colors, static_cast<uint32_t>(pass.colors.size()), target(pass.depth), info->renderArea);
  c.wait_after_pass = pass.waits_after;
}

VKAPI_ATTR void VKAPI_CALL CmdEndRenderPass(VkCommandBuffer handle) {
  CommandBuffer& c = *From<CommandBuffer>(handle);
  if (std::exchange(c.wait_after_pass, false)) {
    dkCmdBufBarrier(c.cmd, DkBarrier_Fragments, DkInvalidateFlags_Image);
  }
}

VKAPI_ATTR void VKAPI_CALL CmdBeginRendering(VkCommandBuffer handle, const VkRenderingInfo* info) {
  CommandBuffer& c = *From<CommandBuffer>(handle);
  Target colors[DK_MAX_RENDER_TARGETS];
  for (uint32_t i = 0; i < info->colorAttachmentCount; ++i) {
    const VkRenderingAttachmentInfo& a = info->pColorAttachments[i];
    colors[i].view = From<ImageView>(a.imageView);
    colors[i].load = a.loadOp;
    colors[i].clear = a.clearValue;
  }
  Target depth;
  if (const auto* a = info->pDepthAttachment) {
    depth.view = From<ImageView>(a->imageView);
    depth.load = a->loadOp;
    depth.clear.depthStencil.depth = a->clearValue.depthStencil.depth;
  }
  if (const auto* a = info->pStencilAttachment; a && a->imageView) {
    depth.view = From<ImageView>(a->imageView);
    depth.load_stencil = a->loadOp;
    depth.clear.depthStencil.stencil = a->clearValue.depthStencil.stencil;
  }
  BindTargets(c, colors, info->colorAttachmentCount, depth, info->renderArea);
}

VKAPI_ATTR void VKAPI_CALL CmdEndRendering(VkCommandBuffer) {}

VKAPI_ATTR void VKAPI_CALL CmdClearAttachments(VkCommandBuffer handle, uint32_t count, const VkClearAttachment* attachments,
                                               uint32_t rect_count, const VkClearRect* rects) {
  CommandBuffer& c = *From<CommandBuffer>(handle);
  for (uint32_t r = 0; r < rect_count; ++r) {
    const DkScissor scissor = ToScissor(rects[r].rect);
    if (!scissor.width || !scissor.height) {
      continue;
    }
    dkCmdBufSetScissors(c.cmd, 0, &scissor, 1);
    for (uint32_t i = 0; i < count; ++i) {
      const VkClearAttachment& a = attachments[i];
      if (a.aspectMask & VK_IMAGE_ASPECT_COLOR_BIT) {
        if (a.colorAttachment < c.targets.size() && c.targets[a.colorAttachment]) {
          dkCmdBufClearColor(c.cmd, a.colorAttachment, DkColorMask_RGBA, &a.clearValue.color);
        }
      } else {
        dkCmdBufClearDepthStencil(c.cmd, a.aspectMask & VK_IMAGE_ASPECT_DEPTH_BIT, a.clearValue.depthStencil.depth,
                                  a.aspectMask & VK_IMAGE_ASPECT_STENCIL_BIT ? 0xFF : 0,
                                  static_cast<uint8_t>(a.clearValue.depthStencil.stencil));
      }
    }
  }
  dkCmdBufSetScissors(c.cmd, 0, &c.scissor, 1);
}

VKAPI_ATTR void VKAPI_CALL CmdClearColorImage(VkCommandBuffer handle, VkImage image_handle, VkImageLayout, const VkClearColorValue* color,
                                              uint32_t count, const VkImageSubresourceRange* ranges) {
  From<CommandBuffer>(handle)->transfer_drawn = true;
  CommandBuffer& c = *From<CommandBuffer>(handle);
  const Image& image = *From<Image>(image_handle);
  const DkScissor all{0, 0, 16384, 16384};
  dkCmdBufSetScissors(c.cmd, 0, &all, 1);
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t mips = ranges[i].levelCount == VK_REMAINING_MIP_LEVELS ? image.mips - ranges[i].baseMipLevel : ranges[i].levelCount;
    for (uint32_t mip = 0; mip < mips; ++mip) {
      DkImageView view;
      dkImageViewDefaults(&view, &image.image);
      view.mipLevelOffset = static_cast<uint8_t>(ranges[i].baseMipLevel + mip);
      view.mipLevelCount = 1;
      const DkImageView* views[] = {&view};
      dkCmdBufBindRenderTargets(c.cmd, views, 1, nullptr);
      dkCmdBufClearColor(c.cmd, 0, DkColorMask_RGBA, color);
    }
  }
  c.targets = {};
  dkCmdBufSetScissors(c.cmd, 0, &c.scissor, 1);
  // It counts as a transfer for Vulkan, but pixels drew it
  dkCmdBufBarrier(c.cmd, DkBarrier_Fragments, DkInvalidateFlags_Image);
}

// --- copies ---

VKAPI_ATTR void VKAPI_CALL CmdCopyBuffer(VkCommandBuffer handle, VkBuffer from, VkBuffer to, uint32_t count, const VkBufferCopy* regions) {
  CommandBuffer& c = *From<CommandBuffer>(handle);
  const Buffer& source = *From<Buffer>(from);
  for (uint32_t i = 0; i < count; ++i) {
    // Small copies from memory the CPU sees (the runtime's uploads of game memory, about 650 a frame in a level) go
    // in the command list and the 3D engine writes them, in order with the draws: no copy engine to wait for
    constexpr VkDeviceSize kInline = 64 << 10;
    if (source.memory && source.memory->cpu && regions[i].size <= kInline && !(regions[i].size & 3) &&
        !((From<Buffer>(to)->gpu + regions[i].dstOffset) & 3)) {
      const uint8_t* bytes = source.memory->cpu + source.offset + regions[i].srcOffset;
      for (VkDeviceSize done = 0; done < regions[i].size;) {
        const uint32_t part = static_cast<uint32_t>(std::min<VkDeviceSize>(regions[i].size - done, 0x7FFC));
        dkCmdBufPushData(c.cmd, From<Buffer>(to)->gpu + regions[i].dstOffset + done, bytes + done, part);
        done += part;
      }
      if (SafeOn()) {
        SafeWait(c);
      }
      continue;
    }
    CopyEngineWaits(c);
    c.copied = true;
    c.transfer_drawn = true;
    dkCmdBufCopyBuffer(From<CommandBuffer>(handle)->cmd, From<Buffer>(from)->gpu + regions[i].srcOffset,
                       From<Buffer>(to)->gpu + regions[i].dstOffset, static_cast<uint32_t>(regions[i].size));
    TrailStep(From<CommandBuffer>(handle)->cmd, nullptr, "copy buffer", static_cast<uint32_t>(regions[i].size), 0);
    if (SafeOn()) {
      SafeWait(c);
    }
  }
}

/// How a region of an image and of a buffer are told to deko3d.
void ToCopy(const Image& image, const Buffer& buffer, const VkBufferImageCopy& r, DkImageView& view, DkImageRect& rect, DkCopyBuf& copy) {
  const Format& f = *image.format;
  dkImageViewDefaults(&view, &image.image);
  view.mipLevelOffset = static_cast<uint8_t>(r.imageSubresource.mipLevel);
  view.mipLevelCount = 1;
  const bool is_3d = image.type == VK_IMAGE_TYPE_3D;
  rect = {static_cast<uint32_t>(r.imageOffset.x),
          static_cast<uint32_t>(r.imageOffset.y),
          is_3d ? static_cast<uint32_t>(r.imageOffset.z) : r.imageSubresource.baseArrayLayer,
          r.imageExtent.width,
          r.imageExtent.height,
          is_3d ? r.imageExtent.depth : r.imageSubresource.layerCount};
  const uint32_t row = r.bufferRowLength ? r.bufferRowLength : r.imageExtent.width;
  const uint32_t rows = r.bufferImageHeight ? r.bufferImageHeight : r.imageExtent.height;
  copy.addr = buffer.gpu + r.bufferOffset;
  copy.rowLength = (row + f.block_size - 1) / f.block_size * f.block_bytes;             // in bytes
  copy.imageHeight = (rows + f.block_size - 1) / f.block_size * copy.rowLength;  // also in bytes
}

VKAPI_ATTR void VKAPI_CALL CmdCopyBufferToImage(VkCommandBuffer handle, VkBuffer from, VkImage to, VkImageLayout, uint32_t count,
                                                const VkBufferImageCopy* regions) {
  From<CommandBuffer>(handle)->transfer_drawn = true;
  CopyEngineWaits(*From<CommandBuffer>(handle));
  for (uint32_t i = 0; i < count; ++i) {
    DkImageView view;
    DkImageRect rect;
    DkCopyBuf copy;
    ToCopy(*From<Image>(to), *From<Buffer>(from), regions[i], view, rect, copy);
    From<CommandBuffer>(handle)->copied = true;
    dkCmdBufCopyBufferToImage(From<CommandBuffer>(handle)->cmd, &copy, &view, &rect, 0);
    TrailStep(From<CommandBuffer>(handle)->cmd, nullptr, "copy to image", rect.width, rect.height);
  }
}

VKAPI_ATTR void VKAPI_CALL CmdCopyImageToBuffer(VkCommandBuffer handle, VkImage from, VkImageLayout, VkBuffer to, uint32_t count,
                                                const VkBufferImageCopy* regions) {
  From<CommandBuffer>(handle)->transfer_drawn = true;
  CopyEngineWaits(*From<CommandBuffer>(handle));
  for (uint32_t i = 0; i < count; ++i) {
    DkImageView view;
    DkImageRect rect;
    DkCopyBuf copy;
    ToCopy(*From<Image>(from), *From<Buffer>(to), regions[i], view, rect, copy);
    From<CommandBuffer>(handle)->copied = true;
    dkCmdBufCopyImageToBuffer(From<CommandBuffer>(handle)->cmd, &view, &rect, &copy, 0);
    TrailStep(From<CommandBuffer>(handle)->cmd, nullptr, "copy from image", rect.width, rect.height);
  }
}

VKAPI_ATTR void VKAPI_CALL CmdCopyImage(VkCommandBuffer handle, VkImage from, VkImageLayout, VkImage to, VkImageLayout, uint32_t count,
                                        const VkImageCopy* regions) {
  CommandBuffer& c = *From<CommandBuffer>(handle);
  c.transfer_drawn = true;
  CopyEngineWaits(c);
  const Image& source = *From<Image>(from);
  const Image& dest = *From<Image>(to);
  for (uint32_t i = 0; i < count; ++i) {
    const VkImageCopy& r = regions[i];
    DkImageView source_view, dest_view;
    dkImageViewDefaults(&source_view, &source.image);
    dkImageViewDefaults(&dest_view, &dest.image);
    source_view.mipLevelOffset = static_cast<uint8_t>(r.srcSubresource.mipLevel);
    source_view.mipLevelCount = 1;
    dest_view.mipLevelOffset = static_cast<uint8_t>(r.dstSubresource.mipLevel);
    dest_view.mipLevelCount = 1;
    // deko3d takes the source's layer from the view (it counts the source rectangle's z from 0)
    const bool source_3d = source.type == VK_IMAGE_TYPE_3D, dest_3d = dest.type == VK_IMAGE_TYPE_3D;
    const uint32_t depth = source_3d ? r.extent.depth : r.srcSubresource.layerCount;
    if (!source_3d && r.srcSubresource.baseArrayLayer) {
      source_view.layerOffset = static_cast<uint16_t>(r.srcSubresource.baseArrayLayer);
    }
    DkImageRect source_rect = {static_cast<uint32_t>(r.srcOffset.x), static_cast<uint32_t>(r.srcOffset.y), 0,
                               r.extent.width, r.extent.height, depth};
    DkImageRect dest_rect = {static_cast<uint32_t>(r.dstOffset.x), static_cast<uint32_t>(r.dstOffset.y),
                             dest_3d ? static_cast<uint32_t>(r.dstOffset.z) : r.dstSubresource.baseArrayLayer,
                             r.extent.width, r.extent.height, depth};
    c.copied = true;
    dkCmdBufCopyImage(c.cmd, &source_view, &source_rect, &dest_view, &dest_rect, 0);
    TrailStep(c.cmd, nullptr, "copy image", r.extent.width, r.extent.height);
    if (SafeOn()) {
      SafeWait(c);
    }
  }
}

VKAPI_ATTR void VKAPI_CALL CmdBlitImage(VkCommandBuffer handle, VkImage from, VkImageLayout, VkImage to, VkImageLayout, uint32_t count,
                                        const VkImageBlit* regions, VkFilter filter) {
  // The 2D engine, which converts between formats (such as RGBA to BGRA) and scales
  CommandBuffer& c = *From<CommandBuffer>(handle);
  c.transfer_drawn = true;
  const Image& source = *From<Image>(from);
  const Image& dest = *From<Image>(to);
  for (uint32_t i = 0; i < count; ++i) {
    const VkImageBlit& r = regions[i];
    DkImageView source_view, dest_view;
    dkImageViewDefaults(&source_view, &source.image);
    dkImageViewDefaults(&dest_view, &dest.image);
    source_view.mipLevelOffset = static_cast<uint8_t>(r.srcSubresource.mipLevel);
    source_view.mipLevelCount = 1;
    dest_view.mipLevelOffset = static_cast<uint8_t>(r.dstSubresource.mipLevel);
    dest_view.mipLevelCount = 1;
    auto rect = [](const VkOffset3D* o, uint32_t layer) {
      const int32_t x0 = std::min(o[0].x, o[1].x), y0 = std::min(o[0].y, o[1].y);
      return DkImageRect{static_cast<uint32_t>(x0), static_cast<uint32_t>(y0), layer,
                         static_cast<uint32_t>(std::abs(o[1].x - o[0].x)), static_cast<uint32_t>(std::abs(o[1].y - o[0].y)), 1};
    };
    DkImageRect source_rect = rect(r.srcOffsets, r.srcSubresource.baseArrayLayer);
    DkImageRect dest_rect = rect(r.dstOffsets, r.dstSubresource.baseArrayLayer);
    uint32_t flags = filter == VK_FILTER_LINEAR ? DkBlitFlag_FilterLinear : DkBlitFlag_FilterNearest;
    if ((r.srcOffsets[1].x < r.srcOffsets[0].x) != (r.dstOffsets[1].x < r.dstOffsets[0].x)) {
      flags |= DkBlitFlag_FlipX;
    }
    if ((r.srcOffsets[1].y < r.srcOffsets[0].y) != (r.dstOffsets[1].y < r.dstOffsets[0].y)) {
      flags |= DkBlitFlag_FlipY;
    }
    dkCmdBufBlitImage(c.cmd, &source_view, &source_rect, &dest_view, &dest_rect, flags, 0);
    TrailStep(c.cmd, nullptr, "blit image", dest_rect.width, dest_rect.height);
    if (SafeOn()) {
      SafeWait(c);
    }
  }
}

// --- queries ---

VKAPI_ATTR VkResult VKAPI_CALL CreateQueryPool(VkDevice, const VkQueryPoolCreateInfo* info, const VkAllocationCallbacks*, VkQueryPool* out) {
  auto pool = std::make_unique<QueryPool>();
  pool->type = info->queryType;
  if (const VkResult result = CreateMemory(info->queryCount * sizeof(Report),
                                           DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_ZeroFillInit, pool->memory)) {
    return result;
  }
  *out = To<VkQueryPool>(pool.release());
  return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL DestroyQueryPool(VkDevice, VkQueryPool handle, const VkAllocationCallbacks*) {
  if (auto* pool = From<QueryPool>(handle)) {
    DestroyMemory(pool->memory);
    delete pool;
  }
}

VKAPI_ATTR void VKAPI_CALL CmdResetQueryPool(VkCommandBuffer, VkQueryPool, uint32_t, uint32_t) {}

VKAPI_ATTR void VKAPI_CALL CmdBeginQuery(VkCommandBuffer handle, VkQueryPool, uint32_t, VkQueryControlFlags) {
  // One query at a time, so each can start from zero
  dkCmdBufResetCounter(From<CommandBuffer>(handle)->cmd, DkCounter_SamplesPassed);
}

VKAPI_ATTR void VKAPI_CALL CmdEndQuery(VkCommandBuffer handle, VkQueryPool pool, uint32_t query) {
  dkCmdBufReportCounter(From<CommandBuffer>(handle)->cmd, DkCounter_SamplesPassed,
                        From<QueryPool>(pool)->memory.gpu + query * sizeof(Report));
}

VKAPI_ATTR void VKAPI_CALL CmdWriteTimestamp(VkCommandBuffer handle, VkPipelineStageFlagBits stage, VkQueryPool pool, uint32_t query) {
  dkCmdBufReportCounter(From<CommandBuffer>(handle)->cmd,
                        stage == VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT ? DkCounter_TimestampPipelineTop : DkCounter_Timestamp,
                        From<QueryPool>(pool)->memory.gpu + query * sizeof(Report));
}

size_t ResultOffset(const QueryPool& pool) {
  return pool.type == VK_QUERY_TYPE_TIMESTAMP ? offsetof(Report, timestamp) : offsetof(Report, value);
}

VKAPI_ATTR void VKAPI_CALL CmdCopyQueryPoolResults(VkCommandBuffer handle, VkQueryPool pool_handle, uint32_t first, uint32_t count,
                                                   VkBuffer to, VkDeviceSize offset, VkDeviceSize stride, VkQueryResultFlags flags) {
  From<CommandBuffer>(handle)->transfer_drawn = true;
  CopyEngineWaits(*From<CommandBuffer>(handle));
  CommandBuffer& c = *From<CommandBuffer>(handle);
  const DkCmdBuf cmd = c.cmd;
  const QueryPool& pool = *From<QueryPool>(pool_handle);
  dkCmdBufBarrier(cmd, DkBarrier_Full, 0);
  CountEntry(c);
  c.copied = true;
  for (uint32_t i = 0; i < count; ++i) {
    dkCmdBufCopyBuffer(cmd, pool.memory.gpu + (first + i) * sizeof(Report) + ResultOffset(pool), From<Buffer>(to)->gpu + offset + i * stride,
                       flags & VK_QUERY_RESULT_64_BIT ? 8 : 4);
  }
}

VKAPI_ATTR VkResult VKAPI_CALL GetQueryPoolResults(VkDevice, VkQueryPool pool_handle, uint32_t first, uint32_t count, size_t, void* out,
                                                   VkDeviceSize stride, VkQueryResultFlags flags) {
  const QueryPool& pool = *From<QueryPool>(pool_handle);
  for (uint32_t i = 0; i < count; ++i) {
    uint64_t value;
    memcpy(&value, pool.memory.cpu + (first + i) * sizeof(Report) + ResultOffset(pool), sizeof(value));
    memcpy(static_cast<uint8_t*>(out) + i * stride, &value, flags & VK_QUERY_RESULT_64_BIT ? 8 : 4);
  }
  return VK_SUCCESS;
}

// --- the queue ---

VKAPI_ATTR VkResult VKAPI_CALL QueueSubmit(VkQueue, uint32_t count, const VkSubmitInfo* submits, VkFence fence_handle) {
  const auto began = std::chrono::steady_clock::now();
  struct Timed {
    std::chrono::steady_clock::time_point began;
    ~Timed() { g_submit_ns += static_cast<uint64_t>((std::chrono::steady_clock::now() - began).count()); }
  } timed{began};
  std::lock_guard lock(g_device.queue_mutex);
  const DkQueue queue = g_device.queue;
  bool submitted = false;
  for (uint32_t i = 0; i < count; ++i) {
    const VkSubmitInfo& s = submits[i];
    for (uint32_t j = 0; j < s.waitSemaphoreCount; ++j) {
      auto* semaphore = From<Semaphore>(s.pWaitSemaphores[j]);
      if (std::exchange(semaphore->pending, false)) {
        dkQueueWaitFence(queue, &semaphore->fence);
      }
    }
    for (uint32_t j = 0; j < s.commandBufferCount; ++j) {
      // Each list but the last is flushed on its own, so no flush has too many entries
      for (const DkCmdList list : std::exchange(From<CommandBuffer>(s.pCommandBuffers[j])->lists, {})) {
        if (std::exchange(submitted, true)) {
          dkQueueFlush(queue);
        }
        dkQueueSubmitCommands(queue, list);
      }
    }
    // The one queue keeps its order, so whatever waits for these already does
  }
  if (auto* fence = From<Fence>(fence_handle)) {
    dkQueueSignalFence(queue, &fence->fence, true);
    fence->state.store(Fence::kSubmitted, std::memory_order_release);
  }
  dkQueueFlush(queue);
  if (SafeOn()) {
    dkQueueWaitIdle(queue);  // nothing the CPU writes next can meet the GPU still at work
  }
  return dkQueueIsInErrorState(queue) ? VK_ERROR_DEVICE_LOST : VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL QueueWaitIdle(VkQueue) {
  std::lock_guard lock(g_device.queue_mutex);
  dkQueueWaitIdle(g_device.queue);
  return dkQueueIsInErrorState(g_device.queue) ? VK_ERROR_DEVICE_LOST : VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL QueueBindSparse(VkQueue, uint32_t, const VkBindSparseInfo*, VkFence) { return VK_ERROR_FEATURE_NOT_PRESENT; }

}  // namespace

const std::vector<Entry> kCommandFunctions = {
    DKVK_ENTRY(CreateCommandPool),
    DKVK_ENTRY(DestroyCommandPool),
    DKVK_ENTRY(ResetCommandPool),
    DKVK_ENTRY(AllocateCommandBuffers),
    DKVK_ENTRY(BeginCommandBuffer),
    DKVK_ENTRY(EndCommandBuffer),
    DKVK_ENTRY(CmdDraw),
    DKVK_ENTRY(CmdDrawIndexed),
    DKVK_ENTRY(CmdDispatch),
    DKVK_ENTRY(CmdBindPipeline),
    DKVK_ENTRY(CmdBindDescriptorSets),
    DKVK_ENTRY(CmdPushConstants),
    DKVK_ENTRY(CmdBindIndexBuffer),
    DKVK_ENTRY(CmdBindVertexBuffers),
    DKVK_ENTRY(CmdSetViewport),
    DKVK_ENTRY(CmdSetScissor),
    DKVK_ENTRY(CmdSetDepthBias),
    DKVK_ENTRY(CmdSetBlendConstants),
    DKVK_ENTRY(CmdSetStencilCompareMask),
    DKVK_ENTRY(CmdSetStencilWriteMask),
    DKVK_ENTRY(CmdSetStencilReference),
    DKVK_ENTRY(CmdPipelineBarrier),
    DKVK_ENTRY(CmdBeginRenderPass),
    DKVK_ENTRY(CmdEndRenderPass),
    DKVK_ENTRY(CmdBeginRendering),
    DKVK_ENTRY(CmdEndRendering),
    {"vkCmdBeginRenderingKHR", reinterpret_cast<PFN_vkVoidFunction>(CmdBeginRendering)},
    {"vkCmdEndRenderingKHR", reinterpret_cast<PFN_vkVoidFunction>(CmdEndRendering)},
    DKVK_ENTRY(CmdClearAttachments),
    DKVK_ENTRY(CmdClearColorImage),
    DKVK_ENTRY(CmdCopyBuffer),
    DKVK_ENTRY(CmdCopyBufferToImage),
    DKVK_ENTRY(CmdCopyImage),
    DKVK_ENTRY(CmdBlitImage),
    DKVK_ENTRY(CmdCopyImageToBuffer),
    DKVK_ENTRY(CreateQueryPool),
    DKVK_ENTRY(DestroyQueryPool),
    DKVK_ENTRY(GetQueryPoolResults),
    DKVK_ENTRY(CmdResetQueryPool),
    DKVK_ENTRY(CmdBeginQuery),
    DKVK_ENTRY(CmdEndQuery),
    DKVK_ENTRY(CmdWriteTimestamp),
    DKVK_ENTRY(CmdCopyQueryPoolResults),
    DKVK_ENTRY(QueueSubmit),
    DKVK_ENTRY(QueueWaitIdle),
    DKVK_ENTRY(QueueBindSparse),
};

}  // namespace dkvk
