#pragma once
#include <stdint.h>

#ifdef _WIN32
  #ifdef RDNA4_EXPORTS
    #define RDNA4_API __declspec(dllexport)
  #else
    #define RDNA4_API __declspec(dllimport)
  #endif
#else
  #define RDNA4_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct Rdna4GpuInfo {
    uint32_t foundAmdDiscrete;
    uint32_t vendorId;
    uint32_t deviceId;
    uint32_t apiVersion;
    uint32_t driverVersion;

    uint32_t shaderEngineCount;
    uint32_t computeUnitCount;
    uint32_t simdsPerComputeUnit;
    uint32_t wavefrontSize;
    uint32_t vgprsPerSimd;

    uint32_t hasAntiLag2;
    uint32_t hasCooperativeMatrix;
    uint32_t hasFloat16;
    uint32_t hasExternalMemoryWin32;
    uint32_t hasMemoryBudget;

    uint64_t vramTotalMiB;
    uint64_t vramUsedMiB;
    uint64_t vramBudgetMiB;

    char deviceName[128];
    char driverInfo[128];
    char fsr4ProviderVersion[128];
} Rdna4GpuInfo;

// Per-frame zero-copy Vulkan FSR 4.1.2 Upscaling + FSR 4.0.2 Frame Generation parameters (232 bytes)
typedef struct Rdna4Fsr4ExecuteParams {
    uint64_t vkCommandBuffer;      // 0
    uint64_t worldColorImage;      // 8
    uint64_t worldDepthImage;      // 16
    uint64_t dstMainColorImage;    // 24

    uint32_t renderWidth;          // 32
    uint32_t renderHeight;         // 36
    uint32_t upscaleWidth;         // 40
    uint32_t upscaleHeight;        // 44

    float jitterX;                 // 48
    float jitterY;                 // 52
    float prevJitterNdcX;          // 56
    float prevJitterNdcY;          // 60
    float curJitterNdcX;           // 64
    float curJitterNdcY;           // 68

    float sharpness;               // 72
    float frameTimeDeltaMs;        // 76
    float cameraNear;              // 80
    float cameraFar;               // 84
    float cameraFovVerticalRad;    // 88

    uint32_t enableSharpening;     // 92
    uint32_t resetHistory;         // 96
    uint32_t depthInverted;        // 100

    // Column-major 4x4 reprojection matrix: prevClipFromCurClip (104..168)
    float reprojectMatrix[16];

    // v0.3.0 Frame Generation additions (168..232)
    uint32_t runUpscaler;          // 168: 1 = run FSR 4.1.2 upscale, 0 = native pass-through (FG-only mode)
    uint32_t enableFrameGen;       // 172: 1 = run FSR 4.0.2 FG PrepareV2 + HUD-less capture + Configure
    float cameraPos[3];            // 176..188
    float cameraUp[3];             // 188..200
    float cameraRight[3];          // 200..212
    float cameraForward[3];        // 212..224
    uint64_t noHandDepthImage;     // 224..232: Iris depthtex2 (pre-hand world depth) to zero MV on camera-locked hand
} Rdna4Fsr4ExecuteParams;

// 1. Hardware probe & real DXGI VRAM + AMD ADL2 Board Power telemetry
RDNA4_API int32_t rdna4_bind_render_gpu(uint64_t instance, uint64_t physical, uint32_t graphicsFamily);
RDNA4_API int32_t rdna4_probe_amd_gpu(Rdna4GpuInfo* outInfo);
RDNA4_API int32_t rdna4_query_vram_mib(uint64_t* outUsedMiB, uint64_t* outBudgetMiB);
RDNA4_API int32_t rdna4_query_gpu_telemetry(int32_t* outPowerWatts, int32_t* outGpuUsagePct, int32_t* outEdgeTempC, int32_t* outGfxClockMhz);

// 2. Windows render thread MMCSS "Games" priority boost
RDNA4_API int32_t rdna4_boost_render_thread(void);

// 3. Direct VK_AMD_anti_lag (Anti-Lag 2) hooked onto Minecraft's VkDevice
RDNA4_API int32_t rdna4_antilag_attach(uint64_t vkDeviceHandle);
RDNA4_API void    rdna4_antilag_detach(void);
RDNA4_API int32_t rdna4_antilag_update(uint32_t enabled, uint32_t stageIsPresent, uint64_t frameIndex, uint32_t maxFps);

