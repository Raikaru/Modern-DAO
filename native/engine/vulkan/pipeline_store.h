#pragma once
#include <vulkan/vulkan.h>
#include <cstddef>
#include <vector>

namespace dao::gfx::game::store {
using Blob = std::vector<unsigned char>;
constexpr std::size_t limit = 64 * 1024 * 1024;

// The driver owns the opaque body. A cache miss must never prevent startup.
Blob load(const VkPhysicalDeviceProperties &) noexcept;
bool save(const VkPhysicalDeviceProperties &, const Blob &) noexcept;
} // namespace dao::gfx::game::store
