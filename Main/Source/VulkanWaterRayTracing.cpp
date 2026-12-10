#include "../Headers/VulkanWaterRayTracing.h"
#include "../../Headers/Logger.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

namespace
{
    template<typename T>
    const T* FindStructure(const void* chain, VkStructureType type)
    {
        for (auto* node = static_cast<const VkBaseInStructure*>(chain); node; node = node->pNext)
            if (node->sType == type)
                return reinterpret_cast<const T*>(node);
        return nullptr;
    }

    struct DeviceDispatch
    {
        PFN_vkCreateDevice create = nullptr;
        PFN_vkGetPhysicalDeviceFeatures2 getFeatures = nullptr;
        PFN_vkEnumerateDeviceExtensionProperties enumerateExtensions = nullptr;
        std::uint32_t instanceApi = VK_API_VERSION_1_0;
    };

    enum class Backend { None, InlineRayQuery, NvidiaPipeline };

    struct RayTracingDeviceInfo
    {
        VkDeviceCreateInfo info;
        std::vector<const char*> extensions;
        VkPhysicalDeviceBufferDeviceAddressFeatures address{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES, nullptr, VK_TRUE };
        VkPhysicalDeviceAccelerationStructureFeaturesKHR acceleration{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, nullptr, VK_TRUE };
        VkPhysicalDeviceRayQueryFeaturesKHR query{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR, nullptr, VK_TRUE };

        template<typename T>
        void Prepend(T& feature)
        {
            feature.pNext = const_cast<void*>(info.pNext);
            info.pNext = &feature;
        }
    };

    bool HasExtension(const VkDeviceCreateInfo& info, const char* name)
    {
        for (std::uint32_t i = 0; i < info.enabledExtensionCount; ++i)
            if (std::strcmp(info.ppEnabledExtensionNames[i], name) == 0)
                return true;
        return false;
    }

    Backend PrepareDevice(const DeviceDispatch& dispatch, VkPhysicalDevice physicalDevice, RayTracingDeviceInfo& candidate)
    {
        std::uint32_t count = 0;
        if (dispatch.instanceApi < VK_API_VERSION_1_1 ||
            dispatch.enumerateExtensions(physicalDevice, nullptr, &count, nullptr) != VK_SUCCESS || !count)
            return Backend::None;

        std::vector<VkExtensionProperties> supported(count);
        if (dispatch.enumerateExtensions(physicalDevice, nullptr, &count, supported.data()) != VK_SUCCESS)
            return Backend::None;
        supported.resize(count);
        const auto append = [&](const char* name) {
            if (HasExtension(candidate.info, name))
                return true;
            if (!std::any_of(supported.begin(), supported.end(), [name](const auto& extension) {
                return std::strcmp(extension.extensionName, name) == 0;
            }))
                return false;
            candidate.extensions.push_back(name);
            return true;
        };

        const auto* chain = candidate.info.pNext;
        const auto* group = FindStructure<VkDeviceGroupDeviceCreateInfo>(chain, VK_STRUCTURE_TYPE_DEVICE_GROUP_DEVICE_CREATE_INFO);
        if (group && group->physicalDeviceCount > 1)
            return Backend::None;

        if (candidate.info.enabledExtensionCount)
        {
            const auto* enabled = candidate.info.ppEnabledExtensionNames;
            candidate.extensions.assign(enabled, enabled + candidate.info.enabledExtensionCount);
        }

        if (HasExtension(candidate.info, VK_EXT_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME))
            return append(VK_NV_RAY_TRACING_EXTENSION_NAME) ? Backend::NvidiaPipeline : Backend::None;

        const auto* core12 = FindStructure<VkPhysicalDeviceVulkan12Features>(chain, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES);
        const auto* address = FindStructure<VkPhysicalDeviceBufferDeviceAddressFeatures>(
            chain, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES);
        const auto* acceleration = FindStructure<VkPhysicalDeviceAccelerationStructureFeaturesKHR>(
            chain, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR);
        const auto* query = FindStructure<VkPhysicalDeviceRayQueryFeaturesKHR>(
            chain, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR);
        if (!dispatch.getFeatures || (core12 && !core12->bufferDeviceAddress) ||
            (address && !address->bufferDeviceAddress) || (acceleration && !acceleration->accelerationStructure) ||
            (query && !query->rayQuery) || FindStructure<VkPhysicalDeviceBufferDeviceAddressFeaturesEXT>(
                chain, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES_EXT))
            return Backend::None;

        const bool coreDependencies = dispatch.instanceApi >= VK_API_VERSION_1_2 && core12;
        if (!coreDependencies && !(append(VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME) &&
            append(VK_EXT_DESCRIPTOR_INDEXING_EXTENSION_NAME) && append(VK_KHR_SHADER_FLOAT_CONTROLS_EXTENSION_NAME) &&
            append(VK_KHR_SPIRV_1_4_EXTENSION_NAME)))
            return Backend::None;
        if (!append(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME) ||
            !append(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME) || !append(VK_KHR_RAY_QUERY_EXTENSION_NAME))
            return Backend::None;

        VkPhysicalDeviceBufferDeviceAddressFeatures addressSupport{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES };
        VkPhysicalDeviceAccelerationStructureFeaturesKHR accelerationSupport{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, &addressSupport };
        VkPhysicalDeviceRayQueryFeaturesKHR querySupport{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR, &accelerationSupport };
        VkPhysicalDeviceFeatures2 features{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &querySupport };
        dispatch.getFeatures(physicalDevice, &features);
        if (!addressSupport.bufferDeviceAddress || !accelerationSupport.accelerationStructure || !querySupport.rayQuery)
            return Backend::None;

        if (!core12 && !address)
            candidate.Prepend(candidate.address);
        if (!acceleration)
            candidate.Prepend(candidate.acceleration);
        if (!query)
            candidate.Prepend(candidate.query);
        return Backend::InlineRayQuery;
    }

