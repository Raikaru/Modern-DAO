#pragma once
#include "renderer.h"
#include <vulkan/vulkan.h>

namespace dao::gfx {

// The campaign records its own shader passes and attachments. It shares
// the scene renderer's adapter, command slots, fences and presentation code.
class VulkanFrames {
public:
    VulkanFrames(std::uint32_t width, std::uint32_t height, SDL_Window *window, bool vsync);
    ~VulkanFrames();
    VulkanFrames(const VulkanFrames &) = delete;
    VulkanFrames &operator=(const VulkanFrames &) = delete;
    VkDevice device() const;
    VkPhysicalDevice physical() const;
    VkPhysicalDeviceProperties properties() const;
    VkPhysicalDeviceFeatures features() const;
    PFN_vkCmdPushDescriptorSetKHR pushDescriptors() const;
    VkDeviceMemory allocate(VkMemoryRequirements requirements, VkMemoryPropertyFlags flags) const;

    // The previous submission for this index is complete after begin().
    struct Recording { VkCommandBuffer commands; unsigned index; };
    Recording begin();
    // Image must already be TRANSFER_SRC_OPTIMAL. Acquiring late lets the
    // game load assets and perform readbacks without holding a window image.
    void present(VkImage image, VkExtent2D size);
    // For CPU readback only. Normal frames return before GPU completion.
    void flush();
    void drain();
    void resize(std::uint32_t width, std::uint32_t height, bool vsync);
    static VkPresentModeKHR selectPresentMode(bool vsync, const std::vector<VkPresentModeKHR> &modes);
private:
    std::unique_ptr<Renderer::Impl> p;
    bool recording = false;
};

} // namespace dao::gfx
