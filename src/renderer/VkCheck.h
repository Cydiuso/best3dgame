#pragma once

#include <vulkan/vulkan.h>

#include "core/Log.h"

#define VK_CHECK(expr)                                                              \
    do {                                                                            \
        VkResult r_ = (expr);                                                       \
        if (r_ != VK_SUCCESS) fatal("{}\nVkResult = {}", #expr, (int)r_);           \
    } while (0)
