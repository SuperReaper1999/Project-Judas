#pragma once
#include <algorithm>
#include <cstdint>
#include <vulkan/vulkan.h>

namespace JudasVulkan::detail {
inline VkExtent2D SurfaceExtent(const VkSurfaceCapabilitiesKHR &caps, int width, int height) {
    VkExtent2D extent = caps.currentExtent;
    if (extent.width == UINT32_MAX) extent = {std::uint32_t(width), std::uint32_t(height)};
    extent.width = std::clamp(extent.width, caps.minImageExtent.width, caps.maxImageExtent.width);
    extent.height = std::clamp(extent.height, caps.minImageExtent.height, caps.maxImageExtent.height);
    return extent;
}

// SDL can retain the requested size while the window manager constrains
// the native surface. Compare against the extent creation would actually use.
// Dirty, out-of-date and suboptimal chains still follow the normal rebuild path.
template<class Query>
bool SurfaceExtentChanged(VkExtent2D current, int width, int height, Query query) {
    if (current.width == std::uint32_t(width) && current.height == std::uint32_t(height))
        return false;
    VkSurfaceCapabilitiesKHR caps{};
    if (query(caps) != VK_SUCCESS)
        return true;
    const auto extent = SurfaceExtent(caps, width, height);
    return extent.width != current.width || extent.height != current.height;
}

} // namespace JudasVulkan::detail
