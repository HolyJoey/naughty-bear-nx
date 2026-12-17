// Stands in for deko3d on a PC, so the game can run over the real dkvk there. It draws nothing: it checks every call as
// strictly as the GPU would, and does the copies between buffers and the query reports when a list is submitted.
// play.sh builds it, with DKVK=1. Problems go to stderr as "deko3d:" lines, each kind a few times.
#define __DK_INTERNAL__  // its types are ours to define
#include <deko3d.h>

#include "../../dkvk/dkvk.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include <array>

namespace dk::detail {
struct Device {};
struct MemBlock {
  uint8_t* data;
  uint32_t size, flags;
};
struct CmdBuf {
  DkCmdBufMaker maker;
  uint32_t left = 0;
  std::unique_ptr<std::vector<std::function<void()>>> list = std::make_unique<std::vector<std::function<void()>>>();
  std::vector<std::unique_ptr<std::vector<std::function<void()>>>> finished;
  bool targets = false, shaders = false, compute = false, vertex = false, index = false;
  uint32_t samples = 1, stages = 0;
};
struct Queue {
  std::vector<DkFence*> signals;
  std::vector<std::function<void()>> work;
};
struct Fence {
  std::atomic<uint32_t> signalled;
};
struct Variable {};
struct Shader {
  uint32_t valid, stage;
};
struct ImageLayout {
  uint32_t type, format, flags, samples, w, h, d, mips, block, bytes;
  uint64_t size;
};
struct Image {
  ImageLayout layout;
  MemBlock* block;
  uint32_t offset, live;
};
struct ImageDescriptor {
  uint32_t words[8];
};
struct SamplerDescriptor {
  uint32_t words[8];
};
struct Swapchain {
  uint32_t count, next;
};
}  // namespace dk::detail
static_assert(sizeof(dk::detail::ImageLayout) <= 128 && sizeof(dk::detail::Image) <= 128 && sizeof(dk::detail::Shader) <= 128);

