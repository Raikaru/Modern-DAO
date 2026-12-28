// Benchmark-only Vulkan layer for a single-device game process.
// Keep the engine, shaders, uploads, draw calls and final blit intact. Replace
// only desktop presentation with a ring of real, device-local images.
#define VK_NO_PROTOTYPES
#include <vulkan/vk_layer.h>
#ifdef DAO_COUNT_CALLS
#include "calls.h"
#endif
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <mutex>
#include <string>
#include <vector>
#include <unistd.h>

// SDL can choose Xlib or XCB. Preserve the Vulkan ABI without dereferencing
// either window system's handles or loading its presentation backend.
struct VkXlibSurfaceCreateInfoKHR;
struct VkXcbSurfaceCreateInfoKHR;
struct _XDisplay;
struct xcb_connection_t;

namespace bench
{
static PFN_vkGetInstanceProcAddr nextInstance;
static PFN_GetPhysicalDeviceProcAddr nextPhysical;
static PFN_vkGetDeviceProcAddr nextDevice;
static PFN_vkSetDeviceLoaderData setLoaderData;
static VkInstance instance;
static VkDevice device;
static VkQueue graphics;
static uint32_t family;
static VkPhysicalDeviceMemoryProperties memory;
static double period;
static std::mutex submitLock;
static std::atomic<uint64_t> totalFrames{};
static std::string root;
static FILE *logFile;
constexpr uint32_t count = 3;
static uint64_t now()
{
    using namespace std::chrono;
    return duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
}
[[noreturn]] void fail(const char *fn, int code)
{
    std::fprintf(stderr, "bench: %s failed (%d)\n", fn, code);
    std::abort();
}
#define CHECK(expr)                                                                                          \
    do {                                                                                                     \
        auto result_ = (expr);                                                                               \
        if (result_ != VK_SUCCESS)                                                                           \
            fail(#expr, result_);                                                                            \
    } while (0)
// The layer must call the next dispatch table, including for internal work.
// Calling the exported loader entry points here would re-enter this layer.
// clang-format off
#define DEVICE_API(X)                                                                              \
    X(GetDeviceQueue) X(DeviceWaitIdle) X(CreateImage) X(DestroyImage)                             \
    X(GetImageMemoryRequirements) X(AllocateMemory) X(FreeMemory) X(BindImageMemory)               \
    X(CreateBuffer) X(DestroyBuffer) X(GetBufferMemoryRequirements) X(BindBufferMemory)            \
    X(MapMemory) X(UnmapMemory) X(CreateCommandPool) X(DestroyCommandPool)                         \
    X(AllocateCommandBuffers) X(BeginCommandBuffer) X(EndCommandBuffer) X(CmdPipelineBarrier)      \
    X(CmdCopyImageToBuffer) X(CmdResetQueryPool) X(CmdWriteTimestamp)                              \
    X(CreateQueryPool) X(DestroyQueryPool) X(GetQueryPoolResults)                                  \
    X(CreateFence) X(DestroyFence) X(WaitForFences) X(ResetFences)                                 \
    X(QueueSubmit) X(QueueSubmit2) X(QueueSubmit2KHR) X(QueueWaitIdle)
// clang-format on
#define DECLARE(name) static PFN_vk##name down##name;
DEVICE_API(DECLARE)

template <class I, VkStructureType type> static const I *findLink(const void *start, VkLayerFunction function)
{
    for (auto *p = static_cast<const VkBaseInStructure *>(start); p; p = p->pNext) {
        if (p->sType == type && reinterpret_cast<const I *>(p)->function == function)
            return reinterpret_cast<const I *>(p);
    }
    return nullptr;
}
VkResult VKAPI_CALL CreateInstance(const VkInstanceCreateInfo *ci, const VkAllocationCallbacks *alloc,
                                   VkInstance *out)
{
    auto *link = const_cast<VkLayerInstanceCreateInfo *>(
        findLink<VkLayerInstanceCreateInfo, VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO>(
            ci->pNext, VK_LAYER_LINK_INFO));
    if (!link || !link->u.pLayerInfo)
        return VK_ERROR_INITIALIZATION_FAILED;
    nextInstance = link->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    nextPhysical = link->u.pLayerInfo->pfnNextGetPhysicalDeviceProcAddr;
    link->u.pLayerInfo = link->u.pLayerInfo->pNext;
    auto make = reinterpret_cast<PFN_vkCreateInstance>(nextInstance(nullptr, "vkCreateInstance"));
    VkResult r = make(ci, alloc, out);
    if (r == VK_SUCCESS) {
        instance = *out;
        const char *path = std::getenv("DAO_BENCH_DIR");
        if (!path || path[0] != '/')
            fail("DAO_BENCH_DIR must be an absolute directory", -1);
        root = std::string(path) + "/";
        std::fprintf(stderr, "bench: offscreen WSI active\n");
    }
    return r;
}

#define INSTANCE_FN(name) reinterpret_cast<PFN_vk##name>(nextInstance(instance, "vk" #name))
VkResult VKAPI_CALL CreateDevice(VkPhysicalDevice gpu, const VkDeviceCreateInfo *ci,
                                 const VkAllocationCallbacks *alloc, VkDevice *out)
{
    auto *link = const_cast<VkLayerDeviceCreateInfo *>(
        findLink<VkLayerDeviceCreateInfo, VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO>(ci->pNext,
                                                                                       VK_LAYER_LINK_INFO));
    auto *data = findLink<VkLayerDeviceCreateInfo, VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO>(
        ci->pNext, VK_LOADER_DATA_CALLBACK);
    if (!link || !link->u.pLayerInfo || !data)
        return VK_ERROR_INITIALIZATION_FAILED;
    setLoaderData = data->u.pfnSetDeviceLoaderData;
    auto make = reinterpret_cast<PFN_vkCreateDevice>(
        link->u.pLayerInfo->pfnNextGetInstanceProcAddr(instance, "vkCreateDevice"));
    nextDevice = link->u.pLayerInfo->pfnNextGetDeviceProcAddr;
    link->u.pLayerInfo = link->u.pLayerInfo->pNext;
    VkResult r = make(gpu, ci, alloc, out);
    if (r != VK_SUCCESS)
        return r;
    device = *out;
#define LOAD(name) down##name = reinterpret_cast<PFN_vk##name>(nextDevice(device, "vk" #name));
    DEVICE_API(LOAD)
#ifdef DAO_COUNT_CALLS
    if (!calls::open(device, nextDevice, root))
        fail("open calls.csv", -1);
#endif
    VkPhysicalDeviceProperties props{};
    INSTANCE_FN(GetPhysicalDeviceProperties)(gpu, &props);
    INSTANCE_FN(GetPhysicalDeviceMemoryProperties)(gpu, &memory);
    period = props.limits.timestampPeriod;
    auto families = INSTANCE_FN(GetPhysicalDeviceQueueFamilyProperties);
    uint32_t n = 0;
    families(gpu, &n, nullptr);
    std::vector<VkQueueFamilyProperties> q(n);
    families(gpu, &n, q.data());
    graphics = nullptr;
    for (uint32_t i = 0; i < ci->queueCreateInfoCount; ++i) {
        family = ci->pQueueCreateInfos[i].queueFamilyIndex;
        if ((q[family].queueFlags & VK_QUEUE_GRAPHICS_BIT) && q[family].timestampValidBits) {
            downGetDeviceQueue(device, family, 0, &graphics);
            break;
        }
    }
    if (!graphics)
        fail("No timestamped graphics queue", -1);
    std::fprintf(stderr, "bench: device=%s family=%u timestamp=%.4f bits=%u\n", props.deviceName, family,
                 period, q[family].timestampValidBits);
    if (!logFile) {
        logFile = std::fopen((root + "frames.csv").c_str(), "w");
        if (!logFile)
            fail("create frames.csv", -1);
        std::fprintf(logFile, "frame,host_ns,gpu_ns,width,height,capture\n");
        std::fflush(logFile);
    }
    return VK_SUCCESS;
}

static VkResult listExtensions(VkPhysicalDevice gpu, const char *layer, uint32_t *n,
                               VkExtensionProperties *out)
{
    auto query = INSTANCE_FN(EnumerateDeviceExtensionProperties);
    if (layer)
        return query(gpu, layer, n, out);
    uint32_t size = 0;
    CHECK(query(gpu, nullptr, &size, nullptr));
    std::vector<VkExtensionProperties> props(size);
    CHECK(query(gpu, nullptr, &size, props.data()));
    // Do not advertise optional display timing or swapchain-management
    // features that depend on a real compositor servicing these images.
    auto omit = [](const VkExtensionProperties &p) {
        std::string s = p.extensionName;
        return s.find("_present_") != std::string::npos ||
               s.find("swapchain_maintenance") != std::string::npos || s == "VK_EXT_hdr_metadata" ||
               s == "VK_GOOGLE_display_timing" || s == "VK_NV_low_latency2";
    };
    props.erase(std::remove_if(props.begin(), props.end(), omit), props.end());
    if (!out) {
        *n = props.size();
        return VK_SUCCESS;
    }
    *n = std::min<uint32_t>(*n, props.size());
    std::copy_n(props.begin(), *n, out);
    return *n < props.size() ? VK_INCOMPLETE : VK_SUCCESS;
}
VkResult VKAPI_CALL EnumerateDeviceExtensionProperties(VkPhysicalDevice gpu, const char *s, uint32_t *n,
                                                       VkExtensionProperties *p)
{
    return listExtensions(gpu, s, n, p);
}

template <class Info>
VkResult VKAPI_CALL CreateSurface(VkInstance, const Info *, const VkAllocationCallbacks *, VkSurfaceKHR *out)
{
    *out = reinterpret_cast<VkSurfaceKHR>(uintptr_t(0xda000001));
    return VK_SUCCESS;
}
void VKAPI_CALL DestroySurfaceKHR(VkInstance, VkSurfaceKHR, const VkAllocationCallbacks *)
{
}
VkBool32 VKAPI_CALL XlibSupport(VkPhysicalDevice, uint32_t, _XDisplay *, unsigned long)
{
    return VK_TRUE;
}
VkBool32 VKAPI_CALL XcbSupport(VkPhysicalDevice, uint32_t, xcb_connection_t *, uint32_t)
{
    return VK_TRUE;
}
VkResult VKAPI_CALL GetPhysicalDeviceSurfaceSupportKHR(VkPhysicalDevice, uint32_t, VkSurfaceKHR, VkBool32 *b)
{
    *b = VK_TRUE;
    return VK_SUCCESS;
}
VkResult VKAPI_CALL GetPhysicalDeviceSurfaceCapabilitiesKHR(VkPhysicalDevice, VkSurfaceKHR,
                                                            VkSurfaceCapabilitiesKHR *c)
{
    *c = {};
    c->minImageCount = count;
    c->maxImageCount = count;
    c->currentExtent = {UINT32_MAX, UINT32_MAX};
    c->minImageExtent = {1, 1};
    c->maxImageExtent = {8192, 8192};
    c->maxImageArrayLayers = 1;
    c->currentTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    c->supportedTransforms = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    c->supportedCompositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    c->supportedUsageFlags = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                             VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    return VK_SUCCESS;
}
VkResult VKAPI_CALL GetPhysicalDeviceSurfaceCapabilities2KHR(VkPhysicalDevice gpu,
                                                             const VkPhysicalDeviceSurfaceInfo2KHR *i,
                                                             VkSurfaceCapabilities2KHR *out)
{
    return GetPhysicalDeviceSurfaceCapabilitiesKHR(gpu, i->surface, &out->surfaceCapabilities);
}
constexpr VkSurfaceFormatKHR formats[] = {{VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
                                          {VK_FORMAT_B8G8R8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
                                          {VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
                                          {VK_FORMAT_R8G8B8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR}};
template <class T, size_t N> static VkResult list(const T (&v)[N], uint32_t *n, T *out)
{
    if (!out) {
        *n = N;
        return VK_SUCCESS;
    }
    *n = std::min<uint32_t>(*n, N);
    std::copy_n(v, *n, out);
    return *n < N ? VK_INCOMPLETE : VK_SUCCESS;
}
VkResult VKAPI_CALL GetPhysicalDeviceSurfaceFormatsKHR(VkPhysicalDevice, VkSurfaceKHR, uint32_t *n,
                                                       VkSurfaceFormatKHR *out)
{
    return list(formats, n, out);
}
VkResult VKAPI_CALL GetPhysicalDeviceSurfaceFormats2KHR(VkPhysicalDevice,
                                                        const VkPhysicalDeviceSurfaceInfo2KHR *, uint32_t *n,
                                                        VkSurfaceFormat2KHR *out)
{
    if (!out) {
        *n = std::size(formats);
        return VK_SUCCESS;
    }
    *n = std::min<uint32_t>(*n, std::size(formats));
    for (uint32_t i = 0; i < *n; ++i)
        out[i].surfaceFormat = formats[i];
    return *n < std::size(formats) ? VK_INCOMPLETE : VK_SUCCESS;
}
VkResult VKAPI_CALL GetPhysicalDeviceSurfacePresentModesKHR(VkPhysicalDevice, VkSurfaceKHR, uint32_t *n,
                                                            VkPresentModeKHR *out)
{
    constexpr VkPresentModeKHR modes[] = {VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_FIFO_KHR};
    return list(modes, n, out);
}

static VkDeviceMemory reserve(const VkMemoryRequirements &req, VkMemoryPropertyFlags flags)
{
    VkMemoryAllocateInfo m{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    m.allocationSize = req.size;
    for (uint32_t i = 0; i < memory.memoryTypeCount; ++i) {
        if ((req.memoryTypeBits & (1u << i)) && (memory.memoryTypes[i].propertyFlags & flags) == flags) {
            m.memoryTypeIndex = i;
            VkDeviceMemory out{};
            CHECK(downAllocateMemory(device, &m, nullptr, &out));
            return out;
        }
    }
    fail("no usable memory type", -1);
}
struct Slot {
    VkDeviceMemory memory{};
    VkFence fence{};
    VkCommandBuffer mark{}, copy{};
    uint64_t frame{}, host{};
    bool capture{};
};
struct Chain {
    VkImage images[count]{};
    Slot slots[count]{};
    VkCommandPool pool{};
    VkQueryPool queries{};
    VkBuffer staging{};
    VkDeviceMemory stagingMemory{};
    VkExtent2D size{};
    VkFormat format{};
    uint32_t next{};
    std::mutex state;
    bool held[count]{};

    void record(uint32_t i, bool copy)
    {
        auto cmd = copy ? slots[i].copy : slots[i].mark;
        CHECK(setLoaderData(device, cmd));
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        CHECK(downBeginCommandBuffer(cmd, &begin));
        // This timestamp follows the application's present semaphores. The
        // difference between two marks includes idle gaps between frames.
        downCmdResetQueryPool(cmd, queries, i, 1);
        downCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, queries, i);
        if (copy) {
            VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            barrier.image = images[i];
            barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
            barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            barrier.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
            barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            downCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                                   0, nullptr, 0, nullptr, 1, &barrier);
            VkBufferImageCopy area{};
            area.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            area.imageExtent = {size.width, size.height, 1};
            downCmdCopyImageToBuffer(cmd, images[i], barrier.newLayout, staging, 1, &area);
            std::swap(barrier.oldLayout, barrier.newLayout);
            barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            barrier.dstAccessMask = 0;
            VkBufferMemoryBarrier ready{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
            ready.srcQueueFamilyIndex = ready.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            ready.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            ready.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
            ready.buffer = staging;
            ready.size = VK_WHOLE_SIZE;
            downCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                   VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0,
                                   nullptr, 1, &ready, 1, &barrier);
        }
        CHECK(downEndCommandBuffer(cmd));
    }
    void init(const VkSwapchainCreateInfoKHR &info)
    {
        size = info.imageExtent;
        format = info.imageFormat;
        std::fprintf(stderr, "bench: chain %ux%u format=%d images=%u requested=%u mode=%d\n", size.width,
                     size.height, format, count, info.minImageCount, info.presentMode);
        VkCommandPoolCreateInfo pc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pc.queueFamilyIndex = family;
        CHECK(downCreateCommandPool(device, &pc, nullptr, &pool));
        VkCommandBufferAllocateInfo ac{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ac.commandPool = pool;
        ac.commandBufferCount = 2 * count;
        VkCommandBuffer cmds[2 * count];
        CHECK(downAllocateCommandBuffers(device, &ac, cmds));
        VkQueryPoolCreateInfo qc{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qc.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qc.queryCount = count;
        CHECK(downCreateQueryPool(device, &qc, nullptr, &queries));
        VkBufferCreateInfo bc{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bc.size = 4ull * size.width * size.height;
        bc.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        CHECK(downCreateBuffer(device, &bc, nullptr, &staging));
        VkMemoryRequirements need{};
        downGetBufferMemoryRequirements(device, staging, &need);
        stagingMemory = reserve(need, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        CHECK(downBindBufferMemory(device, staging, stagingMemory, 0));
        VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        image.imageType = VK_IMAGE_TYPE_2D;
        image.format = format;
        image.extent = {size.width, size.height, 1};
        image.mipLevels = 1;
        image.arrayLayers = 1;
        image.samples = VK_SAMPLE_COUNT_1_BIT;
        image.usage = info.imageUsage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        if (info.flags & VK_SWAPCHAIN_CREATE_MUTABLE_FORMAT_BIT_KHR) {
            image.flags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT | VK_IMAGE_CREATE_EXTENDED_USAGE_BIT;
        }
        VkFenceCreateInfo fc{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        for (uint32_t i = 0; i < count; ++i) {
            auto &slot = slots[i];
            CHECK(downCreateImage(device, &image, nullptr, &images[i]));
            downGetImageMemoryRequirements(device, images[i], &need);
            slot.memory = reserve(need, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            CHECK(downBindImageMemory(device, images[i], slot.memory, 0));
            CHECK(downCreateFence(device, &fc, nullptr, &slot.fence));
            slot.mark = cmds[2 * i];
            slot.copy = cmds[2 * i + 1];
            record(i, false);
            record(i, true);
        }
    }
    // A query becomes readable only after the corresponding GPU fence has
    // signaled. Ordinarily this runs on the next acquisition of the image.
    // Capture requests are outside the timed windows.
    void collect(uint32_t i)
    {
        auto &s = slots[i];
        if (!s.frame)
            return;
        CHECK(downWaitForFences(device, 1, &s.fence, VK_TRUE, UINT64_MAX));
        uint64_t t = 0;
        CHECK(
            downGetQueryPoolResults(device, queries, i, 1, sizeof(t), &t, sizeof(t), VK_QUERY_RESULT_64_BIT));
        std::fprintf(logFile, "%llu,%llu,%llu,%u,%u,%d\n", (unsigned long long)s.frame,
                     (unsigned long long)s.host, (unsigned long long)(t * period), size.width, size.height,
                     (int)s.capture);
        if (s.frame % 16 == 0 || s.capture)
            std::fflush(logFile);
        if (s.capture) {
            void *data = nullptr;
            CHECK(downMapMemory(device, stagingMemory, 0, VK_WHOLE_SIZE, 0, &data));
            const uint64_t hdr[4] = {size.width, size.height, (uint64_t)format, s.frame};
            FILE *fp = std::fopen((root + "writing.raw").c_str(), "wb");
            if (!fp || std::fwrite(hdr, sizeof(hdr), 1, fp) != 1 ||
                std::fwrite(data, 4ull * size.width * size.height, 1, fp) != 1 || std::fclose(fp) != 0 ||
                std::rename((root + "writing.raw").c_str(), (root + "frame.raw").c_str()))
                fail("write readback", -1);
            downUnmapMemory(device, stagingMemory);
        }
        CHECK(downResetFences(device, 1, &s.fence));
        s.frame = 0;
    }
    ~Chain()
    {
        CHECK(downDeviceWaitIdle(device));
        for (uint32_t i = 0; i < count; ++i)
            collect(i);
        std::fflush(logFile);
        downDestroyCommandPool(device, pool, nullptr);
        downDestroyQueryPool(device, queries, nullptr);
        downDestroyBuffer(device, staging, nullptr);
        downFreeMemory(device, stagingMemory, nullptr);
        for (uint32_t i = 0; i < count; ++i) {
            downDestroyFence(device, slots[i].fence, nullptr);
            downDestroyImage(device, images[i], nullptr);
            downFreeMemory(device, slots[i].memory, nullptr);
        }
    }
};

VkResult VKAPI_CALL CreateSwapchainKHR(VkDevice, const VkSwapchainCreateInfoKHR *info,
                                       const VkAllocationCallbacks *, VkSwapchainKHR *out)
{
    if (info->minImageCount > count || info->imageArrayLayers != 1)
        return VK_ERROR_INITIALIZATION_FAILED;
    auto *chain = new Chain;
    chain->init(*info);
    *out = reinterpret_cast<VkSwapchainKHR>(chain);
    return VK_SUCCESS;
}
void VKAPI_CALL DestroySwapchainKHR(VkDevice, VkSwapchainKHR chain, const VkAllocationCallbacks *)
{
    delete reinterpret_cast<Chain *>(chain);
}
VkResult VKAPI_CALL GetSwapchainImagesKHR(VkDevice, VkSwapchainKHR chain, uint32_t *n, VkImage *images)
{
    return list(reinterpret_cast<Chain *>(chain)->images, n, images);
}

static VkResult submit(VkQueue q, uint32_t n, const VkSubmitInfo *info, VkFence f)
{
    std::lock_guard lock(submitLock);
    return downQueueSubmit(q, n, info, f);
}
VkResult VKAPI_CALL QueueSubmit(VkQueue q, uint32_t n, const VkSubmitInfo *info, VkFence f)
{
#ifdef DAO_COUNT_CALLS
    calls::note(calls::QueueSubmit);
#endif
    return submit(q, n, info, f);
}
VkResult VKAPI_CALL QueueSubmit2(VkQueue q, uint32_t n, const VkSubmitInfo2 *info, VkFence f)
{
#ifdef DAO_COUNT_CALLS
    calls::note(calls::QueueSubmit);
#endif
    std::lock_guard lock(submitLock);
    return downQueueSubmit2 ? downQueueSubmit2(q, n, info, f) : VK_ERROR_EXTENSION_NOT_PRESENT;
}
VkResult VKAPI_CALL QueueSubmit2KHR(VkQueue q, uint32_t n, const VkSubmitInfo2 *info, VkFence f)
{
#ifdef DAO_COUNT_CALLS
    calls::note(calls::QueueSubmit);
#endif
    std::lock_guard lock(submitLock);
    return downQueueSubmit2KHR ? downQueueSubmit2KHR(q, n, info, f) : VK_ERROR_EXTENSION_NOT_PRESENT;
}
VkResult VKAPI_CALL QueueWaitIdle(VkQueue q)
{
#ifdef DAO_COUNT_CALLS
    calls::note(calls::QueueWaitIdle);
#endif
    std::lock_guard lock(submitLock);
    return downQueueWaitIdle(q);
}
VkResult VKAPI_CALL AcquireNextImageKHR(VkDevice, VkSwapchainKHR handle, uint64_t timeout, VkSemaphore sem,
                                        VkFence fence, uint32_t *index)
{
    auto &c = *reinterpret_cast<Chain *>(handle);
    std::lock_guard lock(c.state);
    for (uint32_t attempts = 0; attempts < count; ++attempts) {
        auto i = c.next++ % count;
        if (c.held[i])
            continue;
        if (c.slots[i].frame && timeout != UINT64_MAX) {
            VkResult r = downWaitForFences(device, 1, &c.slots[i].fence, VK_TRUE, timeout);
            if (r != VK_SUCCESS)
                return timeout ? r : VK_NOT_READY;
        }
        // The driver no longer owns acquisition. Respect the previous use
        // of this image, then signal the application's acquire semaphore.
        c.collect(i);
        *index = i;
        c.held[i] = true;
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.signalSemaphoreCount = sem ? 1 : 0;
        si.pSignalSemaphores = &sem;
        return submit(graphics, 1, &si, fence);
    }
    return timeout ? VK_TIMEOUT : VK_NOT_READY;
}
VkResult VKAPI_CALL AcquireNextImage2KHR(VkDevice d, const VkAcquireNextImageInfoKHR *p, uint32_t *i)
{
    return AcquireNextImageKHR(d, p->swapchain, p->timeout, p->semaphore, p->fence, i);
}
VkResult VKAPI_CALL QueuePresentKHR(VkQueue queue, const VkPresentInfoKHR *info)
{
    // Timestamp the host immediately. Only the one graphics queue used
    // by the game is supported, so timestamps can be ordered directly.
    const auto ts = now();
    if (info->swapchainCount != 1 || queue != graphics || info->waitSemaphoreCount > 8)
        fail("expected single graphics presentation queue", -1);
    auto &c = *reinterpret_cast<Chain *>(info->pSwapchains[0]);
    const auto i = *info->pImageIndices;
    std::lock_guard lock(c.state);
    if (i >= count || !c.held[i])
        fail("incorrect image ownership", i);
    auto &slot = c.slots[i];
    slot.host = ts;
    slot.frame = ++totalFrames;
#ifdef DAO_COUNT_CALLS
    calls::present(slot.frame);
#endif
    slot.capture = (slot.frame % 4 == 0 || slot.frame == 1) && !access((root + "capture").c_str(), F_OK) &&
                   !unlink((root + "capture").c_str());
    VkPipelineStageFlags stages[8];
    std::fill_n(stages, 8, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.waitSemaphoreCount = info->waitSemaphoreCount;
    si.pWaitSemaphores = info->pWaitSemaphores;
    si.pWaitDstStageMask = stages;
    si.commandBufferCount = 1;
    si.pCommandBuffers = slot.capture ? &slot.copy : &slot.mark;
    VkResult r = submit(queue, 1, &si, slot.fence);
    if (info->pResults)
        info->pResults[0] = r;
    if (r == VK_SUCCESS && slot.capture)
        c.collect(i);
    c.held[i] = false;
    return r;
}

PFN_vkVoidFunction VKAPI_CALL GetInstanceProcAddr(VkInstance, const char *);
PFN_vkVoidFunction VKAPI_CALL GetDeviceProcAddr(VkDevice, const char *);
#define MAP(n, f)                                                                                            \
    if (!std::strcmp(name, "vk" #n))                                                                         \
    return reinterpret_cast<PFN_vkVoidFunction>(f)
#define EXPOSE(n) MAP(n, n)
static PFN_vkVoidFunction deviceHook(const char *name)
{
    EXPOSE(GetDeviceProcAddr);
    EXPOSE(CreateSwapchainKHR);
    EXPOSE(DestroySwapchainKHR);
    EXPOSE(GetSwapchainImagesKHR);
    EXPOSE(AcquireNextImageKHR);
    EXPOSE(AcquireNextImage2KHR);
    EXPOSE(QueuePresentKHR);
    EXPOSE(QueueSubmit);
    EXPOSE(QueueSubmit2);
    EXPOSE(QueueSubmit2KHR);
    EXPOSE(QueueWaitIdle);
#ifdef DAO_COUNT_CALLS
    if (auto proc = calls::proc(name))
        return proc;
#endif
    return nullptr;
}
static PFN_vkVoidFunction physicalHook(const char *name)
{
    EXPOSE(EnumerateDeviceExtensionProperties);
    MAP(GetPhysicalDeviceXlibPresentationSupportKHR, XlibSupport);
    MAP(GetPhysicalDeviceXcbPresentationSupportKHR, XcbSupport);
    EXPOSE(GetPhysicalDeviceSurfaceSupportKHR);
    EXPOSE(GetPhysicalDeviceSurfaceCapabilitiesKHR);
    EXPOSE(GetPhysicalDeviceSurfaceCapabilities2KHR);
    EXPOSE(GetPhysicalDeviceSurfaceFormatsKHR);
    EXPOSE(GetPhysicalDeviceSurfaceFormats2KHR);
    EXPOSE(GetPhysicalDeviceSurfacePresentModesKHR);
    return nullptr;
}
PFN_vkVoidFunction VKAPI_CALL GetDeviceProcAddr(VkDevice d, const char *name)
{
    if (auto fn = deviceHook(name))
        return fn;
    return nextDevice ? nextDevice(d, name) : nullptr;
}
PFN_vkVoidFunction VKAPI_CALL GetPhysical(VkInstance i, const char *name)
{
    if (auto fn = physicalHook(name))
        return fn;
    return nextPhysical ? nextPhysical(i, name) : nullptr;
}
PFN_vkVoidFunction VKAPI_CALL GetInstanceProcAddr(VkInstance i, const char *name)
{
    EXPOSE(GetInstanceProcAddr);
    EXPOSE(CreateInstance);
    EXPOSE(CreateDevice);
    MAP(CreateXlibSurfaceKHR, CreateSurface<VkXlibSurfaceCreateInfoKHR>);
    MAP(CreateXcbSurfaceKHR, CreateSurface<VkXcbSurfaceCreateInfoKHR>);
    EXPOSE(DestroySurfaceKHR);
    if (auto fn = physicalHook(name))
        return fn;
    if (auto fn = deviceHook(name))
        return fn;
    return nextInstance ? nextInstance(i, name) : nullptr;
}
} // namespace bench

extern "C" __attribute__((visibility("default"))) VkResult VKAPI_CALL
vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface *iface)
{
    if (iface->loaderLayerInterfaceVersion < 2)
        return VK_ERROR_INITIALIZATION_FAILED;
    iface->loaderLayerInterfaceVersion = 2;
    iface->pfnGetInstanceProcAddr = bench::GetInstanceProcAddr;
    iface->pfnGetDeviceProcAddr = bench::GetDeviceProcAddr;
    iface->pfnGetPhysicalDeviceProcAddr = bench::GetPhysical;
    return VK_SUCCESS;
}
