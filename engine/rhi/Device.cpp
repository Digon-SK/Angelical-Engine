#include "Device.h"
#include "platform/Window.h"
#include <SDL3/SDL_vulkan.h>  // despues de Vk.h: usa los tipos de Vulkan de volk
#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace hz {

static VKAPI_ATTR VkBool32 VKAPI_CALL debugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                    VkDebugUtilsMessageTypeFlagsEXT,
                                                    const VkDebugUtilsMessengerCallbackDataEXT* data, void*) {
    if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) HZ_ERROR("[Vulkan] %s", data->pMessage);
    else if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) HZ_WARN("[Vulkan] %s", data->pMessage);
    return VK_FALSE;
}

bool Device::init(Window& window, bool validation) {
    if (volkInitialize() != VK_SUCCESS) {
        HZ_ERROR("No se encontro el loader de Vulkan (vulkan-1.dll). Actualiza los drivers de la GPU.");
        return false;
    }
    u32 loaderVersion = VK_API_VERSION_1_0;
    if (vkEnumerateInstanceVersion) vkEnumerateInstanceVersion(&loaderVersion);
    if (loaderVersion < VK_API_VERSION_1_1) {
        HZ_ERROR("Se requiere Vulkan 1.1 como minimo");
        return false;
    }

    // --- Extensiones y capas de instancia
    Uint32 sdlCount = 0;
    const char* const* sdlExt = SDL_Vulkan_GetInstanceExtensions(&sdlCount);
    if (!sdlExt) {
        HZ_ERROR("SDL_Vulkan_GetInstanceExtensions: %s", SDL_GetError());
        return false;
    }
    std::vector<const char*> extensions(sdlExt, sdlExt + sdlCount);

    u32 extCount = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &extCount, nullptr);
    std::vector<VkExtensionProperties> available(extCount);
    vkEnumerateInstanceExtensionProperties(nullptr, &extCount, available.data());
    auto hasExt = [&](const char* name) {
        for (auto& e : available)
            if (std::strcmp(e.extensionName, name) == 0) return true;
        return false;
    };
    m_debugUtils = hasExt(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    if (m_debugUtils) extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);

    std::vector<const char*> layers;
    if (validation) {
        u32 layerCount = 0;
        vkEnumerateInstanceLayerProperties(&layerCount, nullptr);
        std::vector<VkLayerProperties> props(layerCount);
        vkEnumerateInstanceLayerProperties(&layerCount, props.data());
        bool found = false;
        for (auto& l : props)
            if (std::strcmp(l.layerName, "VK_LAYER_KHRONOS_validation") == 0) found = true;
        if (found) layers.push_back("VK_LAYER_KHRONOS_validation");
        else HZ_WARN("Capa de validacion no disponible (instala el Vulkan SDK para usarla)");
    }

    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "Angelical";
    app.pEngineName = "Angelical Engine";
    app.engineVersion = VK_MAKE_VERSION(0, 1, 0);
    app.apiVersion = loaderVersion >= VK_API_VERSION_1_2 ? VK_API_VERSION_1_2 : VK_API_VERSION_1_1;

    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    ici.enabledExtensionCount = u32(extensions.size());
    ici.ppEnabledExtensionNames = extensions.data();
    ici.enabledLayerCount = u32(layers.size());
    ici.ppEnabledLayerNames = layers.data();
    VK_CHECK(vkCreateInstance(&ici, nullptr, &m_instance));
    volkLoadInstance(m_instance);

    if (m_debugUtils && !layers.empty()) {
        VkDebugUtilsMessengerCreateInfoEXT dci{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
        dci.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        dci.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                          VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
        dci.pfnUserCallback = debugCallback;
        vkCreateDebugUtilsMessengerEXT(m_instance, &dci, nullptr, &m_messenger);
    }

    if (!SDL_Vulkan_CreateSurface(window.handle(), m_instance, nullptr, &m_surface)) {
        HZ_ERROR("SDL_Vulkan_CreateSurface: %s", SDL_GetError());
        return false;
    }
    if (!pickPhysicalDevice()) return false;
    if (!createDevice()) return false;

    VmaVulkanFunctions funcs{};
    funcs.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
    funcs.vkGetDeviceProcAddr = vkGetDeviceProcAddr;
    VmaAllocatorCreateInfo aci{};
    aci.instance = m_instance;
    aci.physicalDevice = m_physical;
    aci.device = m_device;
    aci.vulkanApiVersion = app.apiVersion;
    aci.pVulkanFunctions = &funcs;
    VK_CHECK(vmaCreateAllocator(&aci, &m_allocator));

    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT | VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    pci.queueFamilyIndex = m_graphicsFamily;
    VK_CHECK(vkCreateCommandPool(m_device, &pci, nullptr, &m_immediatePool));
    VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VK_CHECK(vkCreateFence(m_device, &fci, nullptr, &m_immediateFence));
    return true;
}

