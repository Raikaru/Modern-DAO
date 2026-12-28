#include "renderer.h"

#include <vulkan/vulkan.h>
#ifdef DAO_SDL
#include <SDL.h>
#include <SDL_vulkan.h>
#endif
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <utility>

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

struct Buffer {
    VkBuffer handle{};
    VkDeviceMemory memory{};
};
struct Surface {
    VkImage image{};
    VkDeviceMemory memory{};
    VkImageView view{};
};

void transition(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to,
                VkPipelineStageFlags before, VkPipelineStageFlags after,
                VkAccessFlags src, VkAccessFlags dest) {
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.oldLayout = from;
    barrier.newLayout = to;
    barrier.srcAccessMask = src;
    barrier.dstAccessMask = dest;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = colorRange;
    vkCmdPipelineBarrier(cmd, before, after, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

std::size_t bytes(std::uint32_t width, std::uint32_t height) {
    require(width && height && width <= 16384 && height <= 16384, "Invalid image dimensions");
    return std::size_t(width) * height * 4;
}

} // namespace

struct Renderer::Impl {
    VkInstance instance{};
    VkSurfaceKHR surface{};
    VkPhysicalDevice physical{};
    VkPhysicalDeviceProperties properties{};
    VkPhysicalDeviceMemoryProperties memory{};
    std::uint32_t family{};
    VkDevice device{};
    VkQueue queue{};
    VkCommandPool pool{};
    VkCommandBuffer cmd{};
    VkRenderPass pass{};
    VkDescriptorSetLayout sets{};
    VkPipelineLayout layout{};
    VkPipeline pipeline{};
    VkSampler sampler{};
    VkExtent2D extent{};
    VkFramebuffer framebuffer{};
    Surface color{}, depth{};
    Buffer pixels{}, vertex{}, index{};
    std::size_t indexCount{};
    VkDescriptorPool descriptors{};
    std::vector<Surface> images;
    std::vector<VkDescriptorSet> textures;
    VkSwapchainKHR chain{};
    VkExtent2D presentSize{};
    std::vector<VkImage> windows;
    VkSemaphore acquired{}, ready{};

    ~Impl() {
        if (device) {
            vkDeviceWaitIdle(device);
            freeScene();
            freeTargets();
            vkDestroySampler(device, sampler, nullptr);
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

    void init(SDL_Window *window) {
        std::vector<const char *> extensions;
#ifdef DAO_SDL
        if (window) {
            unsigned count = 0;
            if (!SDL_Vulkan_GetInstanceExtensions(window, &count, nullptr))
                throw std::runtime_error(SDL_GetError());
            extensions.resize(count);
            if (!SDL_Vulkan_GetInstanceExtensions(window, &count, extensions.data()))
                throw std::runtime_error(SDL_GetError());
        }
#else
        require(!window, "This build only supports headless rendering");
#endif
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = "Modern DAO";
        app.apiVersion = VK_API_VERSION_1_1;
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
        const char *swap = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
        VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        di.queueCreateInfoCount = 1;
        di.pQueueCreateInfos = &queueInfo;
        di.enabledExtensionCount = window ? 1 : 0;
        di.ppEnabledExtensionNames = &swap;
        check(vkCreateDevice(physical, &di, nullptr, &device), "vkCreateDevice");
        vkGetDeviceQueue(device, family, 0, &queue);
        VkCommandPoolCreateInfo cp{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        cp.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        cp.queueFamilyIndex = family;
        check(vkCreateCommandPool(device, &cp, nullptr, &pool), "vkCreateCommandPool");
        VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ca.commandPool = pool;
        ca.commandBufferCount = 1;
        ca.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        check(vkAllocateCommandBuffers(device, &ca, &cmd), "vkAllocateCommandBuffers");
        makePipeline();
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
                }
            }
        }
        require(physical, "No compatible Vulkan 1.1 graphics device");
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

    void makeBuffer(Buffer &b, VkDeviceSize size, VkBufferUsageFlags usage, const void *data = nullptr) {
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = size;
        info.usage = usage;
        check(vkCreateBuffer(device, &info, nullptr, &b.handle), "vkCreateBuffer");
        VkMemoryRequirements needs;
        vkGetBufferMemoryRequirements(device, b.handle, &needs);
        b.memory = allocate(needs, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        check(vkBindBufferMemory(device, b.handle, b.memory, 0), "vkBindBufferMemory");
        if (data) {
            void *ptr = nullptr;
            check(vkMapMemory(device, b.memory, 0, size, 0, &ptr), "vkMapMemory");
            std::memcpy(ptr, data, size);
            vkUnmapMemory(device, b.memory);
        }
    }

    void makeImage(Surface &s, VkExtent2D size, VkFormat format, VkImageUsageFlags usage) {
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = format;
        info.extent = {size.width, size.height, 1};
        info.mipLevels = info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = usage;
        check(vkCreateImage(device, &info, nullptr, &s.image), "vkCreateImage");
        VkMemoryRequirements needs;
        vkGetImageMemoryRequirements(device, s.image, &needs);
        s.memory = allocate(needs, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        check(vkBindImageMemory(device, s.image, s.memory, 0), "vkBindImageMemory");
        VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        v.image = s.image;
        v.viewType = VK_IMAGE_VIEW_TYPE_2D;
        v.format = format;
        v.subresourceRange = colorRange;
        if (format == depthFormat)
            v.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        check(vkCreateImageView(device, &v, nullptr, &s.view), "vkCreateImageView");
    }

    void release(Buffer &b) {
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
        vkDestroyFramebuffer(device, framebuffer, nullptr);
        framebuffer = {};
        release(color);
        release(depth);
        release(pixels);
        if (surface) {
            vkDestroySemaphore(device, acquired, nullptr);
            vkDestroySemaphore(device, ready, nullptr);
            vkDestroySwapchainKHR(device, chain, nullptr);
            acquired = ready = {};
            chain = {};
            windows.clear();
        }
    }

    void begin() {
        check(vkResetCommandBuffer(cmd, 0), "vkResetCommandBuffer");
        VkCommandBufferBeginInfo start{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        start.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check(vkBeginCommandBuffer(cmd, &start), "vkBeginCommandBuffer");
    }

    void submit(bool present) {
        check(vkEndCommandBuffer(cmd), "vkEndCommandBuffer");
        VkSubmitInfo sub{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        sub.commandBufferCount = 1;
        sub.pCommandBuffers = &cmd;
        VkPipelineStageFlags stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        if (present) {
            sub.waitSemaphoreCount = sub.signalSemaphoreCount = 1;
            sub.pWaitSemaphores = &acquired;
            sub.pWaitDstStageMask = &stage;
            sub.pSignalSemaphores = &ready;
        }
        check(vkQueueSubmit(queue, 1, &sub, VK_NULL_HANDLE), "vkQueueSubmit");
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
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    check(vkCreateSampler(device, &si, nullptr, &sampler), "vkCreateSampler");
    VkDescriptorSetLayoutBinding binding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                                         VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo di{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    di.bindingCount = 1;
    di.pBindings = &binding;
    check(vkCreateDescriptorSetLayout(device, &di, nullptr, &sets), "vkCreateDescriptorSetLayout");
    static_assert(sizeof(Transform) == 128 && offsetof(Transform, tint) == 112);
    VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(Transform)};
    VkPipelineLayoutCreateInfo pi{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    const VkDescriptorSetLayout layers[]{sets, sets, sets, sets};
    pi.setLayoutCount = 4;
    pi.pSetLayouts = layers;
    pi.pushConstantRangeCount = 1;
    pi.pPushConstantRanges = &range;
    check(vkCreatePipelineLayout(device, &pi, nullptr, &layout), "vkCreatePipelineLayout");

    VkVertexInputBindingDescription stream{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attrs[] = {
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, x)},
        {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, u)},
        {2, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, nx)},
        {3, 0, VK_FORMAT_R8G8B8A8_UNORM, offsetof(Vertex, rgba)},
        {4, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, lightU)}
    };
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vi.vertexBindingDescriptionCount = 1;
    vi.pVertexBindingDescriptions = &stream;
    vi.vertexAttributeDescriptionCount = 5;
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
        check(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipe, nullptr, &pipeline),
              "vkCreateGraphicsPipelines");
    } catch (...) {
        releaseModules();
        throw;
    }
    releaseModules();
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
    sw.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    sw.clipped = VK_TRUE;
    check(vkCreateSwapchainKHR(device, &sw, nullptr, &chain), "vkCreateSwapchainKHR");
    check(vkGetSwapchainImagesKHR(device, chain, &count, nullptr), "Swapchain image count");
    windows.resize(count);
    check(vkGetSwapchainImagesKHR(device, chain, &count, windows.data()), "Swapchain images");
    VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    check(vkCreateSemaphore(device, &si, nullptr, &acquired), "Acquire semaphore");
    check(vkCreateSemaphore(device, &si, nullptr, &ready), "Present semaphore");
}

void Renderer::Impl::resize(std::uint32_t width, std::uint32_t height) {
    bytes(width, height);
    check(vkDeviceWaitIdle(device), "Resize");
    freeTargets();
    extent = {width, height};
    if (surface)
        swapchain();
    makeImage(color, extent, colorFormat, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    makeImage(depth, extent, depthFormat, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
    VkImageView views[]{color.view, depth.view};
    VkFramebufferCreateInfo info{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    info.renderPass = pass;
    info.attachmentCount = 2;
    info.pAttachments = views;
    info.width = width;
    info.height = height;
    info.layers = 1;
    check(vkCreateFramebuffer(device, &info, nullptr, &framebuffer), "vkCreateFramebuffer");
}

void Renderer::Impl::upload(const Geometry &g) {
    require(!g.vertices.empty() && !g.indices.empty() && !g.textures.empty(), "Incomplete scene");
    require(g.textures.size() <= 2048 && g.indices.size() <= UINT32_MAX, "Scene exceeds resource limits");
    for (auto i : g.indices)
        require(i < g.vertices.size(), "Index outside vertex stream");
    for (const auto &t : g.textures)
        require(bytes(t.width, t.height) == t.rgba.size(), "Invalid RGBA texture");

    check(vkDeviceWaitIdle(device), "Upload");
    freeScene();
    makeBuffer(vertex, g.vertices.size() * sizeof(Vertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, g.vertices.data());
    makeBuffer(index, g.indices.size() * sizeof(std::uint32_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT, g.indices.data());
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

    // Bound transient staging memory when importing a large level.
    constexpr std::size_t batchLimit = 32 * 1024 * 1024;
    for (std::uint32_t first = 0; first < count;) {
        std::uint32_t end = first;
        std::vector<std::uint8_t> data;
        while (end < count && (end == first || data.size() + g.textures[end].rgba.size() <= batchLimit)) {
            const auto &src = g.textures[end++].rgba;
            data.insert(data.end(), src.begin(), src.end());
        }
        Buffer staging{};
        try {
            makeBuffer(staging, data.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, data.data());
            begin();
            VkDeviceSize offset = 0;
            for (auto i = first; i < end; ++i) {
                const auto &src = g.textures[i];
                auto &dst = images[i];
                makeImage(dst, {src.width, src.height}, colorFormat,
                          VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
                transition(cmd, dst.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                           0, VK_ACCESS_TRANSFER_WRITE_BIT);
                VkBufferImageCopy cp{};
                cp.bufferOffset = offset;
                cp.imageSubresource = colorLayers;
                cp.imageExtent = {src.width, src.height, 1};
                vkCmdCopyBufferToImage(cmd, staging.handle, dst.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cp);
                offset += src.rgba.size();
                transition(cmd, dst.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                           VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                           VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
                VkDescriptorImageInfo img{sampler, dst.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
                VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                write.dstSet = textures[i];
                write.descriptorCount = 1;
                write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                write.pImageInfo = &img;
                vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
            }
            submit(false);
            check(vkQueueWaitIdle(queue), "Texture upload");
        } catch (...) {
            release(staging);
            throw;
        }
        release(staging);
        first = end;
    }
    indexCount = g.indices.size();
}

bool Renderer::Impl::draw(const Frame &frame, Image *output) {
    for (const auto &d : frame.draws) {
        require(d.first <= indexCount && d.count <= indexCount - d.first &&
                d.count && d.count % 3 == 0, "Draw outside triangle stream");
        require(d.texture < textures.size(), "Draw references a missing texture");
        for (auto id : d.maps)
            require(id < textures.size(), "Draw references a missing material map");
    }
    const auto length = bytes(extent.width, extent.height);
    if (output && !pixels.handle)
        makeBuffer(pixels, length, VK_BUFFER_USAGE_TRANSFER_DST_BIT);

    std::uint32_t next = 0;
    bool valid = true;
    if (surface) {
        auto result = vkAcquireNextImageKHR(device, chain, UINT64_MAX, acquired, VK_NULL_HANDLE, &next);
        if (result == VK_ERROR_OUT_OF_DATE_KHR)
            return false;
        if (result == VK_SUBOPTIMAL_KHR)
            valid = false;
        else
            check(result, "Acquire swapchain image");
    }
    begin();
    VkClearValue clear[2]{};
    std::copy(frame.clear.begin(), frame.clear.end(), clear[0].color.float32);
    clear[1].depthStencil.depth = 1.0f;
    VkRenderPassBeginInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    rp.renderPass = pass;
    rp.framebuffer = framebuffer;
    rp.renderArea.extent = extent;
    rp.clearValueCount = 2;
    rp.pClearValues = clear;
    vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    VkViewport viewport{0, 0, float(extent.width), float(extent.height), 0, 1};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &rp.renderArea);
    if (!frame.draws.empty()) {
        VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(cmd, 0, 1, &vertex.handle, &offset);
        vkCmdBindIndexBuffer(cmd, index.handle, 0, VK_INDEX_TYPE_UINT32);
    }
    std::array<VkDescriptorSet, 4> last{};
    for (const auto &d : frame.draws) {
        const std::array<VkDescriptorSet, 4> layers{textures[d.texture], textures[d.maps[0]],
                                                    textures[d.maps[1]], textures[d.maps[2]]};
        if (layers != last) {
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout,
                                    0, 4, layers.data(), 0, nullptr);
            last = layers;
        }
        vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(Transform), &d.transform);
        vkCmdDrawIndexed(cmd, d.count, 1, d.first, 0, 0);
    }
    vkCmdEndRenderPass(cmd);
    if (output) {
        VkBufferImageCopy copy{};
        copy.imageSubresource = colorLayers;
        copy.imageExtent = {extent.width, extent.height, 1};
        vkCmdCopyImageToBuffer(cmd, color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, pixels.handle, 1, &copy);
        VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0,
                             1, &barrier, 0, nullptr, 0, nullptr);
    }
    if (surface) {
        // Chain the acquire semaphore's TRANSFER wait to the layout change.
        // TOP_OF_PIPE could run the transition before presentation finished.
        transition(cmd, windows[next], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkImageBlit blit{};
        blit.srcSubresource = blit.dstSubresource = colorLayers;
        blit.srcOffsets[1] = {int(extent.width), int(extent.height), 1};
        blit.dstOffsets[1] = {int(presentSize.width), int(presentSize.height), 1};
        vkCmdBlitImage(cmd, color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, windows[next],
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
        transition(cmd, windows[next], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, 0);
    }
    submit(surface != VK_NULL_HANDLE);
    if (surface) {
        VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        pi.waitSemaphoreCount = 1;
        pi.pWaitSemaphores = &ready;
        pi.swapchainCount = 1;
        pi.pSwapchains = &chain;
        pi.pImageIndices = &next;
        auto result = vkQueuePresentKHR(queue, &pi);
        if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR)
            valid = false;
        else
            check(result, "Present frame");
    }
    // The command buffer, color and depth targets are reused every frame.
    check(vkQueueWaitIdle(queue), "Frame complete");
    if (output) {
        output->width = extent.width;
        output->height = extent.height;
        output->rgba.resize(length);
        void *data = nullptr;
        check(vkMapMemory(device, pixels.memory, 0, length, 0, &data), "Map frame");
        std::memcpy(output->rgba.data(), data, length);
        vkUnmapMemory(device, pixels.memory);
    }
    return valid;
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
void Renderer::upload(const Geometry &geometry) { p->upload(geometry); }
bool Renderer::render(const Frame &frame, Image *output) { return p->draw(frame, output); }
void Renderer::resize(std::uint32_t w, std::uint32_t h) { p->resize(w, h); }

} // namespace dao::gfx
