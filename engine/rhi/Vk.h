#pragma once
#include <volk.h>
#include <vk_mem_alloc.h>
#include "core/Log.h"

const char* vkResultString(VkResult r);

#define VK_CHECK(expr)                                                                          \
    do {                                                                                        \
        VkResult _r = (expr);                                                                   \
        if (_r != VK_SUCCESS) {                                                                 \
            HZ_FATAL("Vulkan: %s fallo con %s (%s:%d)", #expr, vkResultString(_r), __FILE__,  \
                     __LINE__);                                                                 \
        }                                                                                       \
    } while (0)
