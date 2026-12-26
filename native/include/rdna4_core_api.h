#pragma once
#include <stddef.h>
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

// Depth buffer & clip-space Z convention for parameterized MV compute & FFX SDK
typedef enum Rdna4DepthMode {
    RDNA4_DEPTH_GL_NEG1_TO_1 = 0, // MC 1.21 - 26.1.2 OpenGL: depth [0..1] (near=0, far=1), NDC Z [-1..1]
    RDNA4_DEPTH_ZERO_TO_ONE  = 1, // Standard [0..1] (glClipControl ZERO_TO_ONE, near=0, far=1)
    RDNA4_DEPTH_REVERSED_Z   = 2  // MC 26.2 - 26.4 Vulkan & RenderPearl OpenGL: depth [1..0] (near=1, far=0)
} Rdna4DepthMode;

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

// Per-frame zero-copy Vulkan Direct FSR 4.1.2 Upscaling + FSR 4.0.2 Frame Generation parameters (232 bytes)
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
    uint32_t depthMode;            // 100 (Rdna4DepthMode: 0=GL[-1,1], 1=[0,1], 2=Reversed-Z[1,0])

    // Column-major 4x4 reprojection matrix: prevClipFromCurClip (104..168)
    float reprojectMatrix[16];

    // Frame Generation additions (168..232)
    uint32_t runUpscaler;          // 168: 1 = run FSR 4.1.2 upscale, 0 = native pass-through (FG-only mode)
    uint32_t enableFrameGen;       // 172: 1 = run FSR 4.0.2 FG PrepareV2 + HUD-less capture + Configure
    float cameraPos[3];            // 176..188
    float cameraUp[3];             // 188..200
    float cameraRight[3];          // 200..212
    float cameraForward[3];        // 212..224
    uint64_t noHandDepthImage;     // 224..232: Iris depthtex2 (pre-hand world depth) to zero MV on camera-locked hand
} Rdna4Fsr4ExecuteParams;

// Per-frame OpenGL <-> Vulkan Interop FSR 4.1.2 + FG parameters (216 bytes)
typedef struct Rdna4GlVkWorldParams {
    uint32_t glWorldColorTex;      // 0: MC/Iris world color GL texture (RGBA8)
    uint32_t glWorldDepthTex;      // 4: MC/Iris world depth GL texture (D24S8/D32F)
    uint32_t glNoHandDepthTex;     // 8: Iris depthtex2 pre-hand world depth (0 if unavailable)
    uint32_t glDstMainColorTex;    // 12: MC native mainRenderTarget color GL texture (RGBA8)

    uint32_t renderWidth;          // 16
    uint32_t renderHeight;         // 20
    uint32_t upscaleWidth;         // 24
    uint32_t upscaleHeight;        // 28

    float jitterX;                 // 32
    float jitterY;                 // 36
    float prevJitterNdcX;          // 40
    float prevJitterNdcY;          // 44
    float curJitterNdcX;           // 48
    float curJitterNdcY;           // 52

    float sharpness;               // 56
    float frameTimeDeltaMs;        // 60
    float cameraNear;              // 64
    float cameraFar;               // 68
    float cameraFovVerticalRad;    // 72

    uint32_t enableSharpening;     // 76
    uint32_t resetHistory;         // 80
    uint32_t runUpscaler;          // 84
    uint32_t enableFrameGen;       // 88
    uint32_t depthMode;            // 92 (Rdna4DepthMode: 0=GL[-1,1], 1=[0,1], 2=Reversed-Z[1,0])

    float reprojectMatrix[16];     // 96..160
    float cameraPos[3];            // 160..172
    float cameraUp[3];             // 172..184
    float cameraRight[3];          // 184..196
    float cameraForward[3];        // 196..208
} Rdna4GlVkWorldParams;

#ifdef __cplusplus
static_assert(sizeof(Rdna4GpuInfo) == 472, "Rdna4GpuInfo ABI size mismatch");
static_assert(sizeof(Rdna4Fsr4ExecuteParams) == 232, "Rdna4Fsr4ExecuteParams ABI size mismatch");
static_assert(offsetof(Rdna4Fsr4ExecuteParams, depthMode) == 100, "depthMode offset mismatch");
static_assert(offsetof(Rdna4Fsr4ExecuteParams, reprojectMatrix) == 104, "reprojectMatrix offset mismatch");
static_assert(offsetof(Rdna4Fsr4ExecuteParams, noHandDepthImage) == 224, "noHandDepthImage offset mismatch");
static_assert(sizeof(Rdna4GlVkWorldParams) == 208, "Rdna4GlVkWorldParams ABI size mismatch");
static_assert(offsetof(Rdna4GlVkWorldParams, depthMode) == 92, "GLVK depthMode offset mismatch");
static_assert(offsetof(Rdna4GlVkWorldParams, reprojectMatrix) == 96, "GLVK reprojectMatrix offset mismatch");
#endif

