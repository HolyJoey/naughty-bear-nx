// What the Vulkan handles point to.
#pragma once

#include "dkvk.h"
#include "shader_cache.h"

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include <deko3d.h>

#include <array>
#include <string>
#include <atomic>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace dkvk {

__attribute__((format(printf, 1, 2))) void Log(const char* format, ...);

constexpr uint32_t AlignUp(uint32_t value, uint32_t alignment) { return (value + alignment - 1) & ~(alignment - 1); }

// --- memory ---

struct Memory {
  DkMemBlock block = nullptr;
  DkGpuAddr gpu = 0;
  uint8_t* cpu = nullptr;
  bool cached = false;
};

/// Blocks of the same kind for things that are made and thrown away all the time (commands, push constants).
struct Chunk {
  DkMemBlock block = nullptr;
  DkGpuAddr gpu = 0;
  uint8_t* cpu = nullptr;
};

class ChunkPool {
 public:
  explicit ChunkPool(uint32_t size) : size(size) {}
  Chunk Take();
  void Give(std::vector<Chunk>& chunks);
  void Clear();
  const uint32_t size;

 private:
  std::mutex mutex_;
  std::vector<Chunk> free_;
};

/// Numbers for image and sampler descriptors, which deko3d reads from one big table each.
template <typename Descriptor>
class DescriptorTable {
 public:
  void Create(uint32_t count);
  void Destroy();
  uint32_t Add(const Descriptor& descriptor);
  void Remove(uint32_t id);
  DkGpuAddr gpu = 0;
  uint32_t count = 0;

 private:
  std::mutex mutex_;
  DkMemBlock block_ = nullptr;
  Descriptor* cpu_ = nullptr;
  uint32_t next_ = 0;
  std::vector<uint32_t> free_;
};

// --- resources ---

struct Buffer {
  VkDeviceSize size = 0;
  Memory* memory = nullptr;
  uint32_t offset = 0;
  DkGpuAddr gpu = 0;
};

struct BufferView {
  DkImage image;
  uint32_t id = 0;
};

struct Format {
  VkFormat vk;
  DkImageFormat dk;
  uint8_t block_size;  // pixels, both ways
  uint8_t block_bytes;
  DkImageSwizzle swizzle[4];  // where R, G, B and A are in dk
};
const Format* FindFormat(VkFormat format);
constexpr bool IsDepth(VkFormat f) { return f == VK_FORMAT_D24_UNORM_S8_UINT || f == VK_FORMAT_D32_SFLOAT_S8_UINT; }

struct Image {
  const Format* format = nullptr;
  VkExtent3D extent{};
  uint32_t mips = 1, layers = 1;
  VkImageType type = VK_IMAGE_TYPE_2D;
  VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
  VkImageUsageFlags usage = 0;
  DkImageLayout layout;
  DkImage image;
};

struct ImageView {
  Image* image = nullptr;
  DkImageView target;       // as a render target
  uint32_t sampled_id = 0;  // in the descriptor table
  uint32_t storage_id = 0;
};

struct Sampler {
  uint32_t id = 0;
};

// --- descriptors ---

struct SetLayout {
  struct Binding {
    VkDescriptorType type;
    uint32_t first = 0;    // index in DescriptorSet::descriptors
    uint32_t count = 0;
    uint32_t dynamic = 0;  // index of its dynamic offset within the set
  };
  std::vector<Binding> bindings;  // by binding number
  uint32_t descriptor_count = 0;
  uint32_t dynamic_count = 0;
};

struct Descriptor {
  DkGpuAddr address = 0;  // buffers
  uint32_t size = 0;
  uint32_t image = 0;  // images
  uint32_t sampler = 0;
};

struct DescriptorSet {
  const SetLayout* layout = nullptr;
  std::unique_ptr<Descriptor[]> descriptors;
};

struct DescriptorPool {
  std::vector<std::unique_ptr<DescriptorSet>> sets;
};

struct PipelineLayout {
  std::vector<const SetLayout*> sets;
};

// --- pipelines ---

inline constexpr uint32_t kMaxSets = 8;
inline constexpr uint32_t kMaxDynamic = 8;
inline constexpr uint32_t kMaxPushConstants = 256;
inline constexpr uint32_t kStages = 6;  // DkStage

struct ShaderModule {
  uint64_t key = 0;
  std::vector<uint32_t> code;
};

/// Where a shader's slot gets its resource from.
struct SlotSource {
  Slot kind;
  uint8_t slot;
  uint8_t set;
  uint8_t dynamic = kNone;  // index of the dynamic offset
  uint16_t index = 0;       // in the set's descriptors
  uint8_t sampler_set = kNone;
  uint16_t sampler_index = 0;
};

struct Stage {
  bool present = false;
  DkShader shader;
  uint64_t key = 0;  // the shader module's
  std::vector<SlotSource> slots;
  uint32_t sets = 0;  // a bit for each descriptor set it uses
  uint8_t push_constant_slot = kNone;
  uint32_t push_constant_size = 0;
};

struct Pipeline {
  bool compute = false;
  std::array<Stage, kStages> stages;
  uint32_t stage_mask = 0;