bool Device::pickPhysicalDevice() {
    u32 count = 0;
    vkEnumeratePhysicalDevices(m_instance, &count, nullptr);
    if (count == 0) {
        HZ_ERROR("No hay GPUs con soporte Vulkan");
        return false;
    }
    std::vector<VkPhysicalDevice> devices(count);
    vkEnumeratePhysicalDevices(m_instance, &count, devices.data());

    i64 bestScore = -1;
    for (VkPhysicalDevice pd : devices) {
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(pd, &props);
        if (props.apiVersion < VK_API_VERSION_1_1) continue;

        u32 extCount = 0;
        vkEnumerateDeviceExtensionProperties(pd, nullptr, &extCount, nullptr);
        std::vector<VkExtensionProperties> exts(extCount);
        vkEnumerateDeviceExtensionProperties(pd, nullptr, &extCount, exts.data());
        bool swapchain = false;
        for (auto& e : exts)
            if (std::strcmp(e.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0) swapchain = true;
        if (!swapchain) continue;

        u32 qCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qCount, nullptr);
        std::vector<VkQueueFamilyProperties> qprops(qCount);
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qCount, qprops.data());
        u32 gfx = ~0u, present = ~0u;
        for (u32 i = 0; i < qCount; ++i) {
            VkBool32 canPresent = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(pd, i, m_surface, &canPresent);
            bool isGfx = (qprops[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0;
            if (isGfx && canPresent) {
                gfx = present = i;
                break;
            }
            if (isGfx && gfx == ~0u) gfx = i;
            if (canPresent && present == ~0u) present = i;
        }
        if (gfx == ~0u || present == ~0u) continue;

        VkPhysicalDeviceMemoryProperties mem;
        vkGetPhysicalDeviceMemoryProperties(pd, &mem);
        u64 vram = 0;
        for (u32 i = 0; i < mem.memoryHeapCount; ++i)
            if (mem.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) vram = std::max<u64>(vram, mem.memoryHeaps[i].size);

        i64 score = 0;
        if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) score += 1'000'000;
        else if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) score += 100'000;
        score += i64(vram >> 20);
        if (score > bestScore) {
            bestScore = score;
            m_physical = pd;
            m_graphicsFamily = gfx;
            m_presentFamily = present;
            m_caps.name = props.deviceName;
            m_caps.apiVersion = props.apiVersion;
            m_caps.discrete = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
            m_caps.maxAnisotropy = props.limits.maxSamplerAnisotropy;
            m_caps.deviceLocalBytes = vram;
        }
    }
    if (!m_physical) {
        HZ_ERROR("Ninguna GPU cumple los requisitos (Vulkan 1.1 + swapchain)");
        return false;
    }
    HZ_INFO("GPU: %s (Vulkan %u.%u, %llu MB VRAM)", m_caps.name.c_str(), VK_API_VERSION_MAJOR(m_caps.apiVersion),
            VK_API_VERSION_MINOR(m_caps.apiVersion), (unsigned long long)(m_caps.deviceLocalBytes >> 20));
    return true;
}

