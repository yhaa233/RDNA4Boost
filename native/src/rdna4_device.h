#pragma once

#include <vulkan/vulkan.h>
#include <cstring>

namespace rdna4 {

struct Adapter {
    VkPhysicalDeviceIDProperties id{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
    VkPhysicalDevicePCIBusInfoPropertiesEXT pci{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PCI_BUS_INFO_PROPERTIES_EXT};
    VkPhysicalDeviceProperties props{};
    bool hasPci = false;

    void read(VkPhysicalDevice device, PFN_vkGetPhysicalDeviceProperties2 get, bool pciSupported = false) {
        VkPhysicalDeviceProperties2 info{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        hasPci = pciSupported;
        info.pNext = &id;
        id.pNext = hasPci ? &pci : nullptr;
        get(device, &info);
        id.pNext = nullptr;
        props = info.properties;
    }

    bool matches(const void* luid, const void* uuid) const {
        if (luid && id.deviceLUIDValid) return std::memcmp(luid, id.deviceLUID, VK_LUID_SIZE) == 0;
        return uuid && std::memcmp(uuid, id.deviceUUID, VK_UUID_SIZE) == 0;
    }
};

// Query only advertised extension structs. Request only the fields used by the
// renderer, leaving unsupported optional paths disabled.
struct Features {
    VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    VkPhysicalDevice16BitStorageFeatures storage{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES};
    VkPhysicalDeviceAntiLagFeaturesAMD lag{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ANTI_LAG_FEATURES_AMD};
    VkPhysicalDeviceCooperativeMatrixFeaturesKHR matrix{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_FEATURES_KHR};
    VkPhysicalDeviceFeatures base{};

    void query(VkPhysicalDevice gpu, PFN_vkGetPhysicalDeviceFeatures2 get, bool hasLag, bool hasMatrix) {
        VkPhysicalDeviceFeatures2 supported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        supported.pNext = &v12;
        v12.pNext = &storage;
        storage.pNext = hasLag ? &lag : nullptr;
        if (hasMatrix) (hasLag ? lag.pNext : storage.pNext) = &matrix;
        get(gpu, &supported);
        base.shaderInt16 = supported.features.shaderInt16;
        base.shaderInt64 = supported.features.shaderInt64;
        auto available = v12;
        v12 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
        v12.pNext = &storage;
        v12.shaderFloat16 = available.shaderFloat16;
        v12.shaderInt8 = available.shaderInt8;
        v12.storageBuffer8BitAccess = available.storageBuffer8BitAccess;
        v12.uniformAndStorageBuffer8BitAccess = available.uniformAndStorageBuffer8BitAccess;
        v12.shaderSubgroupExtendedTypes = available.shaderSubgroupExtendedTypes;
        storage.uniformAndStorageBuffer16BitAccess = storage.storagePushConstant16 = storage.storageInputOutput16 = VK_FALSE;
        storage.pNext = lag.antiLag ? &lag : nullptr;
        lag.pNext = nullptr;
        matrix.cooperativeMatrixRobustBufferAccess = VK_FALSE;
        if (matrix.cooperativeMatrix) (lag.antiLag ? lag.pNext : storage.pNext) = &matrix;
    }
};

// Both markers belong to one game frame. Latch the pacing decision at
// INPUT rather than consulting a delayed HUD sample or changing mode mid-frame.
struct AntiLagFrame {
    uint64_t index = 0;
    bool enabled = false;
    uint32_t limit = 0;

    void mark(PFN_vkAntiLagUpdateAMD update, VkDevice device, bool requested, bool presenting,
              uint64_t frame, uint32_t maxFps, bool interpolating) {
        if (!presenting) {
            index = frame;
            enabled = requested && !interpolating;
            limit = enabled ? maxFps : 0;
        } else if (index != frame) {
            return;
        }
        VkAntiLagPresentationInfoAMD marker{VK_STRUCTURE_TYPE_ANTI_LAG_PRESENTATION_INFO_AMD};
        marker.stage = presenting ? VK_ANTI_LAG_STAGE_PRESENT_AMD : VK_ANTI_LAG_STAGE_INPUT_AMD;
        marker.frameIndex = frame;
        VkAntiLagDataAMD data{VK_STRUCTURE_TYPE_ANTI_LAG_DATA_AMD};
        data.mode = enabled ? VK_ANTI_LAG_MODE_ON_AMD : VK_ANTI_LAG_MODE_OFF_AMD;
        data.maxFPS = limit;
        data.pPresentationInfo = &marker;
        update(device, &data);
    }
};

inline void recordTime(float& average, const uint64_t ticks[2], uint32_t bits, float periodNs) {
    if (!bits || bits > 64 || !(periodNs > 0)) return;
    const uint64_t delta = (ticks[1] - ticks[0]) & (UINT64_MAX >> (64 - bits));
    const float ms = static_cast<float>(delta * static_cast<double>(periodNs) / 1e6);
    if (ms > 0 && ms < 5000.0f) average = average == 0.0f ? ms : average * 0.9f + ms * 0.1f;
}

} // namespace rdna4