// 4. AMD FidelityFX SDK v2.4.0 (FSR 4.1.2 Upscaling + FSR 4.0.2 Frame Generation)
RDNA4_API int32_t rdna4_fsr4_load_sdk(const char* nativeDirUtf8);
RDNA4_API int32_t rdna4_fsr4_attach_device(uint64_t vkPhysicalDeviceHandle, uint64_t vkDeviceHandle, char* outVersionBuf, uint32_t bufLen);
RDNA4_API int32_t rdna4_fsr4_init_standalone_probe(char* outVersionBuf, uint32_t bufLen);
RDNA4_API int32_t rdna4_fsr4_set_mv_spirv(const void* spirvBytes, uint32_t byteLength);
RDNA4_API int32_t rdna4_fsr4_get_render_resolution(uint32_t displayW, uint32_t displayH, uint32_t qualityMode, uint32_t* outRenderW, uint32_t* outRenderH);
RDNA4_API int32_t rdna4_fsr4_get_jitter_offset(int32_t frameIndex, uint32_t renderW, uint32_t displayW, float* outJitterX, float* outJitterY, int32_t* outPhaseCount);
RDNA4_API int32_t rdna4_fsr4_create_context(uint32_t maxRenderW, uint32_t maxRenderH, uint32_t maxUpscaleW, uint32_t maxUpscaleH, uint32_t flags);
RDNA4_API int32_t rdna4_fsr4_set_provider_version(const char* versionNameUtf8);
RDNA4_API int32_t rdna4_fsr4_get_active_provider(char* outBuf, uint32_t bufLen);
RDNA4_API int32_t rdna4_fsr4_execute_vk(const Rdna4Fsr4ExecuteParams* params);
RDNA4_API void rdna4_fg_cancel_prepared_frame(void);
RDNA4_API float   rdna4_fsr4_get_last_gpu_ms(void);
RDNA4_API void    rdna4_fsr4_destroy_context(void);
RDNA4_API void    rdna4_suspend_idle(void);

// 5. AMD FSR 4.0.2 Vulkan Frame Generation Swapchain Hooks (1-to-1 replacement for KHRSwapchain)
RDNA4_API void     rdna4_fg_set_queues(uint64_t graphicsQ, uint32_t graphicsFam, uint64_t computeQ, uint32_t computeFam, uint64_t transferQ, uint32_t transferFam);
RDNA4_API void     rdna4_fg_set_present_queue(uint64_t presentQ, uint32_t presentFam);
RDNA4_API void     rdna4_fg_set_async_compute_queue(uint64_t asyncComputeQ, uint32_t asyncComputeFam);
RDNA4_API int32_t  rdna4_vk_queue_submit2(uint64_t vkQueueHandle, uint32_t submitCount, const void* pSubmits, uint64_t fenceHandle);
RDNA4_API int32_t  rdna4_vk_queue_wait_idle(uint64_t vkQueueHandle);
RDNA4_API int32_t  rdna4_fg_create_swapchain(uint64_t vkDeviceHandle, const void* pCreateInfo, uint64_t* pOutSwapchain);
RDNA4_API void     rdna4_fg_destroy_swapchain(uint64_t vkDeviceHandle, uint64_t swapchainHandle);
RDNA4_API int32_t  rdna4_fg_get_swapchain_images(uint64_t vkDeviceHandle, uint64_t swapchainHandle, uint32_t* pImageCount, uint64_t* pImages);
RDNA4_API int32_t  rdna4_fg_acquire_next_image(uint64_t vkDeviceHandle, uint64_t swapchainHandle, uint64_t timeout, uint64_t semaphore, uint64_t fence, uint32_t* pImageIndex);
RDNA4_API int32_t  rdna4_fg_queue_present(uint64_t vkQueueHandle, const void* pPresentInfo);
RDNA4_API uint64_t rdna4_fg_get_present_count(void);
RDNA4_API int32_t  rdna4_fg_is_swapchain_active(void);
RDNA4_API int32_t  rdna4_fg_get_status(char* outVersionBuf, uint32_t bufLen, int32_t* outLastRc);

RDNA4_API void    rdna4_shutdown(void);

#ifdef __cplusplus
}
#endif
