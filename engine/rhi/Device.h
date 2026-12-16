#pragma once
#include "Vk.h"
#include "core/Types.h"
#include <functional>
#include <string>
#include <vector>

namespace hz {
class Window;

struct DeviceCaps {
    std::string name;
    u32 apiVersion = 0;
    bool discrete = false;
    bool multiDrawIndirect = false;      // un solo draw call para todo el terreno
    bool drawIndirectFirstInstance = false;
    bool geometryShader = false;         // emulacion per-vertex en per-pixel (via alternativa)
    bool fragmentBarycentric = false;    // VK_KHR_fragment_shader_barycentric: emulacion per-vertex sin geometry shader
    bool shaderInfoAMD = false;          // VK_AMD_shader_info (HZ_SHADER_STATS=1): registros y memoria por shader
    bool samplerAnisotropy = false;
    bool fillModeNonSolid = false;       // wireframe de depuracion
    bool textureCompressionBC = false;   // BC1-BC7 (texturas de superficie comprimidas)
    bool depthClamp = false;             // "pancaking" en sombras
    float maxAnisotropy = 1.0f;
    VkFormat depthFormat = VK_FORMAT_D32_SFLOAT;
    VkFormat hdrFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    u64 deviceLocalBytes = 0;
};

class Device : NonCopyable {
public:
    bool init(Window& window, bool validation);
    void shutdown();

    VkInstance instance() const { return m_instance; }
    VkPhysicalDevice physical() const { return m_physical; }
    VkDevice handle() const { return m_device; }
    VkSurfaceKHR surface() const { return m_surface; }
    VkQueue graphicsQueue() const { return m_graphicsQueue; }
    VkQueue presentQueue() const { return m_presentQueue; }
    u32 graphicsFamily() const { return m_graphicsFamily; }
    u32 presentFamily() const { return m_presentFamily; }
    VmaAllocator allocator() const { return m_allocator; }
    const DeviceCaps& caps() const { return m_caps; }

    // Ejecuta comandos de forma sincrona (solo para inicializacion / cargas puntuales)
    void immediateSubmit(const std::function<void(VkCommandBuffer)>& record);
    void setDebugName(u64 handle, VkObjectType type, const char* name);

    bool formatSupports(VkFormat format, VkFormatFeatureFlags features) const;

private:
    bool pickPhysicalDevice();
    bool createDevice();

    VkInstance m_instance = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT m_messenger = VK_NULL_HANDLE;
    VkSurfaceKHR m_surface = VK_NULL_HANDLE;
    VkPhysicalDevice m_physical = VK_NULL_HANDLE;
    VkDevice m_device = VK_NULL_HANDLE;
    VkQueue m_graphicsQueue = VK_NULL_HANDLE;
    VkQueue m_presentQueue = VK_NULL_HANDLE;
    u32 m_graphicsFamily = ~0u;
    u32 m_presentFamily = ~0u;
    VmaAllocator m_allocator = VK_NULL_HANDLE;
    VkCommandPool m_immediatePool = VK_NULL_HANDLE;
    VkFence m_immediateFence = VK_NULL_HANDLE;
    bool m_debugUtils = false;
    DeviceCaps m_caps;
};
} // namespace hz
