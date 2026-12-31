#pragma once

#include "render.h"
#include "early_depth.h"
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <thread>
#include <cstdio>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>

namespace dao::gfx::game {

inline void check(VkResult result, const char *name)
{
    if (result != VK_SUCCESS)
        throw std::runtime_error(std::string(name) + " failed (" + std::to_string(result) + ")");
}

inline void require(bool ok, const char *what)
{
    if (!ok) throw std::runtime_error(what);
}

using Size = VkDeviceSize;
inline Size alignTo(Size n, Size alignment) { return (n + alignment - 1) & ~(alignment - 1); }

struct Page {
    std::shared_ptr<VulkanFrames> frames;
    VkDeviceMemory memory{};
    VkBuffer buffer{};
    std::uint8_t *mapped = nullptr;
    Size capacity = 0;
    std::uint32_t memoryTypes = 0;
    std::map<Size, Size> free;
    std::mutex guard;
    ~Page();
    bool reserve(Size size, Size alignment, Size &offset);
    void release(Size offset, Size size);
};

struct Region {
    std::shared_ptr<Page> page;
    Size offset = 0, size = 0;
    std::uint64_t recording = 0;
    ~Region() { if (page) page->release(offset, size); }
};

struct ResidentImage {
    VkImage image{};
    std::shared_ptr<Region> storage;
    std::map<std::uint32_t, VkImageView> views;
    std::vector<VkImageLayout> layouts;
    std::uint64_t recording = 0;
    bool sampled = false;
    VkImageView sampledViews[2]{};
    ~ResidentImage();
};

struct Slice {
    VkBuffer buffer{};
    Size offset = 0;
    std::uint8_t *mapped = nullptr;
};

struct Scratch {
    std::vector<std::shared_ptr<Page>> uploads;
    std::vector<std::shared_ptr<void>> active;
    std::vector<VkDescriptorPool> pools;
    std::vector<VkDescriptorSet> sets;
    std::size_t upload = 0, nextSet = 0;
    Size used = 0;
    struct Uniform {
        std::uint64_t revision = 0;
        Size bytes = 0;
        Slice slice;
    };
    std::array<Uniform, textureBinding> uniforms{};
    void reset();
};

struct TargetSet {
    bool srgb = false;
    std::array<View, 4> colors{};
    View depth{};
    unsigned count = 0;
    VkExtent2D extent{};
    bool operator==(const TargetSet &other) const {
        return srgb == other.srgb && colors == other.colors && depth == other.depth && count == other.count;
    }
};

struct Pipeline {
    // Null until built. A background build publishes it here.
    std::atomic<VkPipeline> handle{};
    bool requested = false;
    std::array<std::uint8_t, 16> streams{};
    unsigned bindingCount = 0;
};

// Builds pipelines off the render thread, so that the driver's compiler never
// holds up a frame. Draws waiting for their pipeline are left out until then.
class Compiler {
    std::mutex mutex;
    std::condition_variable ready;
    std::deque<std::function<void()>> jobs;
    std::vector<std::thread> workers;
    bool stopping = false;

  public:
    void post(std::function<void()> job) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            jobs.push_back(std::move(job));
            if (workers.empty()) {
                const unsigned count = std::max(2u, std::thread::hardware_concurrency() / 4);
                for (unsigned i = 0; i < count; ++i) workers.emplace_back([this] { run(); });
            }
        }
        ready.notify_one();
    }
    // Waits for builds in progress and drops those not started.
    void stop() {
        {
            std::lock_guard<std::mutex> lock(mutex);
            stopping = true;
            jobs.clear();
        }
        ready.notify_all();
        for (auto &worker : workers) worker.join();
        workers.clear();
    }
    ~Compiler() { stop(); }

  private:
    void run() {
        for (;;) {
            std::function<void()> job;
            {
                std::unique_lock<std::mutex> lock(mutex);
                ready.wait(lock, [this] { return stopping || !jobs.empty(); });
                if (stopping) return;
                job = std::move(jobs.front());
                jobs.pop_front();
            }
            job();
        }
    }
};

struct FrameStats {
    std::uint64_t draws = 0, triangles = 0, skinned = 0, instanced = 0, screen = 0;
    std::uint64_t uploaded = 0, passes = 0, skipped = 0;
};