namespace {

std::mutex g_mutex;
std::map<uint64_t, uint32_t> g_blocks;  // address, size
std::map<std::string, uint64_t> g_calls;
std::atomic<uint64_t> g_draws, g_dispatches, g_presents, g_copies, g_copied, g_barriers, g_passes, g_blits;
std::atomic<uint64_t> g_pushes{0}, g_pushed{0};  // data written by the 3D engine (dkCmdBufPushData)

__attribute__((format(printf, 1, 2))) void Bad(const char* format, ...) {
  static std::mutex mutex;
  static std::map<const void*, int> seen;
  std::lock_guard lock(mutex);
  const int n = ++seen[format];
  if (n > 5) {
    return;
  }
  va_list args;
  va_start(args, format);
  fprintf(stderr, "deko3d: ");
  vfprintf(stderr, format, args);
  fprintf(stderr, n == 5 ? " (and more)\n" : "\n");
  va_end(args);
  if (getenv("DKVK_ABORT")) {
    abort();
  }
}

bool InMemory(DkGpuAddr addr, uint64_t size) {
  std::lock_guard lock(g_mutex);
  auto it = g_blocks.upper_bound(addr);
  if (it == g_blocks.begin()) {
    return false;
  }
  --it;
  return addr + size <= it->first + it->second;
}

/// Commands take room, as they do for real.
void Take(DkCmdBuf c, uint32_t words) {
  const uint32_t bytes = words * 4;
  if (c->left < bytes) {
    c->left = 0;
    if (c->maker.cbAddMem) {
      c->maker.cbAddMem(c->maker.userData, c, bytes);
    }
    if (c->left < bytes) {
      Bad("out of command memory (%u bytes)", bytes);
      return;
    }
  }
  c->left -= bytes;
}

struct Traits {
  uint32_t block, bytes;
  bool depth, render;
};
Traits TraitsOf(uint32_t f) {
  switch (f) {
    case DkImageFormat_R8_Unorm: case DkImageFormat_R8_Snorm: return {1, 1, false, true};
    case DkImageFormat_RG8_Unorm: case DkImageFormat_RG8_Snorm: case DkImageFormat_R16_Unorm: case DkImageFormat_R16_Snorm:
    case DkImageFormat_R16_Float: case DkImageFormat_BGR565_Unorm: case DkImageFormat_BGR5A1_Unorm: return {1, 2, false, true};
    case DkImageFormat_RGBA4_Unorm: return {1, 2, false, false};
    case DkImageFormat_RGBA8_Unorm: case DkImageFormat_RGBA8_Snorm: case DkImageFormat_RGBA8_Unorm_sRGB: case DkImageFormat_BGRA8_Unorm:
    case DkImageFormat_RGB10A2_Unorm: case DkImageFormat_RG16_Unorm: case DkImageFormat_RG16_Snorm: case DkImageFormat_RG16_Float:
    case DkImageFormat_RG16_Uint: case DkImageFormat_R32_Float: case DkImageFormat_R32_Uint: return {1, 4, false, true};
    case DkImageFormat_RGBA16_Unorm: case DkImageFormat_RGBA16_Snorm: case DkImageFormat_RGBA16_Float: case DkImageFormat_RGBA16_Uint:
    case DkImageFormat_RG32_Float: case DkImageFormat_RG32_Uint: return {1, 8, false, true};
    case DkImageFormat_RGBA32_Float: return {1, 16, false, true};
    case DkImageFormat_RGBA_BC1: case DkImageFormat_R_BC4_Unorm: return {4, 8, false, false};
    case DkImageFormat_RGBA_BC2: case DkImageFormat_RGBA_BC3: case DkImageFormat_RG_BC5_Unorm: return {4, 16, false, false};
    case DkImageFormat_Z24S8: return {1, 4, true, true};
    case DkImageFormat_ZF32_X24S8: return {1, 8, true, true};
    default: Bad("unknown image format %u", f); return {1, 4, false, false};
  }
}

bool IsLayered(uint32_t type) { return type == DkImageType_2DArray || type == DkImageType_2DMSArray || type == DkImageType_Cubemap || type == DkImageType_CubemapArray; }
uint32_t Dimensions(uint32_t type) {
  switch (type) {
    case DkImageType_1D: case DkImageType_1DArray: return 1;
    case DkImageType_3D: return 3;
    case DkImageType_Buffer: return 0;
    default: return 2;
  }
}

constexpr uint32_t kLive = 0x1A6E;

bool CheckView(const DkImageView* v, const char* use) {
  if (!v || !v->pImage || v->pImage->live != kLive) {
    Bad("%s: not an image", use);
    return false;
  }
  const auto& l = v->pImage->layout;
  if (!InMemory(reinterpret_cast<uint64_t>(v->pImage->block->data) + v->pImage->offset, 1)) {
    Bad("%s: the image's memory is gone", use);
  }
  const uint32_t type = v->type ? v->type : l.type, format = v->format ? v->format : l.format;
  if (Dimensions(type) != Dimensions(l.type)) Bad("%s: view type %u of image type %u", use, type, l.type);
  const Traits t = TraitsOf(format);
  if (t.bytes != l.bytes || t.block != l.block) Bad("%s: view format %u of image format %u", use, format, l.format);
  if (v->mipLevelOffset + std::max<uint32_t>(v->mipLevelCount, 1) > l.mips) Bad("%s: mips %u+%u of %u", use, v->mipLevelOffset, v->mipLevelCount, l.mips);
  if (type == DkImageType_3D) {
    if (v->layerOffset || v->layerCount) Bad("%s: layers in a 3D view", use);
  } else if (IsLayered(l.type) && v->layerOffset + std::max<uint32_t>(v->layerCount, 1) > l.d) {
    Bad("%s: layers %u+%u of %u", use, v->layerOffset, v->layerCount, l.d);
  }
  return true;
}

void CheckCopy(const DkCopyBuf* b, const DkImageView* v, const DkImageRect* r, const char* use) {
  if (!CheckView(v, use)) return;
  const auto& l = v->pImage->layout;
  const uint32_t w = std::max(1u, l.w >> v->mipLevelOffset), h = std::max(1u, l.h >> v->mipLevelOffset);
  const uint32_t d = l.type == DkImageType_3D ? std::max(1u, l.d >> v->mipLevelOffset) : l.d;
  const auto blocks = [&](uint32_t n) { return (n + l.block - 1) / l.block; };
  if (!r->width || !r->height || !r->depth) Bad("%s: empty", use);
  if (blocks(r->x + r->width) > blocks(w) || blocks(r->y + r->height) > blocks(h) || r->z + r->depth > d) {
    Bad("%s: %u,%u,%u + %ux%ux%u of %ux%ux%u (mip %u)", use, r->x, r->y, r->z, r->width, r->height, r->depth, w, h, d, v->mipLevelOffset);
  }
  if (r->x + r->width > l.w || r->y + r->height > l.h) Bad("%s: beyond the first mip, deko3d refuses this", use);
  if (r->x % l.block || r->y % l.block) Bad("%s: not at the start of a block", use);
  const uint32_t row = blocks(r->width) * l.bytes;
  if (b->rowLength < row) Bad("%s: rows of %u bytes need %u", use, b->rowLength, row);
  if (b->imageHeight < b->rowLength * blocks(r->height)) Bad("%s: layers of %u bytes need %u", use, b->imageHeight, b->rowLength * blocks(r->height));
  if (!InMemory(b->addr, uint64_t(b->imageHeight) * (r->depth - 1) + uint64_t(b->rowLength) * (blocks(r->height) - 1) + row)) {
    Bad("%s: buffer %llx isn't all there", use, static_cast<unsigned long long>(b->addr));
  }
}

struct Summary {
  Summary() {
    std::thread([] {
      for (uint64_t last = 0;;) {
        std::this_thread::sleep_for(std::chrono::seconds(10));
        const uint64_t frames = g_presents, n = std::max<uint64_t>(frames - last, 1);
        const auto each = [n](std::atomic<uint64_t>& count) { return (unsigned long long)(count.exchange(0) / n); };
        fprintf(stderr, "deko3d stand-in: %llu pictures, %.1f/s; each %llu draws, %llu dispatches, %llu targets, %llu barriers, %llu copies of %llu KB, %llu blits, %llu pushes of %llu KB\n",
                (unsigned long long)frames, double(frames - last) / 10, each(g_draws), each(g_dispatches), each(g_passes), each(g_barriers),
                each(g_copies), each(g_copied) >> 10, each(g_blits), each(g_pushes), each(g_pushed) >> 10);
        last = frames;
      }
    }).detach();
  }
};

}  // namespace

