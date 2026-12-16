#pragma once
#include "Vk.h"
#include "core/Types.h"
#include <vector>

namespace hz {
class Device;

enum class PresentMode { VSync, Mailbox, Immediate };

class Swapchain : NonCopyable {
public:
    bool create(Device& device, u32 width, u32 height, PresentMode mode);
    void destroy();

    // Devuelve false si hay que recrear (ventana redimensionada / swapchain obsoleta)
    bool acquire(VkSemaphore signal, u32& imageIndex);
    bool present(VkSemaphore wait, u32 imageIndex);

    VkSwapchainKHR handle() const { return m_swapchain; }
    VkFormat format() const { return m_format; }
    VkExtent2D extent() const { return m_extent; }
    u32 imageCount() const { return u32(m_images.size()); }
    VkImage image(u32 i) const { return m_images[i]; }
    VkImageView view(u32 i) const { return m_views[i]; }
    VkSemaphore renderFinished(u32 i) const { return m_renderFinished[i]; }
    PresentMode presentMode() const { return m_mode; }

private:
    Device* m_device = nullptr;
    VkSwapchainKHR m_swapchain = VK_NULL_HANDLE;
    VkFormat m_format = VK_FORMAT_UNDEFINED;
    VkExtent2D m_extent{};
    PresentMode m_mode = PresentMode::VSync;
    std::vector<VkImage> m_images;
    std::vector<VkImageView> m_views;
    std::vector<VkSemaphore> m_renderFinished;  // uno por imagen (evita reuso inseguro)
};
} // namespace hz