struct Campaign::Impl {
    std::shared_ptr<VulkanFrames> frames;
    VkDevice device;
    VkPhysicalDevice physical;
    VkPhysicalDeviceLimits limits;
    VkPhysicalDeviceFeatures features;
    VkFormat depthStencil = VK_FORMAT_D24_UNORM_S8_UINT;
    std::array<Scratch, 2> scratch{};
    Scratch *slot = nullptr;
    std::uint64_t recording = 0;
    VkCommandBuffer cmd{};
    bool rendering = false;
    TargetSet current{};
    std::vector<std::weak_ptr<Page>> imagePages, meshPages;
    std::array<std::unique_ptr<Texture>, 4> nullImages;
    VkDescriptorSetLayout descriptors{};
    VkPipelineLayout layout{};
    PFN_vkCmdPushDescriptorSetKHR push = nullptr;
    VkPipelineCache cache{};
    VkPipeline bound{};
    // All campaign graphics pipelines share one layout. These bindings
    // survive render-pass changes, but never a new command buffer.
    std::array<VkDescriptorImageInfo, textureSlots> pushedImages{};
    VkBuffer indexBuffer{};
    Size indexBase = 0;
    VkIndexType indexType{};
    VkViewport viewport{};
    VkRect2D scissor{};
    DWORD stencilReference = 0, blendFactor = 0;
    struct SamplerBinding {
        Sampling state{};
        unsigned lod = 0;
        bool shadow = false;
        VkSampler handle{};
    };
    std::array<SamplerBinding, textureSlots> lastSamplers{};
    using Key = std::vector<std::uint32_t>;
    std::map<Key, Pipeline> pipelines;
    // Declared after the pipelines it writes to, so it stops first.
    Compiler compiler;
    // The map owns all pipelines. This bounded index avoids resolving
    // vertex semantics again for common shader and declaration pairs.
    struct PipelineEntry {
        Key state;
        State::Elements elements;
        std::array<unsigned, 16> strides;
        unsigned instanced;
        const Pipeline *pipeline = nullptr;
    };
    std::array<PipelineEntry, 512> recent{};
    Key pipelineKey;
    std::map<Key, VkShaderModule> modules;
    std::map<Key, VkSampler> samplers;
    std::uint64_t frame = 0;
    FrameStats stats{}, totals{};
    bool trace = false;

    Impl(unsigned width, unsigned height, SDL_Window *window, bool vsync);
    ~Impl();
    void start();
    void endPass();
    void beginPass(const TargetSet &targets);
    void flush();
    void finish(View view);
    void createLayouts();
    void releasePipelines();
    std::shared_ptr<Page> bufferPage(Size size, bool stream);
    std::shared_ptr<Region> reserve(std::vector<std::weak_ptr<Page>> &pages,
                                    VkMemoryRequirements needs, bool mesh);
    Slice transient(Size bytes, Size align = 16, const void *source = nullptr);
    Slice mesh(MeshBuffer &buffer, Size start, Size bytes);
    ResidentImage &image(Texture &texture);
    VkImageView imageView(View which, bool attachment, bool srgb);
    void barrier(View view, VkImageLayout to);
    void upload(Texture &texture);
    void mipmaps(Texture &texture);
    void readback(View view);
    void blit(View source, const RECT *src, View dest, const RECT *dst, bool linear);
    void clear(const State &state, DWORD flags, DWORD color, float depth, DWORD stencil,
               unsigned count, const D3DRECT *rectangles);
    VkDescriptorSet allocateSet();
    VkSampler sampler(unsigned slot, const Sampling &state, unsigned lod, bool shadow);
    VkShaderModule shader(const Program &program, const Program *fragment, ShaderOptions options,
                          DepthTests tests = DepthTests::automatic);
    const Pipeline &pipeline(const State &state, const Program &vertex, const Batch &batch,
                             const TargetSet &targets,
                             std::uint32_t shadows, const std::array<unsigned, 16> &strides);
    void draw(const State &state, const Batch &batch);
    TargetSet targets(const State &state, bool srgb = false);
    Texture &fallback(Dimension kind);
};

} // namespace dao::gfx::game