// ============================================================================
// 1. Common Hardware Probe, Telemetry, MMCSS, Shared FFX Loader & Queries
// ============================================================================
RDNA4_API int32_t  rdna4_bind_render_gpu(uint64_t instance, uint64_t physical, uint32_t graphicsFamily);
RDNA4_API int32_t  rdna4_probe_amd_gpu(Rdna4GpuInfo* outInfo);
RDNA4_API int32_t  rdna4_query_vram_mib(uint64_t* outUsedMiB, uint64_t* outBudgetMiB);
RDNA4_API int32_t  rdna4_query_gpu_telemetry(int32_t* outPowerWatts, int32_t* outGpuUsagePct, int32_t* outEdgeTempC, int32_t* outGfxClockMhz);
RDNA4_API int32_t  rdna4_boost_render_thread(void);

RDNA4_API int32_t  rdna4_fsr4_load_sdk(const char* nativeDirUtf8);
RDNA4_API int32_t  rdna4_fsr4_set_mv_spirv(const void* spirvBytes, uint32_t byteLength);
RDNA4_API int32_t  rdna4_fsr4_get_render_resolution(uint32_t displayW, uint32_t displayH, uint32_t qualityMode, uint32_t* outRenderW, uint32_t* outRenderH);
RDNA4_API int32_t  rdna4_fsr4_get_jitter_offset(int32_t frameIndex, uint32_t renderW, uint32_t displayW, float* outJitterX, float* outJitterY, int32_t* outPhaseCount);
RDNA4_API int32_t  rdna4_fsr4_set_provider_version(const char* versionNameUtf8);
RDNA4_API int32_t  rdna4_fsr4_get_active_provider(char* outBuf, uint32_t bufLen);
RDNA4_API float    rdna4_fsr4_get_last_gpu_ms(void);
RDNA4_API void     rdna4_fsr4_destroy_context(void);

// Unified Anti-Lag 2 & FrameGen Status (dispatches to active backend)
RDNA4_API int32_t  rdna4_antilag_update(uint32_t enabled, uint32_t stageIsPresent, uint64_t frameIndex, uint32_t maxFps);
RDNA4_API uint64_t rdna4_fg_get_present_count(void);
RDNA4_API int32_t  rdna4_fg_is_swapchain_active(void);
RDNA4_API int32_t  rdna4_fg_get_status(char* outVersionBuf, uint32_t bufLen, int32_t* outLastRc);
RDNA4_API void     rdna4_shutdown(void);

// ============================================================================
// 2. Vulkan Direct Backend (MC 26.2 - 26.4 RenderPearl VulkanBackend)
// ============================================================================
RDNA4_API int32_t  rdna4_antilag_attach(uint64_t vkDeviceHandle);
RDNA4_API void     rdna4_antilag_detach(void);
RDNA4_API int32_t  rdna4_fsr4_attach_device(uint64_t vkPhysicalDeviceHandle, uint64_t vkDeviceHandle, char* outVersionBuf, uint32_t bufLen);
RDNA4_API int32_t  rdna4_fsr4_init_standalone_probe(char* outVersionBuf, uint32_t bufLen);
RDNA4_API int32_t  rdna4_fsr4_create_context(uint32_t maxRenderW, uint32_t maxRenderH, uint32_t maxUpscaleW, uint32_t maxUpscaleH, uint32_t flags);
RDNA4_API int32_t  rdna4_fsr4_execute_vk(const Rdna4Fsr4ExecuteParams* params);
RDNA4_API void     rdna4_fg_cancel_prepared_frame(void);
RDNA4_API void     rdna4_suspend_idle(void);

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

// ============================================================================
// 3. OpenGL <-> Vulkan Interop Backend (MC 1.21 - 26.1.2 & 26.2 - 26.4 OpenGL)
// ============================================================================
RDNA4_API int32_t  rdna4_glvk_init(const char* nativeDirUtf8, uint64_t mcHwnd, char* outFsrVerBuf, uint32_t fsrBufLen, char* outFgVerBuf, uint32_t fgBufLen);
RDNA4_API int32_t  rdna4_glvk_set_mv_spirv(const void* spirvBytes, uint32_t byteLength);
RDNA4_API int32_t  rdna4_glvk_is_ready(void);
RDNA4_API int32_t  rdna4_glvk_is_antilag2_ready(void);
RDNA4_API int32_t  rdna4_glvk_execute_world(const Rdna4GlVkWorldParams* params);
RDNA4_API int32_t  rdna4_glvk_present(uint32_t glFinalColorTex, uint32_t width, uint32_t height, uint32_t wantPresenter, uint32_t vsync);
RDNA4_API void     rdna4_glvk_set_presenter_visible(uint32_t visible);
RDNA4_API void     rdna4_glvk_suspend_idle(void);

#ifdef __cplusplus
}
#endif
