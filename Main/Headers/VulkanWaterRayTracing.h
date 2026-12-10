#pragma once

#define VK_NO_PROTOTYPES
#include "vulkan/vulkan_core.h"
#include <cstdint>

namespace Main::VulkanWaterRayTracing
{
    PFN_vkVoidFunction WrapProc(VkInstance instance, const char* name, PFN_vkVoidFunction address,
        PFN_vkGetInstanceProcAddr resolve);
}