extern "C" {

// --- device, memory ---

DkDevice dkDeviceCreate(DkDeviceMaker const*) {
  static Summary summary;
  static dk::detail::Device device;
  return &device;
}
void dkDeviceDestroy(DkDevice) {}

DkMemBlock dkMemBlockCreate(DkMemBlockMaker const* m) {
  if (m->size & (DK_MEMBLOCK_ALIGNMENT - 1) || !m->size) Bad("memory block of %u bytes", m->size);
  auto* b = new dk::detail::MemBlock{static_cast<uint8_t*>(aligned_alloc(1 << 16, (size_t(m->size) + 0xFFFF) & ~size_t(0xFFFF))), m->size, m->flags};
  if (m->flags & DkMemBlockFlags_ZeroFillInit) memset(b->data, 0, m->size);
  std::lock_guard lock(g_mutex);
  g_blocks[reinterpret_cast<uint64_t>(b->data)] = m->size;
  static size_t most = 0;
  if (g_blocks.size() > most && (most = g_blocks.size()) % 100 == 0) {
    uint64_t bytes = 0;
    for (const auto& [at, size] : g_blocks) bytes += size;
    fprintf(stderr, "deko3d stand-in: %zu memory blocks, %llu MB\n", most, (unsigned long long)(bytes >> 20));
  }
  return b;
}
void dkMemBlockDestroy(DkMemBlock b) {
  {
    std::lock_guard lock(g_mutex);
    if (!g_blocks.erase(reinterpret_cast<uint64_t>(b->data))) Bad("memory block freed twice");
  }
  free(b->data);
  delete b;
}
void* dkMemBlockGetCpuAddr(DkMemBlock b) { return b->flags & DkMemBlockFlags_CpuAccessMask ? b->data : nullptr; }
DkGpuAddr dkMemBlockGetGpuAddr(DkMemBlock b) { return reinterpret_cast<uint64_t>(b->data); }
uint32_t dkMemBlockGetSize(DkMemBlock b) { return b->size; }
DkResult dkMemBlockFlushCpuCache(DkMemBlock b, uint32_t offset, uint32_t size) {
  if (uint64_t(offset) + size > b->size || offset >= b->size) Bad("flush of %u+%u in %u bytes", offset, size, b->size);
  if (!(b->flags & DkMemBlockFlags_CpuCached)) Bad("flush of memory without a CPU cache");
  return DkResult_Success;
}

DkResult dkFenceWait(DkFence* f, int64_t timeout) {
  const auto end = std::chrono::steady_clock::now() + std::chrono::nanoseconds(timeout < 0 ? int64_t(1) << 60 : timeout);
  while (!f->signalled) {
    if (std::chrono::steady_clock::now() >= end) return DkResult_Timeout;
    std::this_thread::sleep_for(std::chrono::microseconds(50));
  }
  return DkResult_Success;
}

// --- command buffers ---

DkCmdBuf dkCmdBufCreate(DkCmdBufMaker const* m) { return new dk::detail::CmdBuf{*m}; }
void dkCmdBufDestroy(DkCmdBuf c) { delete c; }
// About how many entries a flush gives the GPU's command FIFO: deko3d starts one for each piece of command memory, each
// list and each full barrier. libnx queues up to 0x800 and the kernel's ring holds as many, so a flush near that fails.
std::atomic<uint32_t> g_entries{0}, g_most_entries{0};
void AddEntry(DkCmdBuf c) { c->list->push_back([] { ++g_entries; }); }

void dkCmdBufAddMemory(DkCmdBuf c, DkMemBlock b, uint32_t offset, uint32_t size) {
  AddEntry(c);
  if ((b->flags & DkMemBlockFlags_CpuAccessMask) != DkMemBlockFlags_CpuUncached) Bad("command memory has to be uncached");
  if (offset + size > b->size) Bad("command memory beyond its block");
  c->left = size;
}
void dkCmdBufClear(DkCmdBuf c) {
  c->finished.clear();
  c->list->clear();
  c->targets = c->shaders = c->compute = c->vertex = c->index = false;
  c->stages = 0;
}
DkCmdList dkCmdBufFinishList(DkCmdBuf c) {
  AddEntry(c);
  c->finished.push_back(std::exchange(c->list, std::make_unique<std::vector<std::function<void()>>>()));
  return reinterpret_cast<DkCmdList>(c->finished.back().get());
}
void dkCmdBufReplayCmds(DkCmdBuf c, const uint32_t* words, uint32_t count) {
  Take(c, count);
  for (uint32_t i = 0; i < count;) {
    const uint32_t mode = words[i] >> 29, n = mode == 4 ? 0 : words[i] >> 16 & 0x1FFF;
    if ((mode != 1 && mode != 4) || i + n >= count) {
      Bad("replayed command %08x", words[i]);
      return;
    }
    i += n + 1;
  }
}

void dkCmdBufBarrier(DkCmdBuf c, DkBarrier mode, uint32_t flags) {
  Take(c, 4);
  ++g_barriers;
  if (mode > DkBarrier_Full || flags >> 5) Bad("barrier %d %x", mode, flags);
  if (mode == DkBarrier_Full) AddEntry(c);
}

void dkCmdBufBindShaders(DkCmdBuf c, uint32_t mask, DkShader const* const shaders[], uint32_t count) {
  Take(c, 20);
  if (mask & DkStageFlag_Compute && (mask != DkStageFlag_Compute || count != 1)) Bad("compute shaders go alone");
  uint32_t stages = 0;
  for (uint32_t i = 0; i < count; ++i) {
    if (!shaders[i] || shaders[i]->valid != kLive) {
      Bad("shader %u isn't one", i);
      continue;
    }
    if (!(mask >> shaders[i]->stage & 1)) Bad("shader of stage %u in mask %x", shaders[i]->stage, mask);
    if (stages >> shaders[i]->stage & 1) Bad("two shaders of stage %u", shaders[i]->stage);
    stages |= 1u << shaders[i]->stage;
  }
  if (mask == DkStageFlag_Compute) {
    c->compute = true;
  } else {
    c->shaders = true;
    c->stages = stages;
    if (!(stages & DkStageFlag_Vertex)) Bad("no vertex shader");
  }
}

static void CheckBuffers(const char* what, uint32_t first, DkBufExtents const* b, uint32_t count, uint32_t max, uint32_t alignment, uint32_t most) {
  if (first + count > max) Bad("%s %u+%u of %u", what, first, count, max);
  for (uint32_t i = 0; i < count; ++i) {
    if (!b[i].addr) continue;
    if (b[i].addr & (alignment - 1)) Bad("%s at %llx isn't aligned", what, (unsigned long long)b[i].addr);
    if (b[i].size > most) Bad("%s of %u bytes", what, b[i].size);
    if (!InMemory(b[i].addr, b[i].size)) Bad("%s %llx+%x isn't in memory", what, (unsigned long long)b[i].addr, b[i].size);
  }
}
void dkCmdBufBindUniformBuffers(DkCmdBuf c, DkStage, uint32_t first, DkBufExtents const b[], uint32_t count) {
  Take(c, 6 * count);
  CheckBuffers("uniform buffer", first, b, count, DK_NUM_UNIFORM_BUFS, DK_UNIFORM_BUF_ALIGNMENT, DK_UNIFORM_BUF_MAX_SIZE);
}
void dkCmdBufBindStorageBuffers(DkCmdBuf c, DkStage, uint32_t first, DkBufExtents const b[], uint32_t count) {
  Take(c, 6 * count);
  CheckBuffers("storage buffer", first, b, count, DK_NUM_STORAGE_BUFS, 4, ~0u);
}
void dkCmdBufBindTextures(DkCmdBuf c, DkStage, uint32_t first, DkResHandle const h[], uint32_t count) {
  Take(c, 2 + count);
  if (first + count > DK_NUM_TEXTURE_BINDINGS) Bad("texture %u+%u", first, count);
  for (uint32_t i = 0; i < count; ++i) {
    if ((h[i] & 0xFFFFF) >= 16384 || h[i] >> 20 >= 2048) Bad("texture handle %08x", h[i]);
  }
}
void dkCmdBufBindImages(DkCmdBuf c, DkStage, uint32_t first, DkResHandle const h[], uint32_t count) {
  Take(c, 2 + count);
  if (first + count > DK_NUM_IMAGE_BINDINGS) Bad("image %u+%u", first, count);
  for (uint32_t i = 0; i < count; ++i) {
    if (!h[i]) Bad("storage image without a view");
  }
}
void dkCmdBufBindImageDescriptorSet(DkCmdBuf c, DkGpuAddr a, uint32_t n) {
  Take(c, 4);
  if (a & 31 || !InMemory(a, n * 32)) Bad("image descriptors");
}
void dkCmdBufBindSamplerDescriptorSet(DkCmdBuf c, DkGpuAddr a, uint32_t n) {
  Take(c, 4);
  if (a & 31 || !InMemory(a, n * 32)) Bad("sampler descriptors");
}

void dkCmdBufBindRenderTargets(DkCmdBuf c, DkImageView const* const colors[], uint32_t count, DkImageView const* depth) {
  Take(c, 20 * (count + 1));
  ++g_passes;
  if (count > DK_MAX_RENDER_TARGETS) Bad("%u render targets", count);
  c->samples = 0;
  const auto check = [&](const DkImageView* v, bool is_depth) {
    if (!CheckView(v, is_depth ? "depth target" : "colour target")) return;
    const auto& l = v->pImage->layout;
    if (!(l.flags & DkImageFlags_UsageRender)) Bad("target (format %u) isn't made for it", l.format);
    if (TraitsOf(v->format ? v->format : l.format).depth != is_depth) Bad("depth and colour mixed up");
    if (c->samples && c->samples != l.samples) Bad("targets with %u and %u samples", c->samples, l.samples);
    c->samples = l.samples;
  };
  for (uint32_t i = 0; i < count; ++i) check(colors[i], false);
  if (depth) check(depth, true);
  c->targets = true;
}
void dkCmdBufBindRasterizerState(DkCmdBuf c, DkRasterizerState const*) { Take(c, 20); }
void dkCmdBufBindMultisampleState(DkCmdBuf c, DkMultisampleState const*) { Take(c, 20); }
void dkCmdBufBindColorState(DkCmdBuf c, DkColorState const*) { Take(c, 10); }
void dkCmdBufBindColorWriteState(DkCmdBuf c, DkColorWriteState const*) { Take(c, 10); }
void dkCmdBufBindDepthStencilState(DkCmdBuf c, DkDepthStencilState const* s) {
  Take(c, 20);
  if (s->depthTestEnable && (s->depthCompareOp < DkCompareOp_Never || s->depthCompareOp > DkCompareOp_Always)) Bad("depth compare %d", s->depthCompareOp);
}
void dkCmdBufBindVtxAttribState(DkCmdBuf c, DkVtxAttribState const[], uint32_t n) { Take(c, 2 + n); }
void dkCmdBufBindVtxBufferState(DkCmdBuf c, DkVtxBufferState const[], uint32_t n) { Take(c, 2 + 4 * n); }
void dkCmdBufBindVtxBuffers(DkCmdBuf c, uint32_t first, DkBufExtents const b[], uint32_t n) {
  Take(c, 6 * n);
  CheckBuffers("vertex buffer", first, b, n, DK_MAX_VERTEX_BUFFERS, 1, ~0u);
}
void dkCmdBufBindIdxBuffer(DkCmdBuf c, DkIdxFormat f, DkGpuAddr a) {
  Take(c, 6);
  if (a & ((1u << f) - 1) || !InMemory(a, 1)) Bad("index buffer %llx format %d", (unsigned long long)a, f);
  c->index = true;
}
void dkCmdBufSetViewports(DkCmdBuf c, uint32_t first, DkViewport const v[], uint32_t n) {
  Take(c, 20 * n);
  if (first + n > DK_NUM_VIEWPORTS) Bad("viewport %u+%u", first, n);
  for (uint32_t i = 0; i < n; ++i) {
    if (!(v[i].width > 0) || !(v[i].height > 0) || v[i].x < 0 || v[i].y < 0) Bad("viewport %g,%g %gx%g", v[i].x, v[i].y, v[i].width, v[i].height);
  }
  if (getenv("DKVK_LOG_VIEWPORTS")) {
    static std::set<std::array<float, 4>> seen;
    for (uint32_t i = 0; i < n; ++i)
      if (seen.insert({v[i].x, v[i].y, v[i].width, v[i].height}).second)
        fprintf(stderr, "deko3d stand-in: viewport %u: %g,%g %gx%g\n", first + i, v[i].x, v[i].y, v[i].width, v[i].height);
  }
}
void dkCmdBufSetViewportSwizzles(DkCmdBuf c, uint32_t, DkViewportSwizzle const[], uint32_t n) { Take(c, 2 * n); }
void dkCmdBufSetScissors(DkCmdBuf c, uint32_t, DkScissor const s[], uint32_t n) {
  Take(c, 4 * n);
  for (uint32_t i = 0; i < n; ++i) {
    if (s[i].x + s[i].width > 0xFFFF || s[i].y + s[i].height > 0xFFFF) Bad("scissor %u,%u %ux%u", s[i].x, s[i].y, s[i].width, s[i].height);
  }
  if (getenv("DKVK_LOG_VIEWPORTS")) {
    static std::set<std::array<uint32_t, 4>> seen;
    for (uint32_t i = 0; i < n; ++i)
      if (seen.insert({s[i].x, s[i].y, s[i].width, s[i].height}).second)
        fprintf(stderr, "deko3d stand-in: scissor %u,%u %ux%u\n", s[i].x, s[i].y, s[i].width, s[i].height);
  }
}
void dkCmdBufSetDepthBias(DkCmdBuf c, float, float, float) { Take(c, 6); }
void dkCmdBufSetSampleMask(DkCmdBuf c, uint32_t mask) {
  // The register holds 16 bits; the Switch's GPU stops at a method error for more (seen there, 0xFFFFFFFF)
  if (mask > 0xFFFF) Bad("sample mask 0x%x has more than 16 bits", mask);
  Take(c, 5);
}
void dkCmdBufSetBlendConst(DkCmdBuf c, float, float, float, float) { Take(c, 5); }
void dkCmdBufSetStencil(DkCmdBuf c, DkFace, uint8_t, uint8_t, uint8_t) { Take(c, 4); }
void dkCmdBufSetPrimitiveRestart(DkCmdBuf c, bool, uint32_t) { Take(c, 4); }
void dkCmdBufSetPatchSize(DkCmdBuf c, uint32_t n) {
  Take(c, 2);
  if (n < 1 || n > 32) Bad("patch size %u", n);
}
void dkCmdBufClearColor(DkCmdBuf c, uint32_t, uint32_t, const void*) {
  Take(c, 6);
  if (!c->targets) Bad("clear without a target");
}
void dkCmdBufClearDepthStencil(DkCmdBuf c, bool, float, uint8_t, uint8_t) {
  Take(c, 6);
  if (!c->targets) Bad("clear without a target");
}

static void CheckDraw(DkCmdBuf c, DkPrimitive p, uint32_t count, uint32_t instances) {
  Take(c, 12);
  ++g_draws;
  if (!c->targets) Bad("draw without targets");
  if (!c->shaders) Bad("draw without shaders");
  if (!count || !instances) Bad("draw of %u x %u", count, instances);
  if ((p == DkPrimitive_Patches) != !!(c->stages & DkStageFlag_TessEval)) Bad("patches and tessellation don't go together here (%d, %x)", p, c->stages);
}
void dkCmdBufDraw(DkCmdBuf c, DkPrimitive p, uint32_t count, uint32_t instances, uint32_t, uint32_t) { CheckDraw(c, p, count, instances); }
void dkCmdBufDrawIndexed(DkCmdBuf c, DkPrimitive p, uint32_t count, uint32_t instances, uint32_t, int32_t, uint32_t) {
  CheckDraw(c, p, count, instances);
  if (!c->index) Bad("indexed draw without indices");
}
void dkCmdBufDispatchCompute(DkCmdBuf c, uint32_t x, uint32_t y, uint32_t z) {
  Take(c, 40);
  ++g_dispatches;
  if (!c->compute) Bad("dispatch without a shader");
  if (!x || !y || !z) Bad("dispatch of %ux%ux%u", x, y, z);
}

void dkCmdBufPushData(DkCmdBuf c, DkGpuAddr to, const void* data, uint32_t size) {
  Take(c, 7 + size / 4);
  if (!size || size > 0x7FFC || size & 3 || to & 3 || !data || !InMemory(to, size)) {
    Bad("push data to %llx, %u bytes", (unsigned long long)to, size);
    return;
  }
  ++g_pushes;
  g_pushed += size;
  // Written when the list runs, like the 3D engine does
  auto bytes = std::make_shared<std::vector<uint8_t>>(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
  c->list->push_back([=] {
    if (InMemory(to, size)) {
      memcpy(reinterpret_cast<void*>(to), bytes->data(), size);
    } else {
      Bad("push data after its memory went");
    }
  });
}

void dkCmdBufCopyBuffer(DkCmdBuf c, DkGpuAddr from, DkGpuAddr to, uint32_t size) {
  Take(c, 12);
  if (!size || !InMemory(from, size) || !InMemory(to, size)) {
    Bad("buffer copy %llx -> %llx, %u bytes", (unsigned long long)from, (unsigned long long)to, size);
    return;
  }
  ++g_copies;
  g_copied += size;
  // DKVK_COPIES=<picture>: lists the copies into the biggest block (the guest's memory) of three pictures from there on
  static const uint64_t watched = getenv("DKVK_COPIES") ? strtoull(getenv("DKVK_COPIES"), nullptr, 10) : ~0ull;
  if (const uint64_t frame = g_presents; frame >= watched && frame < watched + 3) {
    std::lock_guard lock(g_mutex);
    auto block = --g_blocks.upper_bound(to);
    if (block->second >= 256u << 20) {
      fprintf(stderr, "copied: %llu %08llx %u\n", (unsigned long long)frame, (unsigned long long)(to - block->first), size);
    }
  }
  c->list->push_back([=] {
    if (InMemory(from, size) && InMemory(to, size)) {
      memmove(reinterpret_cast<void*>(to), reinterpret_cast<void*>(from), size);
    } else {
      Bad("buffer copy after its memory went");
    }
  });
}
void dkCmdBufCopyBufferToImage(DkCmdBuf c, DkCopyBuf const* b, DkImageView const* v, DkImageRect const* r, uint32_t) {
  Take(c, 30);
  CheckCopy(b, v, r, "copy to image");
}
void dkCmdBufCopyImageToBuffer(DkCmdBuf c, DkImageView const* v, DkImageRect const* r, DkCopyBuf const* b, uint32_t) {
  Take(c, 30);
  CheckCopy(b, v, r, "copy from image");
}
// The rectangle of an image to copy or blit, inside the view's mip
void CheckRect(const DkImageView* v, const DkImageRect* r, const char* use) {
  if (!CheckView(v, use)) return;
  const auto& l = v->pImage->layout;
  const uint32_t w = std::max(1u, l.w >> v->mipLevelOffset), h = std::max(1u, l.h >> v->mipLevelOffset);
  const uint32_t d = l.type == DkImageType_3D ? std::max(1u, l.d >> v->mipLevelOffset) : l.d;
  if (!r->width || !r->height || !r->depth) Bad("%s: empty", use);
  if (r->x + r->width > w || r->y + r->height > h || r->z + r->depth > d) {
    Bad("%s: %u,%u,%u + %ux%ux%u of %ux%ux%u (mip %u)", use, r->x, r->y, r->z, r->width, r->height, r->depth, w, h, d, v->mipLevelOffset);
  }
}
void dkCmdBufCopyImage(DkCmdBuf c, DkImageView const* sv, DkImageRect const* sr, DkImageView const* dv, DkImageRect const* dr, uint32_t) {
  Take(c, 30);
  CheckRect(sv, sr, "copy image from");
  CheckRect(dv, dr, "copy image to");
  if (sr->width != dr->width || sr->height != dr->height || sr->depth != dr->depth) Bad("copy image: sizes differ");
  if (sv->pImage->layout.bytes != dv->pImage->layout.bytes) Bad("copy image: %u and %u bytes a texel", sv->pImage->layout.bytes, dv->pImage->layout.bytes);
}
void dkCmdBufBlitImage(DkCmdBuf c, DkImageView const* sv, DkImageRect const* sr, DkImageView const* dv, DkImageRect const* dr, uint32_t, uint32_t) {
  Take(c, 40);
  ++g_blits;
  CheckRect(sv, sr, "blit image from");
  CheckRect(dv, dr, "blit image to");
  // deko3d raises BadFlags for images not made for the 2D engine
  if (!(sv->pImage->layout.flags & DkImageFlags_Usage2DEngine)) Bad("blit image from an image without DkImageFlags_Usage2DEngine");
  if (!(dv->pImage->layout.flags & DkImageFlags_Usage2DEngine)) Bad("blit image to an image without DkImageFlags_Usage2DEngine");
}
void dkCmdBufReportValue(DkCmdBuf c, uint32_t value, DkGpuAddr a) {
  Take(c, 7);
  if (a & 15 || !InMemory(a, 16)) {
    Bad("report to %llx", (unsigned long long)a);
    return;
  }
  c->list->push_back([=] {
    const uint64_t time = std::chrono::steady_clock::now().time_since_epoch().count() * 384 / 625;
    const uint64_t report[2] = {value, time};
    memcpy(reinterpret_cast<void*>(a), report, sizeof(report));
  });
}
void dkCmdBufReportCounter(DkCmdBuf c, DkCounter type, DkGpuAddr a) {
  Take(c, 6);
  if (a & 15 || !InMemory(a, 16)) {
    Bad("report to %llx", (unsigned long long)a);
    return;
  }
  c->list->push_back([=] {
    const uint64_t time = std::chrono::steady_clock::now().time_since_epoch().count() * 384 / 625;
    const uint64_t report[2] = {type == DkCounter_SamplesPassed ? 1000u : 0u, time};
    memcpy(reinterpret_cast<void*>(a), report, sizeof(report));
  });
}
void dkCmdBufResetCounter(DkCmdBuf c, DkCounter) { Take(c, 2); }

// --- queue ---

DkQueue dkQueueCreate(DkQueueMaker const* m) {
  if (m->flushThreshold > m->commandMemorySize || m->perWarpScratchMemorySize % DK_PER_WARP_SCRATCH_MEM_ALIGNMENT) Bad("queue settings");
  return new dk::detail::Queue;
}
void dkQueueDestroy(DkQueue q) { delete q; }
bool dkQueueIsInErrorState(DkQueue) { return false; }
void dkQueueWaitFence(DkQueue, DkFence* f) {
  if (!f->signalled) Bad("the queue waits for something that isn't coming");
}
void dkQueueSignalFence(DkQueue q, DkFence* f, bool) {
  f->signalled = 0;
  q->work.push_back([f] { f->signalled = 1; });
}
void dkQueueSubmitCommands(DkQueue q, DkCmdList list) {
  auto* commands = reinterpret_cast<std::vector<std::function<void()>>*>(list);
  q->work.insert(q->work.end(), commands->begin(), commands->end());
}
void dkQueueFlush(DkQueue q) {
  g_entries = 0;
  for (auto& work : std::exchange(q->work, {})) work();
  if (g_entries > g_most_entries) {
    g_most_entries = g_entries.load();
    fprintf(stderr, "deko3d stand-in: most FIFO entries in one flush so far: %u\n", g_most_entries.load());
    if (g_entries > 1024) Bad("about %u FIFO entries in one flush: the Switch refuses near 2048", g_entries.load());
  }
}
void dkQueueWaitIdle(DkQueue q) { dkQueueFlush(q); }
void dkQueuePresentImage(DkQueue q, DkSwapchain s, int slot) {
  if (slot < 0 || uint32_t(slot) >= s->count) Bad("picture %d of %u", slot, s->count);
  dkQueueFlush(q);
  ++g_presents;
  static auto next = std::chrono::steady_clock::now();
  next = std::max(next + std::chrono::microseconds(16667), std::chrono::steady_clock::now());
  std::this_thread::sleep_until(next);
}

// --- shaders and images ---

void dkShaderInitialize(DkShader* s, DkShaderMaker const* m) {
  struct Header {
    uint32_t magic, header_size, control_size, code_size, programs_offset, program_count;
  } h;
  *s = {};
  if (!(m->codeMem->flags & DkMemBlockFlags_Code)) Bad("shader outside code memory");
  if (m->codeOffset % DK_SHADER_CODE_ALIGNMENT) Bad("shader at %u", m->codeOffset);
  memcpy(&h, m->control, sizeof(h));
  if (h.magic != 0x48534B44) {
    Bad("not a shader (%08x)", h.magic);
    return;
  }
  if (m->codeOffset + h.code_size > m->codeMem->size - DK_SHADER_CODE_UNUSABLE_SIZE) Bad("shader beyond the end of code memory");
  uint32_t type;
  memcpy(&type, static_cast<const uint8_t*>(m->control) + h.programs_offset, 4);
  static constexpr uint32_t kStages[] = {DkStage_Vertex, DkStage_Fragment, DkStage_Geometry, DkStage_TessCtrl, DkStage_TessEval, DkStage_Compute};
  if (type > 5) Bad("shader of type %u", type);
  s->valid = kLive;
  s->stage = kStages[std::min(type, 5u)];
}

// deko3d's format table: everything but the 3-channel 32-bit formats can be used with the 2D engine
bool Can2DEngine(uint32_t format) { return format && (format < DkImageFormat_RGB32_Float || format > DkImageFormat_RGB32_Sint); }

void dkImageLayoutInitialize(DkImageLayout* l, DkImageLayoutMaker const* m) {
  const Traits t = TraitsOf(m->format);
  *l = {m->type, m->format, m->flags, 1u << m->msMode, std::max(m->dimensions[0], 1u), std::max(m->dimensions[1], 1u), std::max(m->dimensions[2], 1u),
        m->mipLevels, t.block, t.bytes, 0};
  const uint32_t dims = Dimensions(m->type) + IsLayered(m->type);
  for (uint32_t i = 0; i < std::max(dims, 1u); ++i) {
    if (!m->dimensions[i]) Bad("image with dimension %u = 0", i);
  }
  if ((m->type == DkImageType_2DMS || m->type == DkImageType_2DMSArray) != (m->msMode != DkMsMode_1x)) Bad("image type %d with %u samples", m->type, 1u << m->msMode);
  if (m->flags & DkImageFlags_UsageRender && !t.render) Bad("format %d can't be drawn to", m->format);
  if (m->flags & DkImageFlags_Usage2DEngine && (m->type == DkImageType_3D || !Can2DEngine(m->format)))
    Bad("image of type %d, format %d, can't be used with the 2D engine", m->type, m->format);
  if (!m->mipLevels || m->mipLevels > 15) Bad("image with %u mips", m->mipLevels);
  if (m->type == DkImageType_Buffer) {
    l->size = uint64_t(l->w) * t.bytes;
    return;
  }
  for (uint32_t i = 0; i < m->mipLevels; ++i) {
    const uint64_t w = std::max(1u, l->w >> i), h = std::max(1u, l->h >> i), d = m->type == DkImageType_3D ? std::max(1u, l->d >> i) : l->d;
    l->size += ((w + t.block - 1) / t.block * t.bytes + 63 & ~63ull) * ((h + t.block - 1) / t.block + 7 & ~7ull) * d * l->samples;
  }
}
uint64_t dkImageLayoutGetSize(DkImageLayout const* l) { return l->size; }
uint32_t dkImageLayoutGetAlignment(DkImageLayout const*) { return 0x200; }
void dkImageInitialize(DkImage* i, DkImageLayout const* l, DkMemBlock b, uint32_t offset) {
  *i = {*l, b, offset, kLive};
  if (l->type != DkImageType_Buffer) {
    if (offset % 0x200) Bad("image at offset %u", offset);
    if (!(b->flags & DkMemBlockFlags_Image)) Bad("image outside image memory");
  }
  if (offset + l->size > b->size) Bad("image of %llu bytes at %u of %u", (unsigned long long)l->size, offset, b->size);
}
void dkImageDescriptorInitialize(DkImageDescriptor* d, DkImageView const* v, bool storage, bool) {
  *d = {};
  if (CheckView(v, "view") && storage && !(v->pImage->layout.flags & DkImageFlags_UsageLoadStore)) Bad("image isn't made to be written by shaders");
}
void dkSamplerDescriptorInitialize(DkSamplerDescriptor* d, DkSampler const*) { *d = {}; }
void dkMultisampleStateSetLocations(DkMultisampleState*, DkSampleLocation const*, uint32_t) {}

// --- screen ---

DkSwapchain dkSwapchainCreate(DkSwapchainMaker const* m) {
  for (uint32_t i = 0; i < m->numImages; ++i) {
    if (!(m->pImages[i]->layout.flags & DkImageFlags_UsagePresent)) Bad("swapchain image isn't made for it");
  }
  return new dk::detail::Swapchain{m->numImages, 0};
}
void dkSwapchainDestroy(DkSwapchain s) { delete s; }
void dkSwapchainAcquireImage(DkSwapchain s, int* slot, DkFence* f) {
  *slot = static_cast<int>(s->next++ % s->count);
  f->signalled = 1;
}
void dkSwapchainSetSwapInterval(DkSwapchain, uint32_t) {}

}  // extern "C"

// --- what makes dkvk a Vulkan library ---


__attribute__((constructor)) static void SetUp() {
  const auto get = [](const char* name) { const char* value = getenv(name); return std::string(value ? value : ""); };
  dkvk::Options options{get("DKVK_SHADERS"), get("DKVK_NEW_SHADERS")};
  options.capture_dir = get("DKVK_CAPTURE");
  options.trail_file = get("DKVK_TRAIL");
  options.profile_file = get("DKVK_PROFILE");
  options.safe_file = get("DKVK_SAFE");
  dkvk::Setup(options);
}

extern "C" __attribute__((visibility("default"))) void* vkGetInstanceProcAddr(void*, const char* name) { return dkvkGetSymbol(name); }
extern "C" __attribute__((visibility("default"))) void vkDestroyInstance(void*, const void*) {}