bool Device::formatSupports(VkFormat format, VkFormatFeatureFlags features) const {
    VkFormatProperties p;
    vkGetPhysicalDeviceFormatProperties(m_physical, format, &p);
    return (p.optimalTilingFeatures & features) == features;
}

bool Device::createDevice() {
    VkPhysicalDeviceFeatures supported;
    vkGetPhysicalDeviceFeatures(m_physical, &supported);
    VkPhysicalDeviceFeatures enabled{};
    // Solo se activan caracteristicas opcionales: el motor tiene alternativas para todas.
    enabled.multiDrawIndirect = supported.multiDrawIndirect;
    enabled.drawIndirectFirstInstance = supported.drawIndirectFirstInstance;
    enabled.geometryShader = supported.geometryShader;
    enabled.samplerAnisotropy = supported.samplerAnisotropy;
    enabled.fillModeNonSolid = supported.fillModeNonSolid;
    enabled.textureCompressionBC = supported.textureCompressionBC;  // texturas BC3 (DXT5)
    enabled.depthClamp = supported.depthClamp;
    m_caps.multiDrawIndirect = supported.multiDrawIndirect;
    m_caps.drawIndirectFirstInstance = supported.drawIndirectFirstInstance;
    m_caps.geometryShader = supported.geometryShader;
    m_caps.samplerAnisotropy = supported.samplerAnisotropy;
    m_caps.fillModeNonSolid = supported.fillModeNonSolid;
    m_caps.textureCompressionBC = supported.textureCompressionBC;
    m_caps.depthClamp = supported.depthClamp;

    float priority = 1.0f;
    VkDeviceQueueCreateInfo queues[2]{};
    u32 queueCount = 1;
    queues[0] = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queues[0].queueFamilyIndex = m_graphicsFamily;
    queues[0].queueCount = 1;
    queues[0].pQueuePriorities = &priority;
    if (m_presentFamily != m_graphicsFamily) {
        queues[1] = queues[0];
        queues[1].queueFamilyIndex = m_presentFamily;
        queueCount = 2;
    }

    // Baricentricas en el fragment shader: el fragmento lee los 3 vertices de su triangulo sin
    // geometry shader (la emulacion per-vertex cuesta casi lo mismo que el per-pixel normal)
    std::vector<const char*> exts = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    VkPhysicalDeviceFragmentShaderBarycentricFeaturesKHR bary{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_BARYCENTRIC_FEATURES_KHR};
    {
        u32 extCount = 0;
        vkEnumerateDeviceExtensionProperties(m_physical, nullptr, &extCount, nullptr);
        std::vector<VkExtensionProperties> available(extCount);
        vkEnumerateDeviceExtensionProperties(m_physical, nullptr, &extCount, available.data());
        bool hasExt = false;
        for (auto& e : available) {
            if (std::strcmp(e.extensionName, VK_KHR_FRAGMENT_SHADER_BARYCENTRIC_EXTENSION_NAME) == 0) hasExt = true;
            // estadisticas de los shaders compilados (solo para medir: HZ_SHADER_STATS=1)
            if (std::strcmp(e.extensionName, VK_AMD_SHADER_INFO_EXTENSION_NAME) == 0 && std::getenv("HZ_SHADER_STATS")) {
                exts.push_back(VK_AMD_SHADER_INFO_EXTENSION_NAME);
                m_caps.shaderInfoAMD = true;
            }
        }
        if (hasExt && vkGetPhysicalDeviceFeatures2) {
            VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
            f2.pNext = &bary;
            vkGetPhysicalDeviceFeatures2(m_physical, &f2);
            if (bary.fragmentShaderBarycentric) {
                exts.push_back(VK_KHR_FRAGMENT_SHADER_BARYCENTRIC_EXTENSION_NAME);
                m_caps.fragmentBarycentric = true;
            }
        }
    }
    VkPhysicalDeviceFeatures2 features2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    features2.features = enabled;
    if (m_caps.fragmentBarycentric) {
        bary.pNext = features2.pNext;
        bary.fragmentShaderBarycentric = VK_TRUE;
        features2.pNext = &bary;
    }
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.queueCreateInfoCount = queueCount;
    dci.pQueueCreateInfos = queues;
    dci.enabledExtensionCount = u32(exts.size());
    dci.ppEnabledExtensionNames = exts.data();
    if (features2.pNext) dci.pNext = &features2;  // las caracteristicas van en la cadena pNext
    else dci.pEnabledFeatures = &enabled;
    VK_CHECK(vkCreateDevice(m_physical, &dci, nullptr, &m_device));
    volkLoadDevice(m_device);
    vkGetDeviceQueue(m_device, m_graphicsFamily, 0, &m_graphicsQueue);
    vkGetDeviceQueue(m_device, m_presentFamily, 0, &m_presentQueue);

    // Formato de profundidad: D32 float (ideal para Z invertida), con alternativa D24
    const VkFormatFeatureFlags depthFeat = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
    if (formatSupports(VK_FORMAT_D32_SFLOAT, depthFeat)) m_caps.depthFormat = VK_FORMAT_D32_SFLOAT;
    else if (formatSupports(VK_FORMAT_X8_D24_UNORM_PACK32, depthFeat)) m_caps.depthFormat = VK_FORMAT_X8_D24_UNORM_PACK32;
    else m_caps.depthFormat = VK_FORMAT_D16_UNORM;

    // HDR: B10G11R11 usa la mitad de ancho de banda que RGBA16F (clave en GPUs antiguas)
    const VkFormatFeatureFlags colorFeat = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
                                           VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT;
    if (formatSupports(VK_FORMAT_B10G11R11_UFLOAT_PACK32, colorFeat)) m_caps.hdrFormat = VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    else m_caps.hdrFormat = VK_FORMAT_R16G16B16A16_SFLOAT;

    HZ_INFO("Caracteristicas: multiDrawIndirect=%d geometryShader=%d baricentricas=%d anisotropia=%d depthClamp=%d",
            m_caps.multiDrawIndirect, m_caps.geometryShader, m_caps.fragmentBarycentric, m_caps.samplerAnisotropy, m_caps.depthClamp);
    return true;
}

