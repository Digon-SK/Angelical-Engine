#include "Device.h"
#include "platform/Window.h"
#include <SDL3/SDL_vulkan.h>  // despues de Vk.h: usa los tipos de Vulkan de volk
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <string>

namespace hz {

static constexpr u32 kMinApiVersion = VK_API_VERSION_1_2;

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
    if (loaderVersion < kMinApiVersion) {
        HZ_ERROR("Se requiere Vulkan 1.2 como minimo (loader %u.%u). Actualiza los drivers de la GPU.",
                 VK_API_VERSION_MAJOR(loaderVersion), VK_API_VERSION_MINOR(loaderVersion));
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
        if (!found) {
            HZ_ERROR("Se pidio validacion pero VK_LAYER_KHRONOS_validation no esta instalada (Vulkan SDK)");
            return false;
        }
        layers.push_back("VK_LAYER_KHRONOS_validation");
    }

    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "Angelical";
    app.pEngineName = "Angelical Engine";
    app.engineVersion = VK_MAKE_VERSION(0, 1, 0);
    app.apiVersion = kMinApiVersion;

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

// ---------------------------------------------------------------------------
//  Requisitos obligatorios de la GPU. No hay caminos alternativos: si falta algo, la GPU se descarta.
// ---------------------------------------------------------------------------
namespace {
struct FeatureReq {
    const char* name;
    VkBool32 VkPhysicalDeviceFeatures::*field;
};
constexpr FeatureReq kRequiredFeatures[] = {
    {"multiDrawIndirect", &VkPhysicalDeviceFeatures::multiDrawIndirect},          // un draw call para todo el terreno
    {"drawIndirectFirstInstance", &VkPhysicalDeviceFeatures::drawIndirectFirstInstance},
    {"samplerAnisotropy", &VkPhysicalDeviceFeatures::samplerAnisotropy},
    {"fillModeNonSolid", &VkPhysicalDeviceFeatures::fillModeNonSolid},            // wireframe de depuracion
    {"textureCompressionBC", &VkPhysicalDeviceFeatures::textureCompressionBC},    // texturas BC
    {"depthClamp", &VkPhysicalDeviceFeatures::depthClamp},                        // "pancaking" en sombras
    {"shaderClipDistance", &VkPhysicalDeviceFeatures::shaderClipDistance},        // reflejo plano del agua
};
constexpr const char* kRequiredExtensions[] = {
    VK_KHR_SWAPCHAIN_EXTENSION_NAME,
    // per-vertex emulado: el fragment shader lee los 3 vertices de su triangulo
    VK_KHR_FRAGMENT_SHADER_BARYCENTRIC_EXTENSION_NAME,
};
constexpr VkFormatFeatureFlags kDepthFeatures = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
constexpr VkFormatFeatureFlags kHdrFeatures = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
                                              VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT |
                                              VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT;

bool formatHas(VkPhysicalDevice pd, VkFormat format, VkFormatFeatureFlags features) {
    VkFormatProperties p;
    vkGetPhysicalDeviceFormatProperties(pd, format, &p);
    return (p.optimalTilingFeatures & features) == features;
}

// Lista (separada por comas) de lo que le falta a la GPU; vacia si cumple todo
std::string missingRequirements(VkPhysicalDevice pd, const VkPhysicalDeviceProperties& props) {
    std::string missing;
    auto add = [&](const std::string& what) { missing += (missing.empty() ? "" : ", ") + what; };
    if (props.apiVersion < kMinApiVersion) add("Vulkan 1.2");

    u32 extCount = 0;
    vkEnumerateDeviceExtensionProperties(pd, nullptr, &extCount, nullptr);
    std::vector<VkExtensionProperties> exts(extCount);
    vkEnumerateDeviceExtensionProperties(pd, nullptr, &extCount, exts.data());
    for (const char* req : kRequiredExtensions) {
        bool found = false;
        for (auto& e : exts)
            if (std::strcmp(e.extensionName, req) == 0) found = true;
        if (!found) add(req);
    }

    VkPhysicalDeviceFeatures features;
    vkGetPhysicalDeviceFeatures(pd, &features);
    for (const FeatureReq& f : kRequiredFeatures)
        if (!(features.*f.field)) add(f.name);
    VkPhysicalDeviceFragmentShaderBarycentricFeaturesKHR bary{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_BARYCENTRIC_FEATURES_KHR};
    VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    f2.pNext = &bary;
    vkGetPhysicalDeviceFeatures2(pd, &f2);
    if (!bary.fragmentShaderBarycentric) add("fragmentShaderBarycentric");

    if (!formatHas(pd, VK_FORMAT_D32_SFLOAT, kDepthFeatures)) add("D32_SFLOAT");
    if (!formatHas(pd, VK_FORMAT_B10G11R11_UFLOAT_PACK32, kHdrFeatures)) add("B10G11R11_UFLOAT");
    return missing;
}
} // namespace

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
        const std::string missing = missingRequirements(pd, props);
        if (!missing.empty()) {
            HZ_WARN("GPU descartada: %s (falta: %s)", props.deviceName, missing.c_str());
            continue;
        }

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
        if (gfx == ~0u || present == ~0u) {
            HZ_WARN("GPU descartada: %s (falta: cola grafica con presentacion)", props.deviceName);
            continue;
        }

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
        HZ_ERROR("Ninguna GPU cumple los requisitos del motor (mira las GPUs descartadas arriba)");
        return false;
    }
    HZ_INFO("GPU: %s (Vulkan %u.%u, %llu MB VRAM)", m_caps.name.c_str(), VK_API_VERSION_MAJOR(m_caps.apiVersion),
            VK_API_VERSION_MINOR(m_caps.apiVersion), (unsigned long long)(m_caps.deviceLocalBytes >> 20));
    return true;
}

