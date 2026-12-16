#include "Swapchain.h"
#include "Device.h"
#include <algorithm>

namespace hz {

bool Swapchain::create(Device& device, u32 width, u32 height, PresentMode mode) {
    m_device = &device;
    VkPhysicalDevice pd = device.physical();
    VkSurfaceKHR surface = device.surface();
    VkSwapchainKHR old = m_swapchain;

    VkSurfaceCapabilitiesKHR caps;
    VK_CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(pd, surface, &caps));
    if (caps.currentExtent.width != UINT32_MAX) {
        m_extent = caps.currentExtent;
    } else {
        m_extent.width = std::clamp(width, caps.minImageExtent.width, caps.maxImageExtent.width);
        m_extent.height = std::clamp(height, caps.minImageExtent.height, caps.maxImageExtent.height);
    }
    if (m_extent.width == 0 || m_extent.height == 0) return false;

    // Formato UNORM (no sRGB): la correccion gamma la hace el motor en post-proceso,
    // asi el usuario controla la curva gamma completa.
    u32 fmtCount = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(pd, surface, &fmtCount, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(fmtCount);
    vkGetPhysicalDeviceSurfaceFormatsKHR(pd, surface, &fmtCount, formats.data());
    VkSurfaceFormatKHR chosen = formats[0];
    for (auto& f : formats) {
        if ((f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) &&
            f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            chosen = f;
            break;
        }
    }
    m_format = chosen.format;

    u32 pmCount = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(pd, surface, &pmCount, nullptr);
    std::vector<VkPresentModeKHR> modes(pmCount);
    vkGetPhysicalDeviceSurfacePresentModesKHR(pd, surface, &pmCount, modes.data());
    auto has = [&](VkPresentModeKHR m) { return std::find(modes.begin(), modes.end(), m) != modes.end(); };
    VkPresentModeKHR pm = VK_PRESENT_MODE_FIFO_KHR;  // siempre disponible
    m_mode = PresentMode::VSync;
    if (mode == PresentMode::Mailbox) {
        if (has(VK_PRESENT_MODE_MAILBOX_KHR)) { pm = VK_PRESENT_MODE_MAILBOX_KHR; m_mode = mode; }
        else if (has(VK_PRESENT_MODE_IMMEDIATE_KHR)) { pm = VK_PRESENT_MODE_IMMEDIATE_KHR; m_mode = PresentMode::Immediate; }
    } else if (mode == PresentMode::Immediate) {
        if (has(VK_PRESENT_MODE_IMMEDIATE_KHR)) { pm = VK_PRESENT_MODE_IMMEDIATE_KHR; m_mode = mode; }
        else if (has(VK_PRESENT_MODE_MAILBOX_KHR)) { pm = VK_PRESENT_MODE_MAILBOX_KHR; m_mode = PresentMode::Mailbox; }
    }

    u32 imageCount = std::max(caps.minImageCount + 1, 3u);
    if (caps.maxImageCount > 0) imageCount = std::min(imageCount, caps.maxImageCount);

    VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    ci.surface = surface;
    ci.minImageCount = imageCount;
    ci.imageFormat = chosen.format;
    ci.imageColorSpace = chosen.colorSpace;
    ci.imageExtent = m_extent;
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;  // + capturas (HZ_SCREENSHOT)
    u32 families[2] = {device.graphicsFamily(), device.presentFamily()};
    if (families[0] != families[1]) {
        ci.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
        ci.queueFamilyIndexCount = 2;
        ci.pQueueFamilyIndices = families;
    } else {
        ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    }
    ci.preTransform = caps.currentTransform;
    ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    ci.presentMode = pm;
    ci.clipped = VK_TRUE;
    ci.oldSwapchain = old;
    VK_CHECK(vkCreateSwapchainKHR(device.handle(), &ci, nullptr, &m_swapchain));

    // Libera recursos de la swapchain anterior
    VkDevice dev = device.handle();
    for (auto v : m_views) vkDestroyImageView(dev, v, nullptr);
    for (auto s : m_renderFinished) vkDestroySemaphore(dev, s, nullptr);
    m_views.clear();
    m_renderFinished.clear();
    if (old) vkDestroySwapchainKHR(dev, old, nullptr);

    u32 count = 0;
    vkGetSwapchainImagesKHR(dev, m_swapchain, &count, nullptr);
    m_images.resize(count);
    vkGetSwapchainImagesKHR(dev, m_swapchain, &count, m_images.data());
    m_views.resize(count);
    m_renderFinished.resize(count);
    for (u32 i = 0; i < count; ++i) {
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = m_images[i];
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = m_format;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VK_CHECK(vkCreateImageView(dev, &vi, nullptr, &m_views[i]));
        VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VK_CHECK(vkCreateSemaphore(dev, &si, nullptr, &m_renderFinished[i]));
    }
    static const char* names[] = {"VSync (FIFO)", "Mailbox", "Immediate"};
    HZ_INFO("Swapchain %ux%u, %u imagenes, modo %s", m_extent.width, m_extent.height, count, names[int(m_mode)]);
    return true;
}

void Swapchain::destroy() {
    if (!m_device) return;
    VkDevice dev = m_device->handle();
    for (auto v : m_views) vkDestroyImageView(dev, v, nullptr);
    for (auto s : m_renderFinished) vkDestroySemaphore(dev, s, nullptr);
    if (m_swapchain) vkDestroySwapchainKHR(dev, m_swapchain, nullptr);
    m_views.clear();
    m_renderFinished.clear();
    m_images.clear();
    m_swapchain = VK_NULL_HANDLE;
}

bool Swapchain::acquire(VkSemaphore signal, u32& imageIndex) {
    VkResult r = vkAcquireNextImageKHR(m_device->handle(), m_swapchain, UINT64_MAX, signal, VK_NULL_HANDLE, &imageIndex);
    if (r == VK_ERROR_OUT_OF_DATE_KHR) return false;
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) VK_CHECK(r);
    return true;
}

bool Swapchain::present(VkSemaphore wait, u32 imageIndex) {
    VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &wait;
    pi.swapchainCount = 1;
    pi.pSwapchains = &m_swapchain;
    pi.pImageIndices = &imageIndex;
    VkResult r = vkQueuePresentKHR(m_device->presentQueue(), &pi);
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) return false;
    VK_CHECK(r);
    return true;
}
} // namespace hz
