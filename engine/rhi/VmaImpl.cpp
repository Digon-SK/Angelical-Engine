// Implementacion de Vulkan Memory Allocator usando punteros cargados por volk
#define VMA_IMPLEMENTATION
#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 1
#if defined(_MSC_VER)
#pragma warning(push, 0)
#pragma warning(disable : 4189 4127 4324 4100)
#endif
#include "Vk.h"
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

const char* vkResultString(VkResult r) {
    switch (r) {
#define C(x) case x: return #x;
        C(VK_SUCCESS) C(VK_NOT_READY) C(VK_TIMEOUT) C(VK_INCOMPLETE) C(VK_ERROR_OUT_OF_HOST_MEMORY)
        C(VK_ERROR_OUT_OF_DEVICE_MEMORY) C(VK_ERROR_INITIALIZATION_FAILED) C(VK_ERROR_DEVICE_LOST)
        C(VK_ERROR_MEMORY_MAP_FAILED) C(VK_ERROR_LAYER_NOT_PRESENT) C(VK_ERROR_EXTENSION_NOT_PRESENT)
        C(VK_ERROR_FEATURE_NOT_PRESENT) C(VK_ERROR_INCOMPATIBLE_DRIVER) C(VK_ERROR_TOO_MANY_OBJECTS)
        C(VK_ERROR_FORMAT_NOT_SUPPORTED) C(VK_ERROR_SURFACE_LOST_KHR) C(VK_SUBOPTIMAL_KHR)
        C(VK_ERROR_OUT_OF_DATE_KHR) C(VK_ERROR_NATIVE_WINDOW_IN_USE_KHR) C(VK_ERROR_OUT_OF_POOL_MEMORY)
        C(VK_ERROR_FRAGMENTED_POOL)
#undef C
    default: return "VK_ERROR_DESCONOCIDO";
    }
}