bool Device::formatSupports(VkFormat format, VkFormatFeatureFlags features) const {
    return formatHas(m_physical, format, features);
}

bool Device::createDevice() {
    VkPhysicalDeviceFeatures2 features2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    for (const FeatureReq& f : kRequiredFeatures) features2.features.*f.field = VK_TRUE;
    VkPhysicalDeviceFragmentShaderBarycentricFeaturesKHR bary{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_BARYCENTRIC_FEATURES_KHR};
    bary.fragmentShaderBarycentric = VK_TRUE;
    features2.pNext = &bary;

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

    std::vector<const char*> exts(std::begin(kRequiredExtensions), std::end(kRequiredExtensions));
    if (std::getenv("HZ_SHADER_STATS")) {  // estadisticas de los shaders compilados (solo para medir)
        u32 extCount = 0;
        vkEnumerateDeviceExtensionProperties(m_physical, nullptr, &extCount, nullptr);
        std::vector<VkExtensionProperties> available(extCount);
        vkEnumerateDeviceExtensionProperties(m_physical, nullptr, &extCount, available.data());
        for (auto& e : available)
            if (std::strcmp(e.extensionName, VK_AMD_SHADER_INFO_EXTENSION_NAME) == 0) {
                exts.push_back(VK_AMD_SHADER_INFO_EXTENSION_NAME);
                m_caps.shaderInfoAMD = true;
            }
    }

    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.pNext = &features2;
    dci.queueCreateInfoCount = queueCount;
    dci.pQueueCreateInfos = queues;
    dci.enabledExtensionCount = u32(exts.size());
    dci.ppEnabledExtensionNames = exts.data();
    VK_CHECK(vkCreateDevice(m_physical, &dci, nullptr, &m_device));
    volkLoadDevice(m_device);
    vkGetDeviceQueue(m_device, m_graphicsFamily, 0, &m_graphicsQueue);
    vkGetDeviceQueue(m_device, m_presentFamily, 0, &m_presentQueue);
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
