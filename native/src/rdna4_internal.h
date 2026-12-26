#pragma once

#ifndef RDNA4_EXPORTS
#define RDNA4_EXPORTS
#endif
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define VK_USE_PLATFORM_WIN32_KHR
#define VK_NO_PROTOTYPES

#include "rdna4_core_api.h"
#include "rdna4_device.h"

#include <windows.h>
#include <dxgi1_4.h>
#include <vulkan/vulkan.h>
#include <ffx_api.h>
#include <ffx_api_types.h>
#include <vk/ffx_api_vk.h>
#include <ffx_upscale.h>
#include <ffx_framegeneration.h>
#include <vk/ffx_api_framegeneration_vk.h>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace rdna4 {

enum class ActiveBackendKind {
    None = 0,
    VkDirect = 1,
    GlVkInterop = 2
};

struct FfxProviderEntry {
    uint64_t id;
    std::string name;
};

struct MvPushConstants {
    float reprojectMatrix[16];
    float invRenderW;
    float invRenderH;
    float curJitterNdcX;
    float curJitterNdcY;
    float prevJitterNdcX;
    float prevJitterNdcY;
    float hasNoHandDepth;
    uint32_t depthMode;
};

static_assert(sizeof(MvPushConstants) == 96, "MvPushConstants must be 96 bytes to match mv_compute.comp");

// Global shared state owned by rdna4_common.cpp
extern std::mutex g_mutex;
extern std::atomic<ActiveBackendKind> g_activeBackend;

// Vulkan loader
extern HMODULE g_vkDll;
extern PFN_vkGetInstanceProcAddr g_vkGetInstanceProcAddr;
extern PFN_vkGetDeviceProcAddr g_vkGetDeviceProcAddr;

// Telemetry & probe adapter
extern VkInstance g_probeInstance;
extern VkInstance g_ownedProbeInstance;
extern VkPhysicalDevice g_probePhysDev;
extern uint32_t g_amdDeviceId;
extern Adapter g_adapter;
extern float g_timestampPeriodNs;
extern uint32_t g_timestampBits;
extern bool g_probeHasMemBudget;
extern PFN_vkGetPhysicalDeviceMemoryProperties2 g_vkGetPhysDevMemProps2;
extern PFN_vkGetPhysicalDeviceMemoryProperties g_vkGetPhysDevMemProps;

// Shared FidelityFX SDK v2.4.0 dynamic loader
extern HMODULE g_ffxLoaderDll;
extern PfnFfxCreateContext  g_ffxCreateContext;
extern PfnFfxDestroyContext g_ffxDestroyContext;
extern PfnFfxConfigure      g_ffxConfigure;
extern PfnFfxQuery          g_ffxQuery;
extern PfnFfxDispatch       g_ffxDispatch;

// Shared provider version management & MV SPIR-V bytecode
extern std::vector<FfxProviderEntry> g_upscaleProviders;
extern uint64_t g_desiredUpscaleVersionId;
extern std::string g_activeFsrVersion;
extern std::string g_activeFgVersion;
extern std::vector<uint32_t> g_mvSpirv;

// Shared helper functions in rdna4_common.cpp
bool ensureVulkanLoader();
bool ensureProbeInstance();
void resetTelemetryAdaptersLocked();
uint32_t findDeviceLocalMemoryType(VkPhysicalDevice physDev, PFN_vkGetPhysicalDeviceMemoryProperties getMemProps, uint32_t typeBits);
int32_t loadFfxSdkLocked(const char* nativeDirUtf8);
void ffxDebugCallback(uint32_t type, const wchar_t* message);
void safeCopyStr(char* dst, size_t dstSize, const char* src);
bool queryFfxVersionsForEffect(uint64_t createDescType, VkPhysicalDevice physDev, VkDevice dev, std::string& outVer);
FfxApiResource makeVkFfxResource(VkImage img, VkFormat fmt, uint32_t w, uint32_t h, uint32_t usage, uint32_t state);

template<typename T>
inline T loadInstanceProc(VkInstance inst, const char* name) {
    return reinterpret_cast<T>(g_vkGetInstanceProcAddr(inst, name));
}

template<typename T>
inline T loadDeviceProc(VkDevice dev, const char* name) {
    return reinterpret_cast<T>(g_vkGetDeviceProcAddr(dev, name));
}

// Backend lifecycle hooks called by rdna4_common.cpp dispatchers
namespace vkdirect {
    ffxContext* activeFsrContextPtr();
    int32_t antiLagUpdate(uint32_t enabled, uint32_t stageIsPresent, uint64_t frameIndex, uint32_t maxFps);
    float getLastGpuMs();
    void destroyFsrContextLocked();
    uint64_t fgGetPresentCount();
    int32_t fgIsSwapchainActive();
    int32_t fgGetStatusLocked(char* outVersionBuf, uint32_t bufLen, int32_t* outLastRc);
    void onMvSpirvUpdatedLocked();
    void shutdownLocked();
}

namespace glvk {
    ffxContext* activeFsrContextPtr();
    int32_t antiLagUpdate(uint32_t enabled, uint32_t stageIsPresent, uint64_t frameIndex, uint32_t maxFps);
    float getLastGpuMs();
    void destroyFsrContextLocked();
    uint64_t fgGetPresentCount();
    int32_t fgIsSwapchainActive();
    int32_t fgGetStatusLocked(char* outVersionBuf, uint32_t bufLen, int32_t* outLastRc);
    void onMvSpirvUpdatedLocked();
    void shutdownLocked();
}

} // namespace rdna4