    std::mutex dispatchMutex;
    VkInstance observedInstance = VK_NULL_HANDLE;
    std::uint32_t observedApi = VK_API_VERSION_1_0;
    DeviceDispatch deviceDispatch;
    std::atomic<PFN_vkCreateInstance> originalCreateInstance{ nullptr };
    std::atomic<PFN_vkDestroyInstance> originalDestroyInstance{ nullptr };

    VKAPI_ATTR VkResult VKAPI_CALL InterceptCreateInstance(const VkInstanceCreateInfo* info,
        const VkAllocationCallbacks* allocator, VkInstance* instance)
    {
        const VkResult result = originalCreateInstance.load()(info, allocator, instance);
        if (result == VK_SUCCESS)
        {
            std::lock_guard<std::mutex> lock(dispatchMutex);
            if (!observedInstance)
            {
                observedInstance = *instance;
                observedApi = info->pApplicationInfo && info->pApplicationInfo->apiVersion ?
                    info->pApplicationInfo->apiVersion : VK_API_VERSION_1_0;
            }
        }
        return result;
    }

    VKAPI_ATTR void VKAPI_CALL InterceptDestroyInstance(VkInstance instance, const VkAllocationCallbacks* allocator)
    {
        {
            std::lock_guard<std::mutex> lock(dispatchMutex);
            if (observedInstance == instance)
                observedInstance = VK_NULL_HANDLE;
        }
        originalDestroyInstance.load()(instance, allocator);
    }

    VKAPI_ATTR VkResult VKAPI_CALL InterceptCreateDevice(VkPhysicalDevice physicalDevice,
        const VkDeviceCreateInfo* info, const VkAllocationCallbacks* allocator, VkDevice* device)
    {
        DeviceDispatch dispatch;
        {
            std::lock_guard<std::mutex> lock(dispatchMutex);
            dispatch = deviceDispatch;
        }
        try
        {
            if (info)
            {
                RayTracingDeviceInfo candidate{ *info };
                const Backend backend = PrepareDevice(dispatch, physicalDevice, candidate);
                if (backend != Backend::None)
                {
                    candidate.info.enabledExtensionCount = static_cast<std::uint32_t>(candidate.extensions.size());
                    candidate.info.ppEnabledExtensionNames = candidate.extensions.data();
                    const VkResult result = dispatch.create(physicalDevice, &candidate.info, allocator, device);
                    if (result == VK_SUCCESS)
                    {
                        Logger::Log(backend == Backend::NvidiaPipeline ?
                            "[INFO] EnableVulkanWaterRayTracing: VK_NV_ray_tracing enabled alongside VK_EXT_buffer_device_address." :
                            "[INFO] EnableVulkanWaterRayTracing: VK_KHR_ray_query enabled.");
                        return result;
                    }
                    char message[144]{};
                    std::snprintf(message, sizeof(message),
                        "[WARNING] EnableVulkanWaterRayTracing: Vulkan device setup returned %d. Retrying with original features.",
                        static_cast<int>(result));
                    Logger::Log(message);
                }
            }
        }
        catch (const std::bad_alloc&)
        {
            Logger::Log("[WARNING] EnableVulkanWaterRayTracing: could not allocate device setup state.");
        }
        const VkResult result = dispatch.create(physicalDevice, info, allocator, device);
        if (result == VK_SUCCESS)
            Logger::Log("[WARNING] EnableVulkanWaterRayTracing: Vulkan device created with its original features.");
        return result;
    }
}

namespace Main::VulkanWaterRayTracing
{
    PFN_vkVoidFunction WrapProc(VkInstance instance, const char* name, PFN_vkVoidFunction address,
        PFN_vkGetInstanceProcAddr resolve)
    {
        if (std::strcmp(name, "vkCreateInstance") == 0)
        {
            auto create = reinterpret_cast<PFN_vkCreateInstance>(address);
            PFN_vkCreateInstance expected = nullptr;
            if (originalCreateInstance.compare_exchange_strong(expected, create) || expected == create)
                return reinterpret_cast<PFN_vkVoidFunction>(&InterceptCreateInstance);
        }
        if (std::strcmp(name, "vkDestroyInstance") == 0)
        {
            auto destroy = reinterpret_cast<PFN_vkDestroyInstance>(address);
            PFN_vkDestroyInstance expected = nullptr;
            if (originalDestroyInstance.compare_exchange_strong(expected, destroy) || expected == destroy)
                return reinterpret_cast<PFN_vkVoidFunction>(&InterceptDestroyInstance);
        }
        if (resolve && std::strcmp(name, "vkCreateDevice") == 0)
        {
            std::lock_guard<std::mutex> lock(dispatchMutex);
            if (observedInstance && (!instance || instance == observedInstance))
            {
                const DeviceDispatch dispatch{
                    reinterpret_cast<PFN_vkCreateDevice>(address),
                    reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(resolve(observedInstance, "vkGetPhysicalDeviceFeatures2")),
                    reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(resolve(observedInstance, "vkEnumerateDeviceExtensionProperties")),
                    observedApi
                };
                if (dispatch.enumerateExtensions && (!deviceDispatch.create || deviceDispatch.create == dispatch.create))
                {
                    deviceDispatch = dispatch;
                    return reinterpret_cast<PFN_vkVoidFunction>(&InterceptCreateDevice);
                }
            }
        }
        return address;
    }
}