  DkPrimitive primitive = DkPrimitive_Triangles;
  bool restart = false;
  uint32_t patch_size = 0;
  DkRasterizerState rasterizer;
  DkMultisampleState multisample;
  uint32_t sample_mask = 0xFFFF;  // the GPU's register has a bit per sample, 16 at most; more is a method error
  DkColorState color;
  DkColorWriteState color_write;
  std::array<DkBlendState, DK_MAX_RENDER_TARGETS> blend;
  DkDepthStencilState depth_stencil;
  std::array<DkVtxAttribState, 8> attributes;
  std::array<DkVtxBufferState, 4> buffers;
  uint32_t attribute_count = 0, buffer_count = 0;

  // States that are either here or set by commands
  bool dynamic_bias = false, dynamic_blend = false, dynamic_compare = false, dynamic_write = false, dynamic_reference = false;
  float bias[3] = {};  // constant, clamp, slope
  float blend_constants[4] = {};
  uint8_t stencil_compare[2] = {}, stencil_write[2] = {}, stencil_reference[2] = {};  // front, back
};

struct RenderPass {
  std::vector<VkAttachmentDescription> attachments;
  std::vector<uint32_t> colors;
  uint32_t depth = VK_ATTACHMENT_UNUSED;
  bool waits_before = false, waits_after = false;
};

struct Framebuffer {
  std::vector<ImageView*> views;
};

// --- synchronization ---

struct Fence {
  enum State : int { kUnsignaled, kSubmitted, kSignaled };
  std::atomic<int> state{kUnsignaled};
  DkFence fence;
};

struct Semaphore {
  bool pending = false;
  DkFence fence;
};

struct QueryPool {
  VkQueryType type;
  Memory memory;
};
/// What the GPU writes for a query.
struct Report {
  uint64_t value;
  uint64_t timestamp;
};

// --- commands ---

struct CommandBuffer;

struct CommandPool {
  std::vector<std::unique_ptr<CommandBuffer>> buffers;
};

// --- screen ---

struct Surface {
  void* window = nullptr;
};

struct Swapchain {
  void* window = nullptr;
  DkSwapchain swapchain = nullptr;  // made when there's a picture to show
  uint32_t next = 0;                // until then
  VkExtent2D screen{};              // when it was made
  Memory memory;
  std::vector<std::unique_ptr<Image>> images;
};

// --- the device ---

struct Device {
  DkDevice device = nullptr;
  DkQueue queue = nullptr;
  std::mutex queue_mutex;
  DescriptorTable<DkImageDescriptor> images;
  DescriptorTable<DkSamplerDescriptor> samplers;
  Memory blank_memory;
  DkImage blank;  // what an empty descriptor shows: one black pixel
  ChunkPool command_chunks{256 << 10};
  ChunkPool data_chunks{64 << 10};
};
extern Device g_device;
extern Options g_options;

/// For Options::capture_dir: what each descriptor id stands for, and what a picture being captured uses.
void NoteTarget(Image* image);                  // drawn into
void NoteDescriptors(const DescriptorSet& set, const uint32_t* dynamic_offsets);  // read from, or stored to
void RegisterImageId(uint32_t id, Image* image);
void RegisterTexelId(uint32_t id, DkGpuAddr address, uint32_t size, VkFormat format);
void ForgetId(uint32_t id);
void ForgetImage(Image* image);

VkResult CreateMemory(uint32_t size, uint32_t flags, Memory& out);

// How long the runtime waited for fences, all told (device.cpp): when that is much of a frame, the GPU is what's slow
extern std::atomic<uint64_t> g_fence_wait_ns;
extern std::atomic<uint64_t> g_submit_ns;  // in QueueSubmit, which waits when the GPU's command ring is full

// trail.cpp: finding the step the GPU stops at
struct Pipeline;
bool TrailOn();
/// The safe mode (Options::safe_file) is on
bool SafeOn();
bool QuarterOn();
void TrailStep(DkCmdBuf cmd, const Pipeline* pipeline, const char* what, uint32_t a, uint32_t b);
void TrailReport();

// profile.cpp: where the GPU's time goes
bool ProfileOn();
void ProfileMark(DkCmdBuf cmd, const std::string& label);
void ProfilePicture();  // at each present: waits for the GPU and adds up the picture's times
void DestroyMemory(Memory& memory);
VkResult InitImage(Image& image);

template <typename T, typename Handle>
T* From(Handle handle) {
  return reinterpret_cast<T*>(handle);
}
template <typename Handle, typename T>
Handle To(T* object) {
  return reinterpret_cast<Handle>(object);
}

/// The functions of each file, by name
struct Entry {
  const char* name;
  PFN_vkVoidFunction function;
};
#define DKVK_ENTRY(name) \
  Entry { "vk" #name, reinterpret_cast<PFN_vkVoidFunction>(static_cast<PFN_vk##name>(name)) }
extern const std::vector<Entry> kDeviceFunctions, kResourceFunctions, kPipelineFunctions, kCommandFunctions, kScreenFunctions;

}  // namespace dkvk
