#include "renderer.h"
#include "vulkan_frames.h"

#include <vulkan/vulkan.h>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <vulkan/vulkan_win32.h>
#endif
#ifdef DAO_SDL
#include <SDL.h>
#include <SDL_vulkan.h>
#endif
#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <chrono>
#include <deque>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

#include "scene_vert.h"
#include "scene_frag.h"

namespace dao::gfx {
namespace {

void check(VkResult result, const char *operation) {
    if (result != VK_SUCCESS)
        throw std::runtime_error(std::string(operation) + " failed (" + std::to_string(result) + ")");
}

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

constexpr VkFormat colorFormat = VK_FORMAT_R8G8B8A8_UNORM;
constexpr VkFormat depthFormat = VK_FORMAT_D32_SFLOAT;
constexpr VkImageSubresourceRange colorRange{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
constexpr VkImageSubresourceLayers colorLayers{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};

using Clock = std::chrono::steady_clock;
double since(Clock::time_point t) {
    return std::chrono::duration<double, std::milli>(Clock::now()-t).count();
}

struct Buffer {
    VkDeviceSize size{};
    void *mapped{};
    VkBuffer handle{};
    VkDeviceMemory memory{};
};
struct Surface {
    VkDeviceSize size{};
    VkImage image{};
    VkDeviceMemory memory{};
    VkImageView view{};
};

void transition(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to,
                VkPipelineStageFlags before, VkPipelineStageFlags after,
                VkAccessFlags src, VkAccessFlags dest, std::uint32_t levels = 1) {
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.oldLayout = from;
    barrier.newLayout = to;
    barrier.srcAccessMask = src;
    barrier.dstAccessMask = dest;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = colorRange;
    barrier.subresourceRange.levelCount = levels;
    vkCmdPipelineBarrier(cmd, before, after, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

std::size_t bytes(std::uint32_t width, std::uint32_t height) {
    require(width && height && width <= 16384 && height <= 16384, "Invalid image dimensions");
    return std::size_t(width) * height * 4;
}

VkFormat formatOf(Format format) {
    switch (format) {
    case Format::rgba8: return colorFormat;
    case Format::bc1: return VK_FORMAT_BC1_RGBA_UNORM_BLOCK;
    case Format::bc2: return VK_FORMAT_BC2_UNORM_BLOCK;
    case Format::bc3: return VK_FORMAT_BC3_UNORM_BLOCK;
    }
    throw std::runtime_error("Unsupported texture format");
}

size_t levelSize(Format format, unsigned width, unsigned height) {
    if (format == Format::rgba8) return bytes(width, height);
    return size_t((width + 3) / 4) * ((height + 3) / 4) * (format == Format::bc1 ? 8 : 16);
}

size_t aligned(size_t n) { return (n + 15) & ~size_t(15); }

struct Work {
    VkCommandBuffer cmd{};
    VkFence fence{};
    bool pending = false;
};

struct Upload {
    Work work;
    Buffer staging;
};

struct Slot {
    Work work;
    VkSemaphore acquired{};
    VkQueryPool times{};
    VkFramebuffer framebuffer{};
    Surface color, depth;
    Buffer pixels, instances;
    Timing sample;
};

bool compatible(const Draw &a, const Draw &b) {
    return a.first == b.first && a.count == b.count && a.texture == b.texture &&
           a.cull == b.cull && a.alphaBlend == b.alphaBlend && a.maps == b.maps;
}

constexpr size_t windings = 3;
size_t pipelineIndex(Cull mode, bool alpha) {
    return static_cast<size_t>(mode) + (alpha ? windings : 0);
}

} // namespace

struct Renderer::Impl {
    VkInstance instance{};
    VkSurfaceKHR surface{};
    VkPhysicalDevice physical{};
    VkPhysicalDeviceProperties properties{};
    VkPhysicalDeviceMemoryProperties memory{};
    VkPhysicalDeviceFeatures enabled{};
    PFN_vkCmdPushDescriptorSetKHR push = nullptr;
    bool programmable = false;
    std::uint32_t family{};
    VkDevice device{};
    VkQueue queue{};
    VkCommandPool pool{};
    std::array<Slot, 2> slots{};
    std::array<Upload, 2> transfers{};
    unsigned current = 0, transfer = 0, timeBits = 0;
    std::uint64_t serial = 0;
    bool bc = false;
#ifdef _WIN32
    bool surfaceCapabilities2 = false, exclusiveControl = false;
#endif
    Usage usage{};
    std::deque<Timing> completed;
    VkRenderPass pass{};
    VkDescriptorSetLayout sets{};
    VkPipelineLayout layout{};
    std::array<VkPipeline, 2 * windings> pipelines{};
    VkSampler sampler{};
    VkExtent2D extent{};
    Buffer vertex{}, index{};
    std::size_t indexCount{};
    VkDescriptorPool descriptors{};
    std::vector<Surface> images;
    std::vector<VkDescriptorSet> textures;
    VkSwapchainKHR chain{};
    bool vsync = true;
    VkExtent2D presentSize{};
    std::vector<VkImage> windows;
    // A submit fence cannot prove that presentation has consumed a signal.
    // Reuse the render-finished semaphore only after reacquiring its image.
    std::vector<VkSemaphore> ready;

    ~Impl() {
        if (device) {
            vkDeviceWaitIdle(device);
            freeScene();
            freeTargets();
            vkDestroySampler(device, sampler, nullptr);
            for (auto &slot : slots) {
                release(slot.instances);
                vkDestroyQueryPool(device, slot.times, nullptr);
                vkDestroyFence(device, slot.work.fence, nullptr);
            }
            for (auto &up : transfers) {
                release(up.staging);
                vkDestroyFence(device, up.work.fence, nullptr);
            }
            for (auto pipeline : pipelines)
                vkDestroyPipeline(device, pipeline, nullptr);
            vkDestroyPipelineLayout(device, layout, nullptr);
            vkDestroyDescriptorSetLayout(device, sets, nullptr);
            vkDestroyRenderPass(device, pass, nullptr);
            vkDestroyCommandPool(device, pool, nullptr);
            vkDestroyDevice(device, nullptr);
        }
        if (surface)
            vkDestroySurfaceKHR(instance, surface, nullptr);
        if (instance)
            vkDestroyInstance(instance, nullptr);
    }

    void init(SDL_Window *window, bool game = false) {
        programmable = game;
        std::vector<const char *> extensions;
#ifdef DAO_SDL
        if (window) {
            unsigned count = 0;
            if (!SDL_Vulkan_GetInstanceExtensions(window, &count, nullptr))
                throw std::runtime_error(SDL_GetError());
            extensions.resize(count);
            if (!SDL_Vulkan_GetInstanceExtensions(window, &count, extensions.data()))
                throw std::runtime_error(SDL_GetError());
#ifdef _WIN32
            // Needed to ask the driver not to take exclusive fullscreen.
            std::uint32_t total = 0;
            vkEnumerateInstanceExtensionProperties(nullptr, &total, nullptr);
            std::vector<VkExtensionProperties> offered(total);
            vkEnumerateInstanceExtensionProperties(nullptr, &total, offered.data());
            for (const auto &extension : offered)
                if (!std::strcmp(extension.extensionName, VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME)) {
                    extensions.push_back(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
                    surfaceCapabilities2 = true;
                }
#endif
        }
#else
        require(!window, "This build only supports headless rendering");
#endif
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = "Modern DAO";
        app.apiVersion = game ? VK_API_VERSION_1_3 : VK_API_VERSION_1_1;
        VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        info.pApplicationInfo = &app;
        info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
        info.ppEnabledExtensionNames = extensions.data();
        check(vkCreateInstance(&info, nullptr, &instance), "vkCreateInstance");
#ifdef DAO_SDL
        if (window && !SDL_Vulkan_CreateSurface(window, instance, &surface))
            throw std::runtime_error(SDL_GetError());
#endif
        chooseDevice();
        float priority = 1.0f;
        VkDeviceQueueCreateInfo queueInfo{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        queueInfo.queueFamilyIndex = family;
        queueInfo.queueCount = 1;
        queueInfo.pQueuePriorities = &priority;
        const char *deviceExtensions[3]{};
        unsigned extensionCount = 0;
        if (window) deviceExtensions[extensionCount++] = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
        bool pushSupported = false;
        const char *option = std::getenv("DAO_VK_PUSH_DESCRIPTORS");
        if (game && (!option || std::strcmp(option, "0"))) {
            std::uint32_t count = 0;
            if (vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, nullptr) == VK_SUCCESS) {
                std::vector<VkExtensionProperties> extensions(count);
                if (vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, extensions.data()) == VK_SUCCESS)
                    for (const auto &extension : extensions)
                        if (!std::strcmp(extension.extensionName, VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME))
                            pushSupported = true;
            }
        }
        if (pushSupported) deviceExtensions[extensionCount++] = VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME;
#ifdef _WIN32
        if (window && surfaceCapabilities2) {
            std::uint32_t count = 0;
            vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, nullptr);
            std::vector<VkExtensionProperties> offered(count);
            vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, offered.data());
            for (const auto &extension : offered)
                if (!std::strcmp(extension.extensionName, VK_EXT_FULL_SCREEN_EXCLUSIVE_EXTENSION_NAME)) {
                    deviceExtensions[extensionCount++] = VK_EXT_FULL_SCREEN_EXCLUSIVE_EXTENSION_NAME;
                    exclusiveControl = true;
                }
        }
#endif
        VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        di.queueCreateInfoCount = 1;
        di.pQueueCreateInfos = &queueInfo;
        di.enabledExtensionCount = extensionCount;
        di.ppEnabledExtensionNames = deviceExtensions;
        VkPhysicalDeviceFeatures avail{};
        vkGetPhysicalDeviceFeatures(physical, &avail);
        bc = avail.textureCompressionBC;
        for (auto format : {Format::bc1, Format::bc2, Format::bc3}) {
            VkFormatProperties props{};
            vkGetPhysicalDeviceFormatProperties(physical, formatOf(format), &props);
            constexpr auto required = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
                VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
            bc &= (props.optimalTilingFeatures & required) == required;
        }
        enabled.textureCompressionBC = bc;
        VkPhysicalDeviceDynamicRenderingFeatures dynamic{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES};
        if (game) {
            enabled.independentBlend = VK_TRUE;
            enabled.robustBufferAccess = avail.robustBufferAccess;
            enabled.samplerAnisotropy = avail.samplerAnisotropy;
            enabled.fillModeNonSolid = avail.fillModeNonSolid;
            enabled.depthClamp = avail.depthClamp;
            enabled.shaderClipDistance = avail.shaderClipDistance;
            enabled.shaderCullDistance = avail.shaderCullDistance;
            enabled.imageCubeArray = avail.imageCubeArray;
            dynamic.dynamicRendering = VK_TRUE;
            di.pNext = &dynamic;
            timeBits = 0;
        }
        di.pEnabledFeatures = &enabled;
        check(vkCreateDevice(physical, &di, nullptr, &device), "vkCreateDevice");
        if (pushSupported)
            push = reinterpret_cast<PFN_vkCmdPushDescriptorSetKHR>(vkGetDeviceProcAddr(device, "vkCmdPushDescriptorSetKHR"));
        vkGetDeviceQueue(device, family, 0, &queue);
        VkCommandPoolCreateInfo cp{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        cp.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        cp.queueFamilyIndex = family;
        check(vkCreateCommandPool(device, &cp, nullptr, &pool), "vkCreateCommandPool");
        VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ca.commandPool = pool;
        ca.commandBufferCount = 1;
        ca.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        auto allocateWork = [&](Work &work) {
            check(vkAllocateCommandBuffers(device, &ca, &work.cmd), "vkAllocateCommandBuffers");
            VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
            check(vkCreateFence(device, &fence, nullptr, &work.fence), "vkCreateFence");
        };
        for (auto &slot : slots) {
            allocateWork(slot.work);
            if (timeBits) {
                VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
                qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
                qi.queryCount = 2;
                check(vkCreateQueryPool(device, &qi, nullptr, &slot.times), "vkCreateQueryPool");
            }
        }
        for (auto &up : transfers) allocateWork(up.work);
        if (game) return;
        const auto before = Clock::now();
        makePipeline();
        usage.pipelineMs = since(before);
    }

    void chooseDevice() {
        std::uint32_t count = 0;
        check(vkEnumeratePhysicalDevices(instance, &count, nullptr), "Enumerate adapters");
        std::vector<VkPhysicalDevice> devices(count);
        check(vkEnumeratePhysicalDevices(instance, &count, devices.data()), "Enumerate adapters");
        int best = -1;
        for (auto gpu : devices) {
            VkPhysicalDeviceProperties props;
            vkGetPhysicalDeviceProperties(gpu, &props);
            if (props.apiVersion < VK_API_VERSION_1_1)
                continue;
            if (programmable) {
                if (props.apiVersion < VK_API_VERSION_1_3) continue;
                VkPhysicalDeviceDynamicRenderingFeatures dynamic{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES};
                VkPhysicalDeviceFeatures2 supported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
                supported.pNext = &dynamic;
                vkGetPhysicalDeviceFeatures2(gpu, &supported);
                if (!dynamic.dynamicRendering || !supported.features.independentBlend ||
                    !supported.features.textureCompressionBC) continue;
            }
            VkFormatProperties colorProps{}, depthProps{};
            vkGetPhysicalDeviceFormatProperties(gpu, colorFormat, &colorProps);
            vkGetPhysicalDeviceFormatProperties(gpu, depthFormat, &depthProps);
            const VkFormatFeatureFlags needed = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT |
                VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT |
                (surface ? VK_FORMAT_FEATURE_BLIT_SRC_BIT : 0);
            if ((colorProps.optimalTilingFeatures & needed) != needed ||
                !(depthProps.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT))
                continue;
            std::uint32_t n = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(gpu, &n, nullptr);
            std::vector<VkQueueFamilyProperties> families(n);
            vkGetPhysicalDeviceQueueFamilyProperties(gpu, &n, families.data());
            for (std::uint32_t i = 0; i < n; ++i) {
                if (!(families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT))
                    continue;
                if (surface) {
                    VkBool32 supported = 0;
                    check(vkGetPhysicalDeviceSurfaceSupportKHR(gpu, i, surface, &supported), "Surface support");
                    if (!supported)
                        continue;
                }
                int score = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3 :
                            props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2 :
                            props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU ? 0 : 1;
                if (score > best) {
                    best = score;
                    physical = gpu;
                    family = i;
                    properties = props;
                    timeBits = families[i].timestampValidBits;
                }
            }
        }
        require(physical, programmable ? "The campaign needs Vulkan 1.3, dynamic rendering, independent blend and BC textures"
                                       : "No compatible Vulkan 1.1 graphics device");
        vkGetPhysicalDeviceMemoryProperties(physical, &memory);
    }

    VkDeviceMemory allocate(VkMemoryRequirements needs, VkMemoryPropertyFlags flags) const {
        for (std::uint32_t i = 0; i < memory.memoryTypeCount; ++i) {
            if ((needs.memoryTypeBits & (1u << i)) &&
                (memory.memoryTypes[i].propertyFlags & flags) == flags) {
                VkMemoryAllocateInfo info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
                info.allocationSize = needs.size;
                info.memoryTypeIndex = i;
                VkDeviceMemory result{};
                check(vkAllocateMemory(device, &info, nullptr, &result), "vkAllocateMemory");
                return result;
            }
        }
        throw std::runtime_error("No suitable Vulkan memory type");
    }

    void makeBuffer(Buffer &b, VkDeviceSize size, VkBufferUsageFlags usage, bool local = false) {
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = size;
        info.usage = usage;
        check(vkCreateBuffer(device, &info, nullptr, &b.handle), "vkCreateBuffer");
        VkMemoryRequirements needs;
        vkGetBufferMemoryRequirements(device, b.handle, &needs);
        b.size = size;
        b.memory = allocate(needs, local ? VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT :
                            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        check(vkBindBufferMemory(device, b.handle, b.memory, 0), "vkBindBufferMemory");
        if (!local)
            check(vkMapMemory(device, b.memory, 0, size, 0, &b.mapped), "vkMapMemory");
    }

    void makeImage(Surface &s, VkExtent2D size, VkFormat format, VkImageUsageFlags usage,
                   unsigned levels = 1, bool opaque = false) {
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = format;
        info.extent = {size.width, size.height, 1};
        info.mipLevels = levels;
        info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = usage;
        check(vkCreateImage(device, &info, nullptr, &s.image), "vkCreateImage");
        VkMemoryRequirements needs;
        vkGetImageMemoryRequirements(device, s.image, &needs);
        s.size = needs.size;
        s.memory = allocate(needs, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        check(vkBindImageMemory(device, s.image, s.memory, 0), "vkBindImageMemory");
        VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        v.image = s.image;
        v.viewType = VK_IMAGE_VIEW_TYPE_2D;
        v.format = format;
        v.subresourceRange = colorRange;
        v.subresourceRange.levelCount = levels;
        if (opaque) v.components.a = VK_COMPONENT_SWIZZLE_ONE;
        if (format == depthFormat)
            v.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        check(vkCreateImageView(device, &v, nullptr, &s.view), "vkCreateImageView");
    }

    void release(Buffer &b) {
        if (b.mapped) vkUnmapMemory(device, b.memory);
        vkDestroyBuffer(device, b.handle, nullptr);
        vkFreeMemory(device, b.memory, nullptr);
        b = {};
    }
    void release(Surface &s) {
        vkDestroyImageView(device, s.view, nullptr);
        vkDestroyImage(device, s.image, nullptr);
        vkFreeMemory(device, s.memory, nullptr);
        s = {};
    }

    void freeScene() {
        vkDestroyDescriptorPool(device, descriptors, nullptr);
        descriptors = {};
        textures.clear();
        for (auto &s : images)
            release(s);
        images.clear();
        release(vertex);
        release(index);
        indexCount = 0;
    }

    void freeTargets() {
        for (auto &slot : slots) {
            vkDestroyFramebuffer(device, slot.framebuffer, nullptr);
            slot.framebuffer = {};
            release(slot.color);
            release(slot.depth);
            release(slot.pixels);
            if (surface) {
                vkDestroySemaphore(device, slot.acquired, nullptr);
                slot.acquired = {};
            }
        }
        if (surface) {
            for (auto semaphore : ready) vkDestroySemaphore(device, semaphore, nullptr);
            ready.clear();
            vkDestroySwapchainKHR(device, chain, nullptr);
            chain = {};
            windows.clear();
        }
    }

    bool wait(Work &work, bool block) {
        if (!work.pending) return false;
        if (!block && vkGetFenceStatus(device, work.fence) == VK_NOT_READY) return false;
        check(vkWaitForFences(device, 1, &work.fence, VK_TRUE, UINT64_MAX), "Wait for submission");
        work.pending = false;
        return true;
    }

    void collect(Slot &slot, bool block) {
        if (!wait(slot.work, block) || programmable) return;
        if (slot.times) {
            std::uint64_t ticks[2]{};
            check(vkGetQueryPoolResults(device, slot.times, 0, 2, sizeof(ticks), ticks, sizeof(ticks[0]),
                                        VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT), "Frame time");
            const auto mask = UINT64_MAX >> (64 - timeBits);
            slot.sample.gpuMs = double((ticks[1]-ticks[0]) & mask) * properties.limits.timestampPeriod / 1e6;
        }
        if (completed.size() >= 512) completed.pop_front();
        completed.push_back(slot.sample);
    }

    void drain() {
        for (auto &slot : slots) collect(slot, true);
        for (auto &up : transfers) wait(up.work, true);
    }

    static void begin(VkCommandBuffer cmd) {
        check(vkResetCommandBuffer(cmd, 0), "vkResetCommandBuffer");
        VkCommandBufferBeginInfo start{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        start.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check(vkBeginCommandBuffer(cmd, &start), "vkBeginCommandBuffer");
    }

    void submit(Work &work, VkSemaphore acquire = {}, VkSemaphore signal = {}) {
        check(vkEndCommandBuffer(work.cmd), "vkEndCommandBuffer");
        VkSubmitInfo sub{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        sub.commandBufferCount = 1;
        sub.pCommandBuffers = &work.cmd;
        VkPipelineStageFlags stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        if (acquire) {
            sub.waitSemaphoreCount = sub.signalSemaphoreCount = 1;
            sub.pWaitSemaphores = &acquire;
            sub.pWaitDstStageMask = &stage;
            sub.pSignalSemaphores = &signal;
        }
        // Reset only at submission. An OUT_OF_DATE acquisition must not
        // leave an unsignalled fence that the next iteration will wait on.
        check(vkResetFences(device, 1, &work.fence), "Reset fence");
        check(vkQueueSubmit(queue, 1, &sub, work.fence), "vkQueueSubmit");
        work.pending = true;
    }

    Upload &staging(size_t size) {
        auto &up = transfers[transfer];
        transfer = (transfer + 1) % transfers.size();
        wait(up.work, true);
        if (up.staging.size < size) {
            release(up.staging);
            makeBuffer(up.staging, size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        }
        begin(up.work.cmd);
        return up;
    }

    void blitToWindow(VkCommandBuffer cmd, unsigned next, VkImage source, VkExtent2D size) {
        // Chain the acquire semaphore's TRANSFER wait to the layout change.
        // TOP_OF_PIPE could run the transition before presentation finished.
        transition(cmd, windows[next], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkImageBlit blit{};
        blit.srcSubresource = blit.dstSubresource = colorLayers;
        blit.srcOffsets[1] = {int(size.width), int(size.height), 1};
        blit.dstOffsets[1] = {int(presentSize.width), int(presentSize.height), 1};
        vkCmdBlitImage(cmd, source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, windows[next],
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
        transition(cmd, windows[next], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, 0);
    }

    bool presentImage(unsigned next) {
        VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        pi.waitSemaphoreCount = 1;
        pi.pWaitSemaphores = &ready[next];
        pi.swapchainCount = 1;
        pi.pSwapchains = &chain;
        pi.pImageIndices = &next;
        auto result = vkQueuePresentKHR(queue, &pi);
        if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR)
            return false;
        check(result, "Present frame");
        return true;
    }

    void makePipeline();
    void swapchain();
    void resize(std::uint32_t width, std::uint32_t height);
    void upload(const Geometry &g);
    bool draw(const Frame &frame, Image *output);
};

void Renderer::Impl::makePipeline() {
    VkAttachmentDescription attachments[2]{};
    for (auto &a : attachments) {
        a.samples = VK_SAMPLE_COUNT_1_BIT;
        a.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        a.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    }
    attachments[0].format = colorFormat;
    attachments[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attachments[0].finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    attachments[1].format = depthFormat;
    attachments[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    VkAttachmentReference output{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkAttachmentReference z{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &output;
    subpass.pDepthStencilAttachment = &z;
    VkSubpassDependency dep{};
    dep.srcSubpass = 0;
    dep.dstSubpass = VK_SUBPASS_EXTERNAL;
    dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
    dep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    dep.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rp.attachmentCount = 2;
    rp.pAttachments = attachments;
    rp.subpassCount = 1;
    rp.pSubpasses = &subpass;
    rp.dependencyCount = 1;
    rp.pDependencies = &dep;
    check(vkCreateRenderPass(device, &rp, nullptr, &pass), "vkCreateRenderPass");

    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.minFilter = si.magFilter = VK_FILTER_LINEAR;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    si.maxLod = VK_LOD_CLAMP_NONE;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    check(vkCreateSampler(device, &si, nullptr, &sampler), "vkCreateSampler");
    VkDescriptorSetLayoutBinding binding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                                         VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo di{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    di.bindingCount = 1;
    di.pBindings = &binding;
    check(vkCreateDescriptorSetLayout(device, &di, nullptr, &sets), "vkCreateDescriptorSetLayout");
    static_assert(sizeof(Transform) == 128 && offsetof(Transform, tint) == 112);
    VkPipelineLayoutCreateInfo pi{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    const VkDescriptorSetLayout layers[]{sets, sets, sets, sets};
    static_assert(sizeof(Lighting) == 64);
    const VkPushConstantRange light{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(Lighting)};
    pi.pushConstantRangeCount = 1;
    pi.pPushConstantRanges = &light;
    pi.setLayoutCount = 4;
    pi.pSetLayouts = layers;
    check(vkCreatePipelineLayout(device, &pi, nullptr, &layout), "vkCreatePipelineLayout");

    VkVertexInputBindingDescription streams[] = {
        {0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX},
        {1, sizeof(Transform), VK_VERTEX_INPUT_RATE_INSTANCE}
    };
    VkVertexInputAttributeDescription attrs[13] = {
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, x)},
        {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, u)},
        {2, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, nx)},
        {3, 0, VK_FORMAT_R8G8B8A8_UNORM, offsetof(Vertex, rgba)},
        {4, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, lightU)}
    };
    for (unsigned i = 0; i < 8; ++i)
        attrs[5+i] = {5+i, 1, VK_FORMAT_R32G32B32A32_SFLOAT, i*16};
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vi.vertexBindingDescriptionCount = 2;
    vi.pVertexBindingDescriptions = streams;
    vi.vertexAttributeDescriptionCount = 13;
    vi.pVertexAttributeDescriptions = attrs;
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.lineWidth = 1.0f;
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = ds.depthWriteEnable = VK_TRUE;
    ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    VkPipelineColorBlendAttachmentState attachment{};
    attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount = 1;
    blend.pAttachments = &attachment;
    VkDynamicState states[]{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dyn.dynamicStateCount = 2;
    dyn.pDynamicStates = states;
    VkPipelineShaderStageCreateInfo stages[2]{};
    VkGraphicsPipelineCreateInfo pipe{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pipe.stageCount = 2;
    pipe.pStages = stages;
    pipe.pVertexInputState = &vi;
    pipe.pInputAssemblyState = &ia;
    pipe.pViewportState = &vp;
    pipe.pRasterizationState = &raster;
    pipe.pMultisampleState = &ms;
    pipe.pDepthStencilState = &ds;
    pipe.pColorBlendState = &blend;
    pipe.pDynamicState = &dyn;
    pipe.layout = layout;
    pipe.renderPass = pass;
    auto shader = [&](unsigned slot, VkShaderStageFlagBits stage, const std::uint32_t *code, std::size_t size) {
        VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        info.codeSize = size;
        info.pCode = code;
        stages[slot].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[slot].stage = stage;
        stages[slot].pName = "main";
        check(vkCreateShaderModule(device, &info, nullptr, &stages[slot].module), "vkCreateShaderModule");
    };
    auto releaseModules = [&]() {
        for (auto &s : stages)
            vkDestroyShaderModule(device, s.module, nullptr);
    };
    try {
        shader(0, VK_SHADER_STAGE_VERTEX_BIT, scene_vert, sizeof(scene_vert));
        shader(1, VK_SHADER_STAGE_FRAGMENT_BIT, scene_frag, sizeof(scene_frag));
        const VkSpecializationMapEntry alphaFlag{0, 0, sizeof(VkBool32)};
        attachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        attachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        attachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        for (VkBool32 alpha : {VK_FALSE, VK_TRUE}) {
            const VkSpecializationInfo spec{1, &alphaFlag, sizeof(alpha), &alpha};
            stages[1].pSpecializationInfo = &spec;
            attachment.blendEnable = alpha;
            ds.depthWriteEnable = !alpha;
            for (auto cull : {Cull::none, Cull::frontCCW, Cull::frontCW}) {
                raster.cullMode = cull == Cull::none ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT;
                raster.frontFace = cull == Cull::frontCW ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
                auto &pipeline = pipelines[pipelineIndex(cull, alpha)];
                check(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipe, nullptr, &pipeline),
                      "vkCreateGraphicsPipelines");
            }
        }
    } catch (...) {
        releaseModules();
        throw;
    }
    releaseModules();
}

VkPresentModeKHR VulkanFrames::selectPresentMode(bool vsync, const std::vector<VkPresentModeKHR> &modes) {
    // FIFO is guaranteed. Mailbox lets the producer run ahead without
    // tearing if the window system does not expose immediate presentation.
    if (!vsync) {
        for (auto candidate : {VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_MAILBOX_KHR})
            if (std::find(modes.begin(), modes.end(), candidate) != modes.end())
                return candidate;
    }
    return VK_PRESENT_MODE_FIFO_KHR;
}

void Renderer::Impl::swapchain() {
    VkSurfaceCapabilitiesKHR cap{};
    check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical, surface, &cap), "Surface capabilities");
    require(cap.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT, "Can't present by transfer");
    std::uint32_t count = 0;
    check(vkGetPhysicalDeviceSurfaceFormatsKHR(physical, surface, &count, nullptr), "Surface formats");
    std::vector<VkSurfaceFormatKHR> formats(count);
    check(vkGetPhysicalDeviceSurfaceFormatsKHR(physical, surface, &count, formats.data()), "Surface formats");
    auto it = std::find_if(formats.begin(), formats.end(), [&](auto f) {
        VkFormatProperties props{};
        vkGetPhysicalDeviceFormatProperties(physical, f.format, &props);
        return (f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == colorFormat) &&
               f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR &&
               (props.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT);
    });
    require(it != formats.end(), "No supported 8-bit UNORM presentation format");
    presentSize = cap.currentExtent;
    if (presentSize.width == UINT32_MAX) {
        presentSize.width = std::clamp(extent.width, cap.minImageExtent.width, cap.maxImageExtent.width);
        presentSize.height = std::clamp(extent.height, cap.minImageExtent.height, cap.maxImageExtent.height);
    }
    VkSwapchainCreateInfoKHR sw{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    sw.surface = surface;
    sw.minImageCount = cap.minImageCount + 1;
    if (cap.maxImageCount && sw.minImageCount > cap.maxImageCount)
        sw.minImageCount = cap.maxImageCount;
    sw.imageFormat = it->format;
    sw.imageColorSpace = it->colorSpace;
    sw.imageExtent = presentSize;
    sw.imageArrayLayers = 1;
    sw.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    sw.preTransform = cap.currentTransform;
    sw.compositeAlpha = static_cast<VkCompositeAlphaFlagBitsKHR>(
        cap.supportedCompositeAlpha & (0u - cap.supportedCompositeAlpha));
    std::vector<VkPresentModeKHR> modes;
    if (!vsync) {
        check(vkGetPhysicalDeviceSurfacePresentModesKHR(physical, surface, &count, nullptr), "Present mode count");
        modes.resize(count);
        check(vkGetPhysicalDeviceSurfacePresentModesKHR(physical, surface, &count, modes.data()), "Present modes");
        modes.resize(count);
    }
    sw.presentMode = VulkanFrames::selectPresentMode(vsync, modes);
    sw.clipped = VK_TRUE;
#ifdef _WIN32
    // A window covering the screen is otherwise switched to exclusive
    // fullscreen by some drivers, which flickers on focus changes and
    // leaves nothing to show while the game is in the background.
    VkSurfaceFullScreenExclusiveInfoEXT borderless{VK_STRUCTURE_TYPE_SURFACE_FULL_SCREEN_EXCLUSIVE_INFO_EXT};
    borderless.fullScreenExclusive = VK_FULL_SCREEN_EXCLUSIVE_DISALLOWED_EXT;
    if (exclusiveControl)
        sw.pNext = &borderless;
#endif
    check(vkCreateSwapchainKHR(device, &sw, nullptr, &chain), "vkCreateSwapchainKHR");
    check(vkGetSwapchainImagesKHR(device, chain, &count, nullptr), "Swapchain image count");
    windows.resize(count);
    check(vkGetSwapchainImagesKHR(device, chain, &count, windows.data()), "Swapchain images");
    VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (auto &slot : slots)
        check(vkCreateSemaphore(device, &si, nullptr, &slot.acquired), "Acquire semaphore");
    ready.resize(count);
    for (auto &signal : ready)
        check(vkCreateSemaphore(device, &si, nullptr, &signal), "Present semaphore");
}

void Renderer::Impl::resize(std::uint32_t width, std::uint32_t height) {
    bytes(width, height);
    for (auto &slot : slots) collect(slot, true);
    // The presentation engine can still hold an image after our submit
    // fences signal. Wait only when replacing a live swapchain.
    if (chain) check(vkDeviceWaitIdle(device), "Replace swapchain");
    freeTargets();
    extent = {width, height};
    if (surface) swapchain();
    if (programmable) return;
    usage.targetBytes = 0;
    for (auto &slot : slots) {
        makeImage(slot.color, extent, colorFormat, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
        makeImage(slot.depth, extent, depthFormat, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
        usage.targetBytes += slot.color.size + slot.depth.size;
        VkImageView views[]{slot.color.view, slot.depth.view};
        VkFramebufferCreateInfo info{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        info.renderPass = pass;
        info.attachmentCount = 2;
        info.pAttachments = views;
        info.width = width;
        info.height = height;
        info.layers = 1;
        check(vkCreateFramebuffer(device, &info, nullptr, &slot.framebuffer), "vkCreateFramebuffer");
    }
}

void Renderer::Impl::upload(const Geometry &g) {
    require(!g.vertices.empty() && !g.indices.empty() && !g.textures.empty(), "Incomplete scene");
    require(g.textures.size() <= 2048 && g.indices.size() <= UINT32_MAX, "Scene exceeds resource limits");
    for (auto i : g.indices)
        require(i < g.vertices.size(), "Index outside vertex stream");
    for (const auto &t : g.textures) {
        bytes(t.width, t.height);
        require(t.format == Format::rgba8 || bc, "Unsupported BC texture");
        formatOf(t.format);
        size_t length = 0;
        require(t.levels && t.levels <= 15, "Invalid mip count");
        for (unsigned i = 0; i < t.levels; ++i) {
            require(std::max(t.width, t.height) >> i, "Too many mip levels");
            length += levelSize(t.format, std::max(1u, t.width >> i), std::max(1u, t.height >> i));
        }
        require(length == t.rgba.size(), "Invalid texture data length");
    }

    // Replacing an entire scene invalidates all old descriptors and buffers.
    // Once uploaded, subsequent draws use queue ordering and barriers.
    drain();
    freeScene();
    usage.geometryBytes = usage.textureBytes = usage.compressedTextures = usage.mipLevels = 0;
    const size_t vertices = g.vertices.size() * sizeof(Vertex), indices = g.indices.size() * sizeof(std::uint32_t);
    makeBuffer(vertex, vertices, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, true);
    makeBuffer(index, indices, VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, true);
    usage.geometryBytes = vertices + indices;
    constexpr size_t batchLimit = 32 * 1024 * 1024;
    auto copyBuffer = [&](const void *source, const Buffer &dst, VkAccessFlags access) {
        for (size_t at = 0; at < dst.size;) {
            const auto size = std::min<size_t>(batchLimit, dst.size - at);
            Upload &up = staging(size);
            std::memcpy(up.staging.mapped, static_cast<const std::uint8_t *>(source) + at, size);
            const VkBufferCopy part{0, at, size};
            vkCmdCopyBuffer(up.work.cmd, up.staging.handle, dst.handle, 1, &part);
            VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
            barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            barrier.dstAccessMask = access;
            barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.buffer = dst.handle;
            barrier.offset = at;
            barrier.size = size;
            vkCmdPipelineBarrier(up.work.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT,
                                 0, 0, nullptr, 1, &barrier, 0, nullptr);
            submit(up.work);
            at += size;
        }
    };
    copyBuffer(g.vertices.data(), vertex, VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT);
    copyBuffer(g.indices.data(), index, VK_ACCESS_INDEX_READ_BIT);
    const auto count = static_cast<std::uint32_t>(g.textures.size());
    VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, count};
    VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    poolInfo.maxSets = count;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes = &size;
    check(vkCreateDescriptorPool(device, &poolInfo, nullptr, &descriptors), "vkCreateDescriptorPool");
    std::vector<VkDescriptorSetLayout> layouts(count, sets);
    textures.resize(count);
    images.resize(count);
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = descriptors;
    ai.descriptorSetCount = count;
    ai.pSetLayouts = layouts.data();
    check(vkAllocateDescriptorSets(device, &ai, textures.data()), "vkAllocateDescriptorSets");

    // Recycle two transfer slots. A single oversized image can exceed the
    // target batch size, but there is never a whole-scene staging copy.
    for (std::uint32_t first = 0; first < count;) {
        std::uint32_t end = first;
        size_t length = 0;
        while (end < count) {
            const size_t add = aligned(g.textures[end].rgba.size());
            if (end > first && length + add > batchLimit) break;
            length += add;
            ++end;
        }
        Upload &up = staging(length);
        const auto cmd = up.work.cmd;
        size_t offset = 0;
        for (auto i = first; i < end; ++i) {
            const auto &src = g.textures[i];
            auto &dst = images[i];
            std::memcpy(static_cast<std::uint8_t *>(up.staging.mapped) + offset,
                        src.rgba.data(), src.rgba.size());
            makeImage(dst, {src.width, src.height}, formatOf(src.format),
                      VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, src.levels, src.opaque);
            usage.textureBytes += dst.size;
            usage.compressedTextures += src.format != Format::rgba8;
            usage.mipLevels += src.levels;
            transition(cmd, dst.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                       0, VK_ACCESS_TRANSFER_WRITE_BIT, src.levels);
            VkBufferImageCopy copies[15]{};
            for (unsigned level = 0; level < src.levels; ++level) {
                auto &cp = copies[level];
                cp.bufferOffset = offset;
                cp.imageSubresource = colorLayers;
                cp.imageSubresource.mipLevel = level;
                cp.imageExtent = {std::max(1u, src.width >> level), std::max(1u, src.height >> level), 1};
                offset += levelSize(src.format, cp.imageExtent.width, cp.imageExtent.height);
            }
            offset = aligned(offset);
            vkCmdCopyBufferToImage(cmd, up.staging.handle, dst.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                   src.levels, copies);
            transition(cmd, dst.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                       VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                       VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, src.levels);
            VkDescriptorImageInfo img{sampler, dst.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            write.dstSet = textures[i];
            write.descriptorCount = 1;
            write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            write.pImageInfo = &img;
            vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
        }
        submit(up.work);
        first = end;
    }
    indexCount = g.indices.size();
}

bool Renderer::Impl::draw(const Frame &frame, Image *output) {
    const auto started = Clock::now();
    require(frame.draws.size() < UINT32_MAX, "Too many instances");
    for (const auto &d : frame.draws) {
        require(size_t(d.cull) < windings, "Invalid cull mode");
        require(d.first <= indexCount && d.count <= indexCount - d.first &&
                d.count && d.count % 3 == 0, "Draw outside triangle stream");
        require(d.texture < textures.size(), "Draw references a missing texture");
        for (auto id : d.maps)
            require(id < textures.size(), "Draw references a missing material map");
    }
    auto &slot = slots[current];
    const auto cmd = slot.work.cmd;
    const auto waiting = Clock::now();
    collect(slot, true);
    Timing sample;
    sample.waitMs = since(waiting);
    sample.instances = std::uint32_t(frame.draws.size());
    const auto length = bytes(extent.width, extent.height);
    if (output && !slot.pixels.handle)
        makeBuffer(slot.pixels, length, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    const auto size = frame.draws.size() * sizeof(Transform);
    if (slot.instances.size < size) {
        release(slot.instances);
        makeBuffer(slot.instances, std::max<size_t>(size + size/2, 16384), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    }
    auto *dst = static_cast<std::uint8_t *>(slot.instances.mapped);
    for (size_t i = 0; i < frame.draws.size(); ++i)
        std::memcpy(dst + sizeof(Transform)*i, &frame.draws[i].transform, sizeof(Transform));

    std::uint32_t next = 0;
    bool valid = true;
    if (surface) {
        const auto acquiring = Clock::now();
        auto result = vkAcquireNextImageKHR(device, chain, UINT64_MAX, slot.acquired, VK_NULL_HANDLE, &next);
        sample.waitMs += since(acquiring);
        if (result == VK_ERROR_OUT_OF_DATE_KHR)
            return false;
        if (result == VK_SUBOPTIMAL_KHR)
            valid = false;
        else
            check(result, "Acquire swapchain image");
    }
    begin(cmd);
    if (slot.times) {
        vkCmdResetQueryPool(cmd, slot.times, 0, 2);
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, slot.times, 0);
    }
    VkClearValue clear[2]{};
    std::copy(frame.clear.begin(), frame.clear.end(), clear[0].color.float32);
    clear[1].depthStencil.depth = 1.0f;
    VkRenderPassBeginInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    rp.renderPass = pass;
    rp.framebuffer = slot.framebuffer;
    rp.renderArea.extent = extent;
    rp.clearValueCount = 2;
    rp.pClearValues = clear;
    vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof(Lighting), &frame.lighting);
    VkPipeline active = VK_NULL_HANDLE;
    VkViewport viewport{0, 0, float(extent.width), float(extent.height), 0, 1};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &rp.renderArea);
    if (!frame.draws.empty()) {
        const VkDeviceSize offsets[]{0, 0};
        const VkBuffer streams[]{vertex.handle, slot.instances.handle};
        vkCmdBindVertexBuffers(cmd, 0, 2, streams, offsets);
        vkCmdBindIndexBuffer(cmd, index.handle, 0, VK_INDEX_TYPE_UINT32);
    }
    std::array<VkDescriptorSet, 4> last{};
    for (unsigned i = 0; i < sample.instances;) {
        const auto &d = frame.draws[i];
        const auto pipeline = pipelines[pipelineIndex(d.cull,d.alphaBlend)];
        if (active != pipeline) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
            active = pipeline;
        }
        const std::array<VkDescriptorSet, 4> layers{textures[d.texture], textures[d.maps[0]],
                                                    textures[d.maps[1]], textures[d.maps[2]]};
        if (layers != last) {
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout,
                                    0, 4, layers.data(), 0, nullptr);
            last = layers;
            ++sample.bindings;
        }
        unsigned end = i + 1;
        if (frame.batch)
            while (end < sample.instances && compatible(d, frame.draws[end])) ++end;
        vkCmdDrawIndexed(cmd, d.count, end-i, d.first, 0, i);
        ++sample.draws;
        sample.triangles += std::uint64_t(d.count/3) * (end-i);
        i = end;
    }
    vkCmdEndRenderPass(cmd);
    if (output) {
        VkBufferImageCopy copy{};
        copy.imageSubresource = colorLayers;
        copy.imageExtent = {extent.width, extent.height, 1};
        vkCmdCopyImageToBuffer(cmd, slot.color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, slot.pixels.handle, 1, &copy);
        VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0,
                             1, &barrier, 0, nullptr, 0, nullptr);
    }
    if (surface) {
        blitToWindow(cmd, next, slot.color.image, extent);
    }
    if (slot.times)
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, slot.times, 1);
    submit(slot.work, slot.acquired, surface ? ready[next] : VK_NULL_HANDLE);
    current = (current + 1) % slots.size();
    sample.serial = ++serial;
    if (surface) {
        if (!presentImage(next)) valid = false;
    }
    sample.cpuMs = since(started);
    slot.sample = sample;
    if (output) {
        collect(slot, true);
        *output = Image{extent.width, extent.height, {}};
        output->rgba.resize(length);
        std::memcpy(output->rgba.data(), slot.pixels.mapped, length);
    }
    return valid;
}

VulkanFrames::VulkanFrames(std::uint32_t width, std::uint32_t height, SDL_Window *window, bool vsync)
    : p(std::make_unique<Renderer::Impl>()) {
    p->init(window, true);
    p->vsync = vsync;
    p->resize(width, height);
}

VulkanFrames::~VulkanFrames() = default;
VkDevice VulkanFrames::device() const { return p->device; }
VkPhysicalDevice VulkanFrames::physical() const { return p->physical; }
VkPhysicalDeviceProperties VulkanFrames::properties() const { return p->properties; }
VkPhysicalDeviceFeatures VulkanFrames::features() const { return p->enabled; }
PFN_vkCmdPushDescriptorSetKHR VulkanFrames::pushDescriptors() const { return p->push; }
VkDeviceMemory VulkanFrames::allocate(VkMemoryRequirements req, VkMemoryPropertyFlags flags) const {
    return p->allocate(req, flags);
}

VulkanFrames::Recording VulkanFrames::begin() {
    require(!recording, "Already recording a frame");
    auto &work = p->slots[p->current].work;
    p->wait(work, true);
    p->begin(work.cmd);
    recording = true;
    return {work.cmd, p->current};
}

void VulkanFrames::flush() {
    if (!recording) return;
    auto &work = p->slots[p->current].work;
    p->submit(work);
    recording = false;
    p->wait(work, true);
}

void VulkanFrames::drain() {
    flush();
    p->drain();
}

void VulkanFrames::resize(std::uint32_t width, std::uint32_t height, bool vsync) {
    flush();
    p->vsync = vsync;
    p->resize(width, height);
}

void VulkanFrames::present(VkImage image, VkExtent2D size) {
    require(recording && image && size.width && size.height, "Missing campaign frame");
    auto &slot = p->slots[p->current];
    bool rebuild = false;
    bool acquired = false;
    std::uint32_t next = 0;
    if (p->surface) {
        auto r = vkAcquireNextImageKHR(p->device, p->chain, UINT64_MAX, slot.acquired, VK_NULL_HANDLE, &next);
        if (r != VK_ERROR_OUT_OF_DATE_KHR && r != VK_SUBOPTIMAL_KHR) check(r, "Acquire campaign image");
        rebuild = r != VK_SUCCESS;
        acquired = r != VK_ERROR_OUT_OF_DATE_KHR;
        if (acquired) p->blitToWindow(slot.work.cmd, next, image, size);
    }
    p->submit(slot.work, acquired ? slot.acquired : VK_NULL_HANDLE, acquired ? p->ready[next] : VK_NULL_HANDLE);
    recording = false;
    p->current = (p->current + 1) % p->slots.size();
    if (acquired && !p->presentImage(next)) rebuild = true;
    if (rebuild) resize(size.width, size.height, p->vsync);
}

Renderer::Renderer(std::uint32_t width, std::uint32_t height, SDL_Window *window)
    : p(std::make_unique<Impl>()) {
    p->init(window);
    p->resize(width, height);
}
Renderer::~Renderer() = default;
std::string Renderer::deviceName() const { return p->properties.deviceName; }
std::uint32_t Renderer::vendor() const { return p->properties.vendorID; }
bool Renderer::hardware() const {
    auto type = p->properties.deviceType;
    return type == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU || type == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
}
bool Renderer::supportsBC() const { return p->bc; }

Usage Renderer::usage() const {
    auto usage = p->usage;
    for (const auto &slot : p->slots) {
        usage.instanceBytes += slot.instances.size;
        usage.targetBytes += slot.pixels.size;
    }
    for (const auto &up : p->transfers) usage.stagingBytes += up.staging.size;
    return usage;
}

std::vector<Timing> Renderer::takeTimings(bool drain) {
    if (drain) p->drain();
    else for (auto &slot : p->slots) p->collect(slot, false);
    std::vector<Timing> samples(p->completed.begin(), p->completed.end());
    p->completed.clear();
    std::sort(samples.begin(), samples.end(), [](auto &a, auto &b) { return a.serial < b.serial; });
    return samples;
}

void Renderer::upload(const Geometry &geometry) { p->upload(geometry); }
bool Renderer::render(const Frame &frame, Image *output) { return p->draw(frame, output); }
void Renderer::resize(std::uint32_t w, std::uint32_t h) { p->resize(w, h); }

} // namespace dao::gfx