void Device::immediateSubmit(const std::function<void(VkCommandBuffer)>& record) {
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = m_immediatePool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    VkCommandBuffer cmd;
    VK_CHECK(vkAllocateCommandBuffers(m_device, &ai, &cmd));
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &bi);
    record(cmd);
    vkEndCommandBuffer(cmd);
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    VK_CHECK(vkQueueSubmit(m_graphicsQueue, 1, &si, m_immediateFence));
    VK_CHECK(vkWaitForFences(m_device, 1, &m_immediateFence, VK_TRUE, UINT64_MAX));
    vkResetFences(m_device, 1, &m_immediateFence);
    vkFreeCommandBuffers(m_device, m_immediatePool, 1, &cmd);
}

void Device::setDebugName(u64 handle, VkObjectType type, const char* name) {
    if (!m_debugUtils || !vkSetDebugUtilsObjectNameEXT) return;
    VkDebugUtilsObjectNameInfoEXT info{VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT};
    info.objectType = type;
    info.objectHandle = handle;
    info.pObjectName = name;
    vkSetDebugUtilsObjectNameEXT(m_device, &info);
}

void Device::shutdown() {
    if (m_device) {
        vkDeviceWaitIdle(m_device);
        vkDestroyFence(m_device, m_immediateFence, nullptr);
        vkDestroyCommandPool(m_device, m_immediatePool, nullptr);
        vmaDestroyAllocator(m_allocator);
        vkDestroyDevice(m_device, nullptr);
    }
    if (m_surface) vkDestroySurfaceKHR(m_instance, m_surface, nullptr);
    if (m_messenger) vkDestroyDebugUtilsMessengerEXT(m_instance, m_messenger, nullptr);
    if (m_instance) vkDestroyInstance(m_instance, nullptr);
    m_device = VK_NULL_HANDLE;
    m_instance = VK_NULL_HANDLE;
}
} // namespace hz
