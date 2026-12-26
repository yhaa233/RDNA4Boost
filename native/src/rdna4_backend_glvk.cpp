#include "rdna4_internal.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

// ============================================================================
// Minimal OpenGL 4.6 + GL_EXT_memory_object_win32 + GL_EXT_semaphore_win32 defs
// ============================================================================
using GLenum     = unsigned int;
using GLboolean  = unsigned char;
using GLbitfield = unsigned int;
using GLint      = int;
using GLuint     = unsigned int;
using GLsizei    = int;
using GLuint64   = uint64_t;
using GLchar     = char;

static constexpr GLenum GL_FALSE                          = 0;
static constexpr GLenum GL_TRUE                           = 1;
static constexpr GLenum GL_TEXTURE_2D                     = 0x0DE1;
static constexpr GLenum GL_TEXTURE0                       = 0x84C0;
static constexpr GLenum GL_RGBA8                          = 0x8058;
static constexpr GLenum GL_R32F                           = 0x822E;
static constexpr GLenum GL_NEAREST                        = 0x2600;
static constexpr GLenum GL_LINEAR                         = 0x2601;
static constexpr GLenum GL_CLAMP_TO_EDGE                  = 0x812F;
static constexpr GLenum GL_TEXTURE_MIN_FILTER             = 0x2801;
static constexpr GLenum GL_TEXTURE_MAG_FILTER             = 0x2800;
static constexpr GLenum GL_TEXTURE_WRAP_S                 = 0x2802;
static constexpr GLenum GL_TEXTURE_WRAP_T                 = 0x2803;
static constexpr GLenum GL_TEXTURE_MAX_LEVEL              = 0x813D;
static constexpr GLenum GL_READ_FRAMEBUFFER               = 0x8CA8;
static constexpr GLenum GL_DRAW_FRAMEBUFFER               = 0x8CA9;
static constexpr GLenum GL_COLOR_ATTACHMENT0              = 0x8CE0;
static constexpr GLenum GL_COLOR_BUFFER_BIT               = 0x00004000;
static constexpr GLenum GL_SCISSOR_TEST                   = 0x0C11;
static constexpr GLenum GL_FRAMEBUFFER_SRGB               = 0x8DB9;
static constexpr GLenum GL_COLOR_WRITEMASK                = 0x0C23;
static constexpr GLenum GL_DRAW_FRAMEBUFFER_BINDING       = 0x8CA6;
static constexpr GLenum GL_READ_FRAMEBUFFER_BINDING       = 0x8CAA;
static constexpr GLenum GL_CURRENT_PROGRAM                = 0x8B8D;
static constexpr GLenum GL_ACTIVE_TEXTURE                 = 0x84E0;
static constexpr GLenum GL_TEXTURE_BINDING_2D             = 0x8069;
static constexpr GLenum GL_SAMPLER_BINDING                = 0x8919;
static constexpr GLenum GL_VIEWPORT                       = 0x0BA2;
static constexpr GLenum GL_COMPUTE_SHADER                 = 0x91B9;
static constexpr GLenum GL_COMPILE_STATUS                 = 0x8B81;
static constexpr GLenum GL_LINK_STATUS                    = 0x8B82;
static constexpr GLenum GL_WRITE_ONLY                     = 0x88B9;
static constexpr GLenum GL_SHADER_IMAGE_ACCESS_BARRIER_BIT = 0x00000020;
static constexpr GLenum GL_TEXTURE_FETCH_BARRIER_BIT      = 0x00000008;
static constexpr GLenum GL_FRAMEBUFFER_BARRIER_BIT        = 0x00000400;
static constexpr GLenum GL_IMAGE_BINDING_NAME             = 0x8F3A;
static constexpr GLenum GL_IMAGE_BINDING_LEVEL            = 0x8F3B;
static constexpr GLenum GL_IMAGE_BINDING_LAYERED          = 0x8F3C;
static constexpr GLenum GL_IMAGE_BINDING_LAYER            = 0x8F3D;
static constexpr GLenum GL_IMAGE_BINDING_ACCESS           = 0x8F3E;
static constexpr GLenum GL_IMAGE_BINDING_FORMAT           = 0x906E;

// GL_EXT_memory_object / GL_EXT_memory_object_win32 / GL_EXT_semaphore_win32
static constexpr GLenum GL_HANDLE_TYPE_OPAQUE_WIN32_EXT   = 0x9587;
static constexpr GLenum GL_DEDICATED_MEMORY_OBJECT_EXT    = 0x9581;
static constexpr GLenum GL_TEXTURE_TILING_EXT             = 0x9580;
static constexpr GLenum GL_OPTIMAL_TILING_EXT             = 0x9584;
static constexpr GLenum GL_LAYOUT_GENERAL_EXT             = 0x958D;

#ifndef APIENTRY
#define APIENTRY __stdcall
#endif

namespace rdna4::glvk {

namespace {

struct GlFuncs {
    void (APIENTRY *GenTextures)(GLsizei, GLuint*) = nullptr;
    void (APIENTRY *DeleteTextures)(GLsizei, const GLuint*) = nullptr;
    void (APIENTRY *BindTexture)(GLenum, GLuint) = nullptr;
    void (APIENTRY *ActiveTexture)(GLenum) = nullptr;
    void (APIENTRY *TexParameteri)(GLenum, GLenum, GLint) = nullptr;
    void (APIENTRY *BindSampler)(GLuint, GLuint) = nullptr;
    void (APIENTRY *Flush)(void) = nullptr;
    void (APIENTRY *Finish)(void) = nullptr;
    GLenum (APIENTRY *GetError)(void) = nullptr;
    void (APIENTRY *GetIntegerv)(GLenum, GLint*) = nullptr;
    void (APIENTRY *GetIntegeri_v)(GLenum, GLuint, GLint*) = nullptr;
    void (APIENTRY *GetBooleanv)(GLenum, GLboolean*) = nullptr;
    void (APIENTRY *ColorMask)(GLboolean, GLboolean, GLboolean, GLboolean) = nullptr;
    GLboolean (APIENTRY *IsEnabled)(GLenum) = nullptr;
    void (APIENTRY *Enable)(GLenum) = nullptr;
    void (APIENTRY *Disable)(GLenum) = nullptr;
    void (APIENTRY *Viewport)(GLint, GLint, GLsizei, GLsizei) = nullptr;

    void (APIENTRY *GenFramebuffers)(GLsizei, GLuint*) = nullptr;
    void (APIENTRY *DeleteFramebuffers)(GLsizei, const GLuint*) = nullptr;
    void (APIENTRY *BindFramebuffer)(GLenum, GLuint) = nullptr;
    void (APIENTRY *FramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint) = nullptr;
    void (APIENTRY *BlitFramebuffer)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum) = nullptr;

    GLuint (APIENTRY *CreateShader)(GLenum) = nullptr;
    void (APIENTRY *DeleteShader)(GLuint) = nullptr;
    void (APIENTRY *ShaderSource)(GLuint, GLsizei, const GLchar* const*, const GLint*) = nullptr;
    void (APIENTRY *CompileShader)(GLuint) = nullptr;
    void (APIENTRY *GetShaderiv)(GLuint, GLenum, GLint*) = nullptr;
    GLuint (APIENTRY *CreateProgram)(void) = nullptr;
    void (APIENTRY *DeleteProgram)(GLuint) = nullptr;
    void (APIENTRY *AttachShader)(GLuint, GLuint) = nullptr;
    void (APIENTRY *LinkProgram)(GLuint) = nullptr;
    void (APIENTRY *GetProgramiv)(GLuint, GLenum, GLint*) = nullptr;
    void (APIENTRY *UseProgram)(GLuint) = nullptr;
    void (APIENTRY *DispatchCompute)(GLuint, GLuint, GLuint) = nullptr;
    void (APIENTRY *MemoryBarrier)(GLbitfield) = nullptr;
    void (APIENTRY *BindImageTexture)(GLuint, GLuint, GLint, GLboolean, GLint, GLenum, GLenum) = nullptr;

    void (APIENTRY *CreateMemoryObjectsEXT)(GLsizei, GLuint*) = nullptr;
    void (APIENTRY *DeleteMemoryObjectsEXT)(GLsizei, const GLuint*) = nullptr;
    void (APIENTRY *MemoryObjectParameterivEXT)(GLuint, GLenum, const GLint*) = nullptr;
    void (APIENTRY *ImportMemoryWin32HandleEXT)(GLuint, GLuint64, GLenum, void*) = nullptr;
    void (APIENTRY *TexStorageMem2DEXT)(GLenum, GLsizei, GLenum, GLsizei, GLsizei, GLuint, GLuint64) = nullptr;
    void (APIENTRY *GenSemaphoresEXT)(GLsizei, GLuint*) = nullptr;
    void (APIENTRY *DeleteSemaphoresEXT)(GLsizei, const GLuint*) = nullptr;
    void (APIENTRY *ImportSemaphoreWin32HandleEXT)(GLuint, GLenum, void*) = nullptr;
    void (APIENTRY *SignalSemaphoreEXT)(GLuint, GLuint, const GLuint*, GLuint, const GLuint*, const GLenum*) = nullptr;
    void (APIENTRY *WaitSemaphoreEXT)(GLuint, GLuint, const GLuint*, GLuint, const GLuint*, const GLenum*) = nullptr;

    bool loaded = false;
    bool hasInterop = false;
} g_gl;

HMODULE g_opengl32Dll = nullptr;
using PfnWglGetProcAddress = PROC (WINAPI*)(LPCSTR);
PfnWglGetProcAddress g_wglGetProcAddress = nullptr;

template<typename T>
T loadGlProc(const char* name) {
    PROC p = g_wglGetProcAddress ? g_wglGetProcAddress(name) : nullptr;
    if (!p || p == reinterpret_cast<PROC>(1) || p == reinterpret_cast<PROC>(2) ||
        p == reinterpret_cast<PROC>(3) || p == reinterpret_cast<PROC>(-1)) {
        p = g_opengl32Dll ? GetProcAddress(g_opengl32Dll, name) : nullptr;
    }
    return reinterpret_cast<T>(p);
}

bool ensureGlLoaded() {
    if (g_gl.loaded) return g_gl.hasInterop;
    if (!g_opengl32Dll) g_opengl32Dll = GetModuleHandleW(L"opengl32.dll");
    if (!g_opengl32Dll) g_opengl32Dll = LoadLibraryW(L"opengl32.dll");
    if (!g_opengl32Dll) return false;
    g_wglGetProcAddress = reinterpret_cast<PfnWglGetProcAddress>(GetProcAddress(g_opengl32Dll, "wglGetProcAddress"));
    if (!g_wglGetProcAddress) return false;

#define LGL(n) g_gl.n = loadGlProc<decltype(g_gl.n)>("gl" #n)
    LGL(GenTextures);
    LGL(DeleteTextures);
    LGL(BindTexture);
    LGL(ActiveTexture);
    LGL(TexParameteri);
    LGL(BindSampler);
    LGL(Flush);
    LGL(Finish);
    LGL(GetError);
    LGL(GetIntegerv);
    LGL(GetIntegeri_v);
    LGL(GetBooleanv);
    LGL(ColorMask);
    LGL(IsEnabled);
    LGL(Enable);
    LGL(Disable);
    LGL(Viewport);
    LGL(GenFramebuffers);
    LGL(DeleteFramebuffers);
    LGL(BindFramebuffer);
    LGL(FramebufferTexture2D);
    LGL(BlitFramebuffer);
    LGL(CreateShader);
    LGL(DeleteShader);
    LGL(ShaderSource);
    LGL(CompileShader);
    LGL(GetShaderiv);
    LGL(CreateProgram);
    LGL(DeleteProgram);
    LGL(AttachShader);
    LGL(LinkProgram);
    LGL(GetProgramiv);
    LGL(UseProgram);
    LGL(DispatchCompute);
    LGL(MemoryBarrier);
    LGL(BindImageTexture);
    LGL(CreateMemoryObjectsEXT);
    LGL(DeleteMemoryObjectsEXT);
    LGL(MemoryObjectParameterivEXT);
    LGL(ImportMemoryWin32HandleEXT);
    LGL(TexStorageMem2DEXT);
    LGL(GenSemaphoresEXT);
    LGL(DeleteSemaphoresEXT);
    LGL(ImportSemaphoreWin32HandleEXT);
    LGL(SignalSemaphoreEXT);
    LGL(WaitSemaphoreEXT);
#undef LGL

    g_gl.loaded = true;
    g_gl.hasInterop =
        g_gl.Finish && g_gl.Flush && g_gl.GetError && g_gl.DeleteMemoryObjectsEXT &&
        g_gl.DeleteSemaphoresEXT && g_gl.MemoryObjectParameterivEXT && g_gl.GenTextures && g_gl.GenFramebuffers &&
        g_gl.BlitFramebuffer && g_gl.DispatchCompute && g_gl.BindImageTexture &&
        g_gl.CreateMemoryObjectsEXT && g_gl.ImportMemoryWin32HandleEXT && g_gl.TexStorageMem2DEXT &&
        g_gl.GenSemaphoresEXT && g_gl.ImportSemaphoreWin32HandleEXT &&
        g_gl.SignalSemaphoreEXT && g_gl.WaitSemaphoreEXT;
    return g_gl.hasInterop;
}

std::mutex g_gfxQueueMutex;
std::mutex g_computeQueueMutex;
std::mutex g_presentQueueMutex;
std::mutex g_acquireQueueMutex;

VkInstance       g_vkInstance = VK_NULL_HANDLE;
VkPhysicalDevice g_vkPhysDev  = VK_NULL_HANDLE;
VkDevice         g_vkDevice   = VK_NULL_HANDLE;
Adapter          g_glvkAdapter;
float            g_glvkTimestampPeriodNs = 0.0f;
uint32_t         g_glvkTimestampBits = 0;

VkQueue  g_gfxQueue     = VK_NULL_HANDLE;
uint32_t g_gfxFam       = 0;
VkQueue  g_computeQueue = VK_NULL_HANDLE;
uint32_t g_computeFam   = 0;
VkQueue  g_presentQueue = VK_NULL_HANDLE;
uint32_t g_presentFam   = 0;
VkQueue  g_acquireQueue = VK_NULL_HANDLE;
uint32_t g_acquireFam   = 0;

bool     g_hasAntiLag2   = false;
bool     g_hasCoopMatrix = false;
bool     g_hasFloat16    = false;
bool     g_hasExtMem     = false;
bool     g_hasExtSem     = false;
bool     g_hasMemBudget  = false;
PFN_vkAntiLagUpdateAMD g_vkAntiLagUpdateAMD = nullptr;
AntiLagFrame g_antiLagFrame;

ffxContext g_fsrContext = nullptr;
uint32_t   g_ctxRenderW = 0, g_ctxRenderH = 0, g_ctxUpscaleW = 0, g_ctxUpscaleH = 0, g_ctxFlags = 0;
uint64_t   g_ctxVersionId = 0;

HWND         g_mcHwnd = nullptr;
HWND         g_childHwnd = nullptr;
bool         g_childVisible = false;
bool         g_childClassRegistered = false;
VkSurfaceKHR g_surface = VK_NULL_HANDLE;

ffxContext     g_fgSwapchainContext = nullptr;
ffxContext     g_fgContext          = nullptr;
VkSwapchainKHR g_fgSwapchain        = VK_NULL_HANDLE;
uint32_t       g_fgSwapchainW = 0, g_fgSwapchainH = 0;
uint32_t       g_fgSwapchainVsync = 0;
uint32_t       g_fgDisplayW = 0, g_fgDisplayH = 0;
uint32_t       g_fgMaxRenderW = 0, g_fgMaxRenderH = 0;
uint32_t       g_fgFlags = 0;
VkFormat       g_fgBackBufferVkFmt = VK_FORMAT_B8G8R8A8_UNORM;
std::vector<VkImage> g_swapchainImages;
ffxQueryDescSwapchainReplacementFunctionsVK g_fgFuncs{};

std::atomic<bool> g_fgSwapchainActive{false};
std::atomic<bool> g_fgPreparedThisFrame{false};
std::atomic<bool> g_fgEnabledNow{false};
std::atomic<bool> g_fgResetThisFrame{true};
uint64_t g_fgFrameId = 0;
int32_t  g_fgLastRc  = -1;

struct VkFuncs {
    PFN_vkGetPhysicalDeviceProperties             GetPhysProps = nullptr;
    PFN_vkGetPhysicalDeviceProperties2            GetPhysProps2 = nullptr;
    PFN_vkGetPhysicalDeviceMemoryProperties       GetPhysMemProps = nullptr;
    PFN_vkGetPhysicalDeviceMemoryProperties2      GetPhysMemProps2 = nullptr;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties  GetQueueFamProps = nullptr;
    PFN_vkEnumerateDeviceExtensionProperties      EnumDevExts = nullptr;
    PFN_vkCreateDevice                            CreateDevice = nullptr;
    PFN_vkDestroyDevice                           DestroyDevice = nullptr;
    PFN_vkDestroyInstance                         DestroyInstance = nullptr;
    PFN_vkCreateWin32SurfaceKHR                   CreateWin32SurfaceKHR = nullptr;
    PFN_vkDestroySurfaceKHR                       DestroySurfaceKHR = nullptr;
    PFN_vkGetPhysicalDeviceSurfaceSupportKHR      GetSurfaceSupportKHR = nullptr;
    PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR GetSurfaceCapsKHR = nullptr;
    PFN_vkGetPhysicalDeviceSurfaceFormatsKHR      GetSurfaceFormatsKHR = nullptr;
    PFN_vkGetPhysicalDeviceSurfacePresentModesKHR GetSurfacePresentModesKHR = nullptr;

    PFN_vkGetDeviceQueue                          GetDeviceQueue = nullptr;
    PFN_vkDeviceWaitIdle                          DeviceWaitIdle = nullptr;
    PFN_vkQueueSubmit                             QueueSubmit = nullptr;
    PFN_vkQueueWaitIdle                           QueueWaitIdle = nullptr;
    PFN_vkCreateCommandPool                       CreateCommandPool = nullptr;
    PFN_vkDestroyCommandPool                      DestroyCommandPool = nullptr;
    PFN_vkResetCommandPool                        ResetCommandPool = nullptr;
    PFN_vkAllocateCommandBuffers                  AllocateCommandBuffers = nullptr;
    PFN_vkBeginCommandBuffer                      BeginCommandBuffer = nullptr;
    PFN_vkEndCommandBuffer                        EndCommandBuffer = nullptr;
    PFN_vkCreateFence                             CreateFence = nullptr;
    PFN_vkDestroyFence                            DestroyFence = nullptr;
    PFN_vkWaitForFences                           WaitForFences = nullptr;
    PFN_vkResetFences                             ResetFences = nullptr;
    PFN_vkCreateSemaphore                         CreateSemaphore = nullptr;
    PFN_vkDestroySemaphore                        DestroySemaphore = nullptr;
    PFN_vkGetSemaphoreWin32HandleKHR              GetSemaphoreWin32HandleKHR = nullptr;
    PFN_vkGetMemoryWin32HandleKHR                 GetMemoryWin32HandleKHR = nullptr;

    PFN_vkCreateImage                             CreateImage = nullptr;
    PFN_vkDestroyImage                            DestroyImage = nullptr;
    PFN_vkGetImageMemoryRequirements              GetImageMemoryRequirements = nullptr;
    PFN_vkAllocateMemory                          AllocateMemory = nullptr;
    PFN_vkFreeMemory                              FreeMemory = nullptr;
    PFN_vkBindImageMemory                         BindImageMemory = nullptr;
    PFN_vkCreateImageView                         CreateImageView = nullptr;
    PFN_vkDestroyImageView                        DestroyImageView = nullptr;
    PFN_vkCreateSampler                           CreateSampler = nullptr;
    PFN_vkDestroySampler                          DestroySampler = nullptr;
    PFN_vkCreateShaderModule                      CreateShaderModule = nullptr;
    PFN_vkDestroyShaderModule                     DestroyShaderModule = nullptr;
    PFN_vkCreateDescriptorSetLayout               CreateDescriptorSetLayout = nullptr;
    PFN_vkDestroyDescriptorSetLayout              DestroyDescriptorSetLayout = nullptr;
    PFN_vkCreatePipelineLayout                    CreatePipelineLayout = nullptr;
    PFN_vkDestroyPipelineLayout                   DestroyPipelineLayout = nullptr;
    PFN_vkCreateComputePipelines                  CreateComputePipelines = nullptr;
    PFN_vkDestroyPipeline                         DestroyPipeline = nullptr;
    PFN_vkCreateDescriptorPool                    CreateDescriptorPool = nullptr;
    PFN_vkDestroyDescriptorPool                   DestroyDescriptorPool = nullptr;
    PFN_vkAllocateDescriptorSets                  AllocateDescriptorSets = nullptr;
    PFN_vkUpdateDescriptorSets                    UpdateDescriptorSets = nullptr;
    PFN_vkCreateQueryPool                         CreateQueryPool = nullptr;
    PFN_vkDestroyQueryPool                        DestroyQueryPool = nullptr;
    PFN_vkGetQueryPoolResults                     GetQueryPoolResults = nullptr;

    PFN_vkCmdPipelineBarrier                      CmdPipelineBarrier = nullptr;
    PFN_vkCmdBindPipeline                         CmdBindPipeline = nullptr;
    PFN_vkCmdBindDescriptorSets                   CmdBindDescriptorSets = nullptr;
    PFN_vkCmdPushConstants                        CmdPushConstants = nullptr;
    PFN_vkCmdDispatch                             CmdDispatch = nullptr;
    PFN_vkCmdCopyImage                            CmdCopyImage = nullptr;
    PFN_vkCmdBlitImage                            CmdBlitImage = nullptr;
    PFN_vkCmdResetQueryPool                       CmdResetQueryPool = nullptr;
    PFN_vkCmdWriteTimestamp                       CmdWriteTimestamp = nullptr;

    PFN_vkCreateSwapchainKHR                      CreateSwapchainKHR = nullptr;
    PFN_vkDestroySwapchainKHR                     DestroySwapchainKHR = nullptr;
    PFN_vkGetSwapchainImagesKHR                   GetSwapchainImagesKHR = nullptr;
    PFN_vkAcquireNextImageKHR                     AcquireNextImageKHR = nullptr;
    PFN_vkQueuePresentKHR                         QueuePresentKHR = nullptr;
} g_vk;

struct SharedImage {
    VkImage        vkImage = VK_NULL_HANDLE;
    VkDeviceMemory vkMem   = VK_NULL_HANDLE;
    VkImageView    vkView  = VK_NULL_HANDLE;
    HANDLE         win32Handle = nullptr;
    HANDLE         importHandle = nullptr;
    GLuint         glMemObj = 0;
    GLuint         glTex    = 0;
    uint32_t       w = 0, h = 0;
    VkFormat       vkFmt = VK_FORMAT_UNDEFINED;
    GLenum         glInternalFmt = 0;
};

struct SharedSemaphore {
    VkSemaphore vkSem = VK_NULL_HANDLE;
    HANDLE      win32Handle = nullptr;
    HANDLE      importHandle = nullptr;
    GLuint      glSem = 0;
};

static constexpr uint32_t kFrameRing = 6;

struct GlVkPipelineRes {
    uint32_t renderW = 0, renderH = 0;
    uint32_t upscaleW = 0, upscaleH = 0;
    uint32_t hudlessW = 0, hudlessH = 0;
    VkFormat fgHudlessFmt = VK_FORMAT_UNDEFINED;

    SharedImage worldColor[kFrameRing];
    SharedImage worldDepthR32F[kFrameRing];
    SharedImage noHandDepthR32F[kFrameRing];
    SharedImage upscaledColor[kFrameRing];
    SharedImage finalBackbuffer[kFrameRing];

    SharedSemaphore semGlToVkWorld[kFrameRing];
    SharedSemaphore semVkToGlUpscale[kFrameRing];
    SharedSemaphore semGlToVkPresent[kFrameRing];

    VkImage mvImage[kFrameRing] = {};        VkDeviceMemory mvMem[kFrameRing] = {};        VkImageView mvView[kFrameRing] = {};
    VkImage outImage[kFrameRing] = {};       VkDeviceMemory outMem[kFrameRing] = {};       VkImageView outView[kFrameRing] = {};
    VkImage fgMvImage[kFrameRing] = {};      VkDeviceMemory fgMvMem[kFrameRing] = {};      VkImageView fgMvView[kFrameRing] = {};
    VkImage fgDepthImage[kFrameRing] = {};   VkDeviceMemory fgDepthMem[kFrameRing] = {};   VkImageView fgDepthView[kFrameRing] = {};
    VkImage fgHudlessImage[kFrameRing] = {}; VkDeviceMemory fgHudlessMem[kFrameRing] = {}; VkImageView fgHudlessView[kFrameRing] = {};

    VkSampler             nearestSampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout descSetLayout  = VK_NULL_HANDLE;
    VkPipelineLayout      pipeLayout     = VK_NULL_HANDLE;
    VkPipeline            mvPipeline     = VK_NULL_HANDLE;
    VkDescriptorPool      descPool       = VK_NULL_HANDLE;
    VkDescriptorSet       descSet[kFrameRing] = {};

    bool ringReady = false;
    VkCommandPool   worldCmdPool[kFrameRing]   = {};
    VkCommandBuffer worldCmdBuf[kFrameRing]    = {};
    VkFence         worldFence[kFrameRing]     = {};
    uint32_t        worldRingIdx = 0;

    VkCommandPool   presentCmdPool[kFrameRing] = {};
    VkCommandBuffer presentCmdBuf[kFrameRing]  = {};
    VkFence         presentFence[kFrameRing]   = {};
    VkSemaphore     imgAvailSem[kFrameRing]    = {};
    VkSemaphore     renderDoneSem[kFrameRing]  = {};
    uint32_t        presentRingIdx = 0;

    VkQueryPool tsPool = VK_NULL_HANDLE;
    bool tsHasData[kFrameRing] = {};
    float lastGpuMs = 0.0f;

    GLuint glCopyReadFbo = 0;
    GLuint glCopyDrawFbo = 0;
    GLuint glDepthCopyProg = 0;
} g_res;

std::atomic<bool> g_initialized{false};
bool g_skipPresent = false;
constexpr uint64_t kWaitNs = 1'000'000'000ULL;

std::mutex& mutexForQueue(VkQueue) {
    return g_gfxQueueMutex;
}

VkResult ffxGameQueueSubmit(uint32_t count, const VkSubmitInfo* pSubmits, VkFence fence) {
    if (!g_vk.QueueSubmit || !g_gfxQueue) return VK_ERROR_DEVICE_LOST;
    std::lock_guard<std::mutex> ql(mutexForQueue(g_gfxQueue));
    return g_vk.QueueSubmit(g_gfxQueue, count, pSubmits, fence);
}

VkResult ffxComputeQueueSubmit(uint32_t count, const VkSubmitInfo* pSubmits, VkFence fence) {
    if (!g_vk.QueueSubmit || !g_computeQueue) return VK_ERROR_DEVICE_LOST;
    std::lock_guard<std::mutex> ql(mutexForQueue(g_computeQueue));
    return g_vk.QueueSubmit(g_computeQueue, count, pSubmits, fence);
}

VkResult ffxPresentQueueSubmit(uint32_t count, const VkSubmitInfo* pSubmits, VkFence fence) {
    if (!g_vk.QueueSubmit || !g_presentQueue) return VK_ERROR_DEVICE_LOST;
    std::lock_guard<std::mutex> ql(mutexForQueue(g_presentQueue));
    return g_vk.QueueSubmit(g_presentQueue, count, pSubmits, fence);
}

VkResult ffxAcquireQueueSubmit(uint32_t count, const VkSubmitInfo* pSubmits, VkFence fence) {
    if (!g_vk.QueueSubmit || !g_acquireQueue) return VK_ERROR_DEVICE_LOST;
    std::lock_guard<std::mutex> ql(mutexForQueue(g_acquireQueue));
    return g_vk.QueueSubmit(g_acquireQueue, count, pSubmits, fence);
}

void safeDeviceWaitIdle() {
    if (!g_vkDevice || !g_vk.DeviceWaitIdle) return;
    std::scoped_lock ql(g_gfxQueueMutex, g_computeQueueMutex, g_presentQueueMutex, g_acquireQueueMutex);
    g_vk.DeviceWaitIdle(g_vkDevice);
}

void drainFgPresentsLocked() {
    if (g_fgSwapchainActive.load() && g_fgSwapchain != VK_NULL_HANDLE) {
        if (g_fgContext && g_ffxConfigure && g_fgEnabledNow.load()) {
            ffxConfigureDescFrameGeneration fgCfg{};
            fgCfg.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
            fgCfg.swapChain = reinterpret_cast<void*>(g_fgSwapchain);
            fgCfg.frameGenerationEnabled = false;
            fgCfg.frameID = ++g_fgFrameId;
            g_ffxConfigure(&g_fgContext, &fgCfg.header);
        }
        if (g_fgSwapchainContext && g_ffxDispatch) {
            ffxDispatchDescFrameGenerationSwapChainWaitForPresentsVK waitDesc{};
            waitDesc.header.type = FFX_API_DISPATCH_DESC_TYPE_FGSWAPCHAIN_WAIT_FOR_PRESENTS_VK;
            g_ffxDispatch(&g_fgSwapchainContext, &waitDesc.header);
        }
        g_fgEnabledNow.store(false);
        g_fgPreparedThisFrame.store(false);
        g_fgResetThisFrame.store(true);
    }
}

struct GlDeviceIdentity {
    uint8_t luid[VK_LUID_SIZE]{}, uuid[VK_UUID_SIZE]{};
    bool hasLuid = false, hasUuid = false;

    bool read() {
        if (!ensureGlLoaded()) return false;
        auto get = loadGlProc<void (APIENTRY*)(GLenum, unsigned char*)>("glGetUnsignedBytevEXT");
        auto getIndexed = loadGlProc<void (APIENTRY*)(GLenum, GLuint, unsigned char*)>("glGetUnsignedBytei_vEXT");
        constexpr GLenum deviceLuid = 0x9599, deviceUuid = 0x9597;
        for (int i = 0; i < 16 && g_gl.GetError(); ++i) {}
        if (get) {
            get(deviceLuid, luid);
            hasLuid = !g_gl.GetError() && std::any_of(luid, luid + sizeof(luid), [](auto b){ return b != 0; });
        }
        if (getIndexed) {
            getIndexed(deviceUuid, 0, uuid);
            hasUuid = !g_gl.GetError() && std::any_of(uuid, uuid + sizeof(uuid), [](auto b){ return b != 0; });
        }
        return hasLuid || hasUuid;
    }

    bool matches(const Adapter& adapter) const {
        return adapter.matches(hasLuid ? luid : nullptr, hasUuid ? uuid : nullptr);
    }
};

bool ensureVulkanDeviceLocked() {
    if (g_vkDevice != VK_NULL_HANDLE) return true;

    struct ScopedEnvOverride {
        const char* name;
        std::string prev;
        bool hadPrev = false;
        ScopedEnvOverride(const char* n, const char* val) : name(n) {
            char buf[256] = {};
            DWORD len = GetEnvironmentVariableA(name, buf, sizeof(buf));
            if (len > 0 && len < sizeof(buf)) { hadPrev = true; prev.assign(buf, len); }
            SetEnvironmentVariableA(name, val);
        }
        ~ScopedEnvOverride() {
            SetEnvironmentVariableA(name, hadPrev ? prev.c_str() : nullptr);
        }
    };
    ScopedEnvOverride envNoRtss("DISABLE_RTSS_LAYER", "1");
    ScopedEnvOverride envNoImplicit("VK_LOADER_LAYERS_DISABLE", "~implicit~");

    if (!ensureVulkanLoader()) return false;

    auto pfnCreateInstance = loadInstanceProc<PFN_vkCreateInstance>(VK_NULL_HANDLE, "vkCreateInstance");
    if (!pfnCreateInstance) return false;

    const char* instExts[] = {
        VK_KHR_SURFACE_EXTENSION_NAME,
        VK_KHR_WIN32_SURFACE_EXTENSION_NAME,
        VK_KHR_EXTERNAL_MEMORY_CAPABILITIES_EXTENSION_NAME,
        VK_KHR_EXTERNAL_SEMAPHORE_CAPABILITIES_EXTENSION_NAME,
    };

    VkApplicationInfo appInfo{};
    appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pApplicationName = "RDNA4Boost";
    appInfo.applicationVersion = VK_MAKE_VERSION(0, 5, 0);
    appInfo.pEngineName = "RDNA4BoostGlVk";
    appInfo.engineVersion = VK_MAKE_VERSION(0, 5, 0);
    appInfo.apiVersion = VK_API_VERSION_1_3;

    VkInstanceCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.pApplicationInfo = &appInfo;
    ici.enabledExtensionCount = static_cast<uint32_t>(sizeof(instExts) / sizeof(instExts[0]));
    ici.ppEnabledExtensionNames = instExts;

    if (!g_vkInstance && pfnCreateInstance(&ici, nullptr, &g_vkInstance) != VK_SUCCESS) {
        return false;
    }

    auto pfnEnumPhys = loadInstanceProc<PFN_vkEnumeratePhysicalDevices>(g_vkInstance, "vkEnumeratePhysicalDevices");
    g_vk.GetPhysProps              = loadInstanceProc<PFN_vkGetPhysicalDeviceProperties>(g_vkInstance, "vkGetPhysicalDeviceProperties");
    g_vk.GetPhysProps2             = loadInstanceProc<PFN_vkGetPhysicalDeviceProperties2>(g_vkInstance, "vkGetPhysicalDeviceProperties2");
    g_vk.GetPhysMemProps           = loadInstanceProc<PFN_vkGetPhysicalDeviceMemoryProperties>(g_vkInstance, "vkGetPhysicalDeviceMemoryProperties");
    g_vk.GetPhysMemProps2          = loadInstanceProc<PFN_vkGetPhysicalDeviceMemoryProperties2>(g_vkInstance, "vkGetPhysicalDeviceMemoryProperties2");
    g_vk.GetQueueFamProps          = loadInstanceProc<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(g_vkInstance, "vkGetPhysicalDeviceQueueFamilyProperties");
    g_vk.EnumDevExts               = loadInstanceProc<PFN_vkEnumerateDeviceExtensionProperties>(g_vkInstance, "vkEnumerateDeviceExtensionProperties");
    g_vk.CreateDevice              = loadInstanceProc<PFN_vkCreateDevice>(g_vkInstance, "vkCreateDevice");
    g_vk.DestroyDevice             = loadInstanceProc<PFN_vkDestroyDevice>(g_vkInstance, "vkDestroyDevice");
    g_vk.DestroyInstance           = loadInstanceProc<PFN_vkDestroyInstance>(g_vkInstance, "vkDestroyInstance");
    g_vk.CreateWin32SurfaceKHR     = loadInstanceProc<PFN_vkCreateWin32SurfaceKHR>(g_vkInstance, "vkCreateWin32SurfaceKHR");
    g_vk.DestroySurfaceKHR         = loadInstanceProc<PFN_vkDestroySurfaceKHR>(g_vkInstance, "vkDestroySurfaceKHR");
    g_vk.GetSurfaceSupportKHR      = loadInstanceProc<PFN_vkGetPhysicalDeviceSurfaceSupportKHR>(g_vkInstance, "vkGetPhysicalDeviceSurfaceSupportKHR");
    g_vk.GetSurfaceCapsKHR         = loadInstanceProc<PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR>(g_vkInstance, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
    g_vk.GetSurfaceFormatsKHR      = loadInstanceProc<PFN_vkGetPhysicalDeviceSurfaceFormatsKHR>(g_vkInstance, "vkGetPhysicalDeviceSurfaceFormatsKHR");
    g_vk.GetSurfacePresentModesKHR = loadInstanceProc<PFN_vkGetPhysicalDeviceSurfacePresentModesKHR>(g_vkInstance, "vkGetPhysicalDeviceSurfacePresentModesKHR");

    uint32_t devCount = 0;
    pfnEnumPhys(g_vkInstance, &devCount, nullptr);
    if (devCount == 0) return false;
    std::vector<VkPhysicalDevice> devs(devCount);
    pfnEnumPhys(g_vkInstance, &devCount, devs.data());

    if (!g_vk.GetPhysProps2) return false;
    GlDeviceIdentity gl;
    auto opengl = GetModuleHandleW(L"opengl32.dll");
    auto current = opengl ? reinterpret_cast<HGLRC(WINAPI*)()>(GetProcAddress(opengl, "wglGetCurrentContext")) : nullptr;
    bool withGl = current && current();
    if (withGl && !gl.read()) return false;

    g_vkPhysDev = VK_NULL_HANDLE;
    for (auto device : devs) {
        Adapter candidate;
        candidate.read(device, g_vk.GetPhysProps2);
        if (candidate.props.vendorID != 0x1002 || (withGl && !gl.matches(candidate))) continue;
        if (!g_vkPhysDev || candidate.props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
            g_vkPhysDev = device;
            g_glvkAdapter = candidate;
            if (withGl || candidate.props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) break;
        }
    }
    if (!g_vkPhysDev) return false;
    g_glvkTimestampPeriodNs = g_glvkAdapter.props.limits.timestampPeriod;

    uint32_t extCount = 0;
    g_vk.EnumDevExts(g_vkPhysDev, nullptr, &extCount, nullptr);
    std::vector<VkExtensionProperties> avail(extCount);
    if (extCount > 0) g_vk.EnumDevExts(g_vkPhysDev, nullptr, &extCount, avail.data());
    auto hasExt = [&](const char* name) {
        for (const auto& e : avail) {
            if (std::strcmp(e.extensionName, name) == 0) return true;
        }
        return false;
    };

    std::vector<const char*> enabledExts;
    const char* desired[] = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME,
        VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME,
        VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME,
        VK_KHR_EXTERNAL_SEMAPHORE_EXTENSION_NAME,
        VK_KHR_EXTERNAL_SEMAPHORE_WIN32_EXTENSION_NAME,
        VK_KHR_DEDICATED_ALLOCATION_EXTENSION_NAME,
        VK_KHR_GET_MEMORY_REQUIREMENTS_2_EXTENSION_NAME,
        VK_AMD_ANTI_LAG_EXTENSION_NAME,
        VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME,
        VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME,
        VK_KHR_16BIT_STORAGE_EXTENSION_NAME,
        VK_KHR_8BIT_STORAGE_EXTENSION_NAME,
        VK_KHR_SHADER_SUBGROUP_EXTENDED_TYPES_EXTENSION_NAME,
        VK_EXT_MEMORY_BUDGET_EXTENSION_NAME,
        VK_AMD_SHADER_CORE_PROPERTIES_EXTENSION_NAME,
        VK_AMD_SHADER_CORE_PROPERTIES_2_EXTENSION_NAME,
    };
    for (const char* d : desired) {
        if (hasExt(d)) enabledExts.push_back(d);
    }

    g_glvkAdapter.read(g_vkPhysDev, g_vk.GetPhysProps2, hasExt(VK_EXT_PCI_BUS_INFO_EXTENSION_NAME));
    // Sync shared DXGI/ADL2 telemetry adapter to the exact GL-matched GPU
    g_adapter = g_glvkAdapter;
    g_amdDeviceId = g_glvkAdapter.props.deviceID;
    resetTelemetryAdaptersLocked();

    auto getFeatures = loadInstanceProc<PFN_vkGetPhysicalDeviceFeatures2>(g_vkInstance, "vkGetPhysicalDeviceFeatures2");
    if (!getFeatures || !hasExt(VK_KHR_SWAPCHAIN_EXTENSION_NAME)) return false;
    Features features;
    features.query(g_vkPhysDev, getFeatures, hasExt(VK_AMD_ANTI_LAG_EXTENSION_NAME),
                   hasExt(VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME));
    g_hasAntiLag2   = features.lag.antiLag != 0;
    g_hasCoopMatrix = features.matrix.cooperativeMatrix != 0;
    g_hasFloat16    = features.v12.shaderFloat16 != 0;
    g_hasExtMem     = hasExt(VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME);
    g_hasExtSem     = hasExt(VK_KHR_EXTERNAL_SEMAPHORE_WIN32_EXTENSION_NAME);
    g_hasMemBudget  = hasExt(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);

    uint32_t qfCount = 0;
    g_vk.GetQueueFamProps(g_vkPhysDev, &qfCount, nullptr);
    std::vector<VkQueueFamilyProperties> qfps(qfCount);
    g_vk.GetQueueFamProps(g_vkPhysDev, &qfCount, qfps.data());

    g_gfxFam = UINT32_MAX;
    constexpr VkQueueFlags required = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
    for (uint32_t i = 0; i < qfCount; ++i) {
        if (qfps[i].queueCount && (qfps[i].queueFlags & required) == required) { g_gfxFam = i; break; }
    }
    if (g_gfxFam == UINT32_MAX) return false;
    g_glvkTimestampBits = qfps[g_gfxFam].timestampValidBits;
    g_computeFam = g_gfxFam;
    for (uint32_t i = 0; i < qfCount; ++i) {
        if (i != g_gfxFam && (qfps[i].queueFlags & VK_QUEUE_COMPUTE_BIT)) { g_computeFam = i; break; }
    }

    uint32_t gfxQCount = 1, compQCount = 0;
    uint32_t gfxIdx = 0, compIdx = 0, presIdx = 0, acqIdx = 0;
    if (g_computeFam != g_gfxFam && qfps[g_computeFam].queueCount >= 3) {
        compQCount = 3; compIdx = 0; g_presentFam = g_computeFam; presIdx = 1; g_acquireFam = g_computeFam; acqIdx = 2;
    } else if (g_computeFam != g_gfxFam && qfps[g_computeFam].queueCount >= 2) {
        compQCount = 2; compIdx = 0; g_presentFam = g_computeFam; presIdx = 1; g_acquireFam = g_computeFam; acqIdx = 1;
    } else if (g_computeFam != g_gfxFam && qfps[g_computeFam].queueCount >= 1) {
        compQCount = 1; compIdx = 0;
        if (qfps[g_gfxFam].queueCount >= 2) {
            gfxQCount = 2; g_presentFam = g_gfxFam; presIdx = 1;
        } else {
            g_presentFam = g_computeFam; presIdx = 0;
        }
        g_acquireFam = g_presentFam; acqIdx = presIdx;
    } else {
        g_computeFam = g_presentFam = g_acquireFam = g_gfxFam;
        gfxQCount = std::min<uint32_t>(3, qfps[g_gfxFam].queueCount);
        compIdx = (gfxQCount >= 2) ? 1 : 0;
        presIdx = (gfxQCount >= 3) ? 2 : compIdx;
        acqIdx = presIdx;
    }

    float prios[3] = { 1.0f, 1.0f, 1.0f };
    std::vector<VkDeviceQueueCreateInfo> qcis;
    VkDeviceQueueCreateInfo qGfx{};
    qGfx.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qGfx.queueFamilyIndex = g_gfxFam;
    qGfx.queueCount = gfxQCount;
    qGfx.pQueuePriorities = prios;
    qcis.push_back(qGfx);
    if (compQCount > 0) {
        VkDeviceQueueCreateInfo qComp{};
        qComp.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        qComp.queueFamilyIndex = g_computeFam;
        qComp.queueCount = compQCount;
        qComp.pQueuePriorities = prios;
        qcis.push_back(qComp);
    }

    VkDeviceCreateInfo dci{};
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.pNext = &features.v12;
    dci.queueCreateInfoCount = static_cast<uint32_t>(qcis.size());
    dci.pQueueCreateInfos = qcis.data();
    dci.enabledExtensionCount = static_cast<uint32_t>(enabledExts.size());
    dci.ppEnabledExtensionNames = enabledExts.data();
    dci.pEnabledFeatures = &features.base;

    if (g_vk.CreateDevice(g_vkPhysDev, &dci, nullptr, &g_vkDevice) != VK_SUCCESS) {
        return false;
    }

#define LDEV(name) g_vk.name = loadDeviceProc<PFN_vk##name>(g_vkDevice, "vk" #name)
    LDEV(GetDeviceQueue);
    LDEV(DeviceWaitIdle);
    LDEV(QueueSubmit);
    LDEV(QueueWaitIdle);
    LDEV(CreateCommandPool);
    LDEV(DestroyCommandPool);
    LDEV(ResetCommandPool);
    LDEV(AllocateCommandBuffers);
    LDEV(BeginCommandBuffer);
    LDEV(EndCommandBuffer);
    LDEV(CreateFence);
    LDEV(DestroyFence);
    LDEV(WaitForFences);
    LDEV(ResetFences);
    LDEV(CreateSemaphore);
    LDEV(DestroySemaphore);
    LDEV(GetSemaphoreWin32HandleKHR);
    LDEV(GetMemoryWin32HandleKHR);
    LDEV(CreateImage);
    LDEV(DestroyImage);
    LDEV(GetImageMemoryRequirements);
    LDEV(AllocateMemory);
    LDEV(FreeMemory);
    LDEV(BindImageMemory);
    LDEV(CreateImageView);
    LDEV(DestroyImageView);
    LDEV(CreateSampler);
    LDEV(DestroySampler);
    LDEV(CreateShaderModule);
    LDEV(DestroyShaderModule);
    LDEV(CreateDescriptorSetLayout);
    LDEV(DestroyDescriptorSetLayout);
    LDEV(CreatePipelineLayout);
    LDEV(DestroyPipelineLayout);
    LDEV(CreateComputePipelines);
    LDEV(DestroyPipeline);
    LDEV(CreateDescriptorPool);
    LDEV(DestroyDescriptorPool);
    LDEV(AllocateDescriptorSets);
    LDEV(UpdateDescriptorSets);
    LDEV(CreateQueryPool);
    LDEV(DestroyQueryPool);
    LDEV(GetQueryPoolResults);
    LDEV(CmdPipelineBarrier);
    LDEV(CmdBindPipeline);
    LDEV(CmdBindDescriptorSets);
    LDEV(CmdPushConstants);
    LDEV(CmdDispatch);
    LDEV(CmdCopyImage);
    LDEV(CmdBlitImage);
    LDEV(CmdResetQueryPool);
    LDEV(CmdWriteTimestamp);
    LDEV(CreateSwapchainKHR);
    LDEV(DestroySwapchainKHR);
    LDEV(GetSwapchainImagesKHR);
    LDEV(AcquireNextImageKHR);
    LDEV(QueuePresentKHR);
#undef LDEV

    g_vk.GetDeviceQueue(g_vkDevice, g_gfxFam, gfxIdx, &g_gfxQueue);
    g_vk.GetDeviceQueue(g_vkDevice, g_computeFam, compIdx, &g_computeQueue);
    g_vk.GetDeviceQueue(g_vkDevice, g_presentFam, presIdx, &g_presentQueue);
    g_vk.GetDeviceQueue(g_vkDevice, g_acquireFam, acqIdx, &g_acquireQueue);

    g_vkAntiLagUpdateAMD = nullptr;
    if (g_hasAntiLag2) {
        g_vkAntiLagUpdateAMD = loadDeviceProc<PFN_vkAntiLagUpdateAMD>(g_vkDevice, "vkAntiLagUpdateAMD");
    }

    return true;
}

bool createFrameRingLocked() {
    for (uint32_t i = 0; i < kFrameRing; ++i) {
        VkCommandPoolCreateInfo cpci{};
        cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        cpci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        cpci.queueFamilyIndex = g_gfxFam;
        if (g_vk.CreateCommandPool(g_vkDevice, &cpci, nullptr, &g_res.worldCmdPool[i]) != VK_SUCCESS) return false;
        if (g_vk.CreateCommandPool(g_vkDevice, &cpci, nullptr, &g_res.presentCmdPool[i]) != VK_SUCCESS) return false;

        VkCommandBufferAllocateInfo cbai{};
        cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cbai.commandBufferCount = 1;
        cbai.commandPool = g_res.worldCmdPool[i];
        if (g_vk.AllocateCommandBuffers(g_vkDevice, &cbai, &g_res.worldCmdBuf[i]) != VK_SUCCESS) return false;
        cbai.commandPool = g_res.presentCmdPool[i];
        if (g_vk.AllocateCommandBuffers(g_vkDevice, &cbai, &g_res.presentCmdBuf[i]) != VK_SUCCESS) return false;

        VkFenceCreateInfo fci{};
        fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        if (g_vk.CreateFence(g_vkDevice, &fci, nullptr, &g_res.worldFence[i]) != VK_SUCCESS) return false;
        if (g_vk.CreateFence(g_vkDevice, &fci, nullptr, &g_res.presentFence[i]) != VK_SUCCESS) return false;

        VkSemaphoreCreateInfo sci{};
        sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        if (g_vk.CreateSemaphore(g_vkDevice, &sci, nullptr, &g_res.imgAvailSem[i]) != VK_SUCCESS) return false;
        if (g_vk.CreateSemaphore(g_vkDevice, &sci, nullptr, &g_res.renderDoneSem[i]) != VK_SUCCESS) return false;
    }
    return true;
}

bool createDeviceImage(uint32_t w, uint32_t h, VkFormat fmt, VkImageUsageFlags usage,
                       VkImage* outImg, VkDeviceMemory* outMem, VkImageView* outView) {
    VkImageCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = fmt;
    ici.extent = { w, h, 1 };
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = usage;
    ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (g_vk.CreateImage(g_vkDevice, &ici, nullptr, outImg) != VK_SUCCESS) return false;

    VkMemoryRequirements req{};
    g_vk.GetImageMemoryRequirements(g_vkDevice, *outImg, &req);
    uint32_t mt = findDeviceLocalMemoryType(g_vkPhysDev, g_vk.GetPhysMemProps, req.memoryTypeBits);
    if (mt == UINT32_MAX) return false;

    VkMemoryAllocateInfo mai{};
    mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = mt;
    if (g_vk.AllocateMemory(g_vkDevice, &mai, nullptr, outMem) != VK_SUCCESS) return false;
    if (g_vk.BindImageMemory(g_vkDevice, *outImg, *outMem, 0) != VK_SUCCESS) return false;

    VkImageViewCreateInfo ivci{};
    ivci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    ivci.image = *outImg;
    ivci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    ivci.format = fmt;
    ivci.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    return g_vk.CreateImageView(g_vkDevice, &ivci, nullptr, outView) == VK_SUCCESS;
}

void destroySingleImage(VkImage& img, VkDeviceMemory& mem, VkImageView& view) {
    if (view) { g_vk.DestroyImageView(g_vkDevice, view, nullptr); view = VK_NULL_HANDLE; }
    if (img)  { g_vk.DestroyImage(g_vkDevice, img, nullptr); img = VK_NULL_HANDLE; }
    if (mem)  { g_vk.FreeMemory(g_vkDevice, mem, nullptr); mem = VK_NULL_HANDLE; }
}

bool createSharedImage(SharedImage& s, uint32_t w, uint32_t h, VkFormat vkFmt, GLenum glInternalFmt, VkImageUsageFlags usage, bool importToGl) {
    VkExternalMemoryImageCreateInfo emici{};
    emici.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO;
    emici.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;

    VkImageCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ici.pNext = &emici;
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = vkFmt;
    ici.extent = { w, h, 1 };
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = usage;
    ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (g_vk.CreateImage(g_vkDevice, &ici, nullptr, &s.vkImage) != VK_SUCCESS) return false;

    VkMemoryRequirements req{};
    g_vk.GetImageMemoryRequirements(g_vkDevice, s.vkImage, &req);
    uint32_t mt = findDeviceLocalMemoryType(g_vkPhysDev, g_vk.GetPhysMemProps, req.memoryTypeBits);
    if (mt == UINT32_MAX) return false;

    VkExportMemoryAllocateInfo emai{};
    emai.sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO;
    emai.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;

    VkMemoryDedicatedAllocateInfo mdai{};
    mdai.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO;
    mdai.pNext = &emai;
    mdai.image = s.vkImage;

    VkMemoryAllocateInfo mai{};
    mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.pNext = &mdai;
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = mt;
    if (g_vk.AllocateMemory(g_vkDevice, &mai, nullptr, &s.vkMem) != VK_SUCCESS) return false;
    if (g_vk.BindImageMemory(g_vkDevice, s.vkImage, s.vkMem, 0) != VK_SUCCESS) return false;

    VkImageViewCreateInfo ivci{};
    ivci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    ivci.image = s.vkImage;
    ivci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    ivci.format = vkFmt;
    ivci.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    if (g_vk.CreateImageView(g_vkDevice, &ivci, nullptr, &s.vkView) != VK_SUCCESS) return false;

    VkMemoryGetWin32HandleInfoKHR ghi{};
    ghi.sType = VK_STRUCTURE_TYPE_MEMORY_GET_WIN32_HANDLE_INFO_KHR;
    ghi.memory = s.vkMem;
    ghi.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
    if (!g_vk.GetMemoryWin32HandleKHR || g_vk.GetMemoryWin32HandleKHR(g_vkDevice, &ghi, &s.win32Handle) != VK_SUCCESS || !s.win32Handle) {
        return false;
    }

    s.w = w;
    s.h = h;
    s.vkFmt = vkFmt;
    s.glInternalFmt = glInternalFmt;

    if (importToGl && g_gl.hasInterop) {
        if (!DuplicateHandle(GetCurrentProcess(), s.win32Handle, GetCurrentProcess(),
                             &s.importHandle, 0, FALSE, DUPLICATE_SAME_ACCESS)) return false;
        GLint prevActive = 0, prevTex2D = 0;
        g_gl.GetIntegerv(GL_ACTIVE_TEXTURE, &prevActive);
        g_gl.ActiveTexture(GL_TEXTURE0);
        g_gl.GetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex2D);

        g_gl.CreateMemoryObjectsEXT(1, &s.glMemObj);
        GLint dedicated = GL_TRUE;
        g_gl.MemoryObjectParameterivEXT(s.glMemObj, GL_DEDICATED_MEMORY_OBJECT_EXT, &dedicated);
        g_gl.ImportMemoryWin32HandleEXT(s.glMemObj, req.size, GL_HANDLE_TYPE_OPAQUE_WIN32_EXT, s.importHandle);

        g_gl.GenTextures(1, &s.glTex);
        g_gl.BindTexture(GL_TEXTURE_2D, s.glTex);
        g_gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_TILING_EXT, GL_OPTIMAL_TILING_EXT);
        g_gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        g_gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        g_gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        g_gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        g_gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
        g_gl.TexStorageMem2DEXT(GL_TEXTURE_2D, 1, glInternalFmt, static_cast<GLsizei>(w), static_cast<GLsizei>(h), s.glMemObj, 0);

        g_gl.BindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTex2D));
        g_gl.ActiveTexture(static_cast<GLenum>(prevActive));
        if (!s.glMemObj || !s.glTex || g_gl.GetError() != 0) return false;
    }
    return true;
}

void destroySharedImage(SharedImage& s, bool destroyGl) {
    if (destroyGl && g_gl.loaded) {
        if (s.glTex) { g_gl.DeleteTextures(1, &s.glTex); s.glTex = 0; }
        if (s.glMemObj && g_gl.DeleteMemoryObjectsEXT) { g_gl.DeleteMemoryObjectsEXT(1, &s.glMemObj); s.glMemObj = 0; }
    } else {
        s.glTex = 0;
        s.glMemObj = 0;
    }
    if (s.importHandle) { CloseHandle(s.importHandle); s.importHandle = nullptr; }
    if (s.win32Handle) { CloseHandle(s.win32Handle); s.win32Handle = nullptr; }
    destroySingleImage(s.vkImage, s.vkMem, s.vkView);
    s.w = s.h = 0;
}

bool createSharedSemaphore(SharedSemaphore& ss, bool importToGl) {
    VkExportSemaphoreCreateInfo esci{};
    esci.sType = VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO;
    esci.handleTypes = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT;

    VkSemaphoreCreateInfo sci{};
    sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    sci.pNext = &esci;
    if (g_vk.CreateSemaphore(g_vkDevice, &sci, nullptr, &ss.vkSem) != VK_SUCCESS) return false;

    VkSemaphoreGetWin32HandleInfoKHR ghi{};
    ghi.sType = VK_STRUCTURE_TYPE_SEMAPHORE_GET_WIN32_HANDLE_INFO_KHR;
    ghi.semaphore = ss.vkSem;
    ghi.handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT;
    if (!g_vk.GetSemaphoreWin32HandleKHR || g_vk.GetSemaphoreWin32HandleKHR(g_vkDevice, &ghi, &ss.win32Handle) != VK_SUCCESS || !ss.win32Handle) {
        return false;
    }

    if (importToGl && g_gl.hasInterop) {
        g_gl.GenSemaphoresEXT(1, &ss.glSem);
        if (!DuplicateHandle(GetCurrentProcess(), ss.win32Handle, GetCurrentProcess(),
                             &ss.importHandle, 0, FALSE, DUPLICATE_SAME_ACCESS)) return false;
        g_gl.ImportSemaphoreWin32HandleEXT(ss.glSem, GL_HANDLE_TYPE_OPAQUE_WIN32_EXT, ss.importHandle);
        if (!ss.glSem || g_gl.GetError() != 0) return false;
    }
    return true;
}

void destroySharedSemaphore(SharedSemaphore& ss, bool destroyGl) {
    if (destroyGl && g_gl.loaded && ss.glSem && g_gl.DeleteSemaphoresEXT) {
        g_gl.DeleteSemaphoresEXT(1, &ss.glSem);
    }
    ss.glSem = 0;
    if (ss.importHandle) { CloseHandle(ss.importHandle); ss.importHandle = nullptr; }
    if (ss.win32Handle) { CloseHandle(ss.win32Handle); ss.win32Handle = nullptr; }
    if (ss.vkSem) { g_vk.DestroySemaphore(g_vkDevice, ss.vkSem, nullptr); ss.vkSem = VK_NULL_HANDLE; }
}

bool ensureGlHelpers() {
    if (!g_gl.hasInterop) return false;
    if (!g_res.glCopyReadFbo) g_gl.GenFramebuffers(1, &g_res.glCopyReadFbo);
    if (!g_res.glCopyDrawFbo) g_gl.GenFramebuffers(1, &g_res.glCopyDrawFbo);
    if (!g_res.glDepthCopyProg) {
        static const char* kDepthCopyGlsl =
            "#version 430 core\n"
            "layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;\n"
            "layout(binding = 0) uniform sampler2D uDepthSrc;\n"
            "layout(binding = 0, r32f) uniform writeonly image2D uDepthDst;\n"
            "void main() {\n"
            "    ivec2 p = ivec2(gl_GlobalInvocationID.xy);\n"
            "    ivec2 sz = imageSize(uDepthDst);\n"
            "    if (p.x >= sz.x || p.y >= sz.y) return;\n"
            "    float d = texelFetch(uDepthSrc, p, 0).r;\n"
            "    imageStore(uDepthDst, p, vec4(d, 0.0, 0.0, 0.0));\n"
            "}\n";
        GLuint sh = g_gl.CreateShader(GL_COMPUTE_SHADER);
        g_gl.ShaderSource(sh, 1, &kDepthCopyGlsl, nullptr);
        g_gl.CompileShader(sh);
        GLint ok = 0;
        g_gl.GetShaderiv(sh, GL_COMPILE_STATUS, &ok);
        if (ok) {
            GLuint prog = g_gl.CreateProgram();
            g_gl.AttachShader(prog, sh);
            g_gl.LinkProgram(prog);
            g_gl.GetProgramiv(prog, GL_LINK_STATUS, &ok);
            if (ok) g_res.glDepthCopyProg = prog;
            else g_gl.DeleteProgram(prog);
        }
        g_gl.DeleteShader(sh);
    }
    return g_res.glCopyReadFbo && g_res.glCopyDrawFbo && g_res.glDepthCopyProg;
}

VkImageMemoryBarrier makeBarrier(VkImage img, VkAccessFlags srcAccess, VkAccessFlags dstAccess,
                                 VkImageLayout oldLayout, VkImageLayout newLayout) {
    VkImageMemoryBarrier b{};
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.srcAccessMask = srcAccess;
    b.dstAccessMask = dstAccess;
    b.oldLayout = oldLayout;
    b.newLayout = newLayout;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img;
    b.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    return b;
}

ffxReturnCode_t fgDispatchCallback(ffxDispatchDescFrameGeneration* params, void* pUserCtx) {
    if (!params || !pUserCtx || !g_ffxDispatch) return FFX_API_RETURN_ERROR_PARAMETER;
    auto* ctxPtr = reinterpret_cast<ffxContext*>(pUserCtx);
    if (!ctxPtr || !(*ctxPtr)) return FFX_API_RETURN_ERROR_PARAMETER;
    params->backbufferTransferFunction = FFX_API_BACKBUFFER_TRANSFER_FUNCTION_SRGB;
    params->minMaxLuminance[0] = 0.0f;
    params->minMaxLuminance[1] = 1.0f;
    params->reset = g_fgResetThisFrame.exchange(false);
    return g_ffxDispatch(ctxPtr, &params->header);
}

LRESULT CALLBACK rdna4ChildWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_NCHITTEST:    return HTTRANSPARENT;
        case WM_ERASEBKGND:   return 1;
        case WM_MOUSEACTIVATE:return MA_NOACTIVATE;
        default:              return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

bool ensureChildWindowAndSurfaceLocked(HWND parentHwnd) {
    if (!parentHwnd || !IsWindow(parentHwnd)) return false;
    if (g_childHwnd && g_mcHwnd == parentHwnd && g_surface != VK_NULL_HANDLE) return true;

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    if (!g_childClassRegistered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_OWNDC;
        wc.lpfnWndProc = rdna4ChildWndProc;
        wc.hInstance = hInst;
        wc.lpszClassName = L"Rdna4BoostVkChildPresenter";
        RegisterClassExW(&wc);
        g_childClassRegistered = true;
    }

    RECT rc{};
    GetClientRect(parentHwnd, &rc);
    int w = std::max(1, static_cast<int>(rc.right - rc.left));
    int h = std::max(1, static_cast<int>(rc.bottom - rc.top));

    g_mcHwnd = parentHwnd;
    g_childHwnd = CreateWindowExW(
        WS_EX_NOPARENTNOTIFY | WS_EX_TRANSPARENT,
        L"Rdna4BoostVkChildPresenter",
        L"",
        WS_CHILD | WS_DISABLED | WS_CLIPSIBLINGS,
        0, 0, w, h,
        parentHwnd, nullptr, hInst, nullptr
    );
    if (!g_childHwnd) return false;
    g_childVisible = false;

    VkWin32SurfaceCreateInfoKHR sci{};
    sci.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
    sci.hinstance = hInst;
    sci.hwnd = g_childHwnd;
    if (!g_vk.CreateWin32SurfaceKHR || g_vk.CreateWin32SurfaceKHR(g_vkInstance, &sci, nullptr, &g_surface) != VK_SUCCESS) {
        DestroyWindow(g_childHwnd);
        g_childHwnd = nullptr;
        return false;
    }
    return true;
}

void destroyPresenterSwapchainLocked() {
    drainFgPresentsLocked();
    safeDeviceWaitIdle();
    auto destroyFn = g_fgFuncs.pOutDestroySwapchainFFXAPI;
    VkSwapchainKHR sc = g_fgSwapchain;

    if (g_fgContext && g_ffxDestroyContext) {
        g_ffxDestroyContext(&g_fgContext, nullptr);
        g_fgContext = nullptr;
    }
    if (g_fgSwapchainContext && g_ffxDestroyContext) {
        g_ffxDestroyContext(&g_fgSwapchainContext, nullptr);
        g_fgSwapchainContext = nullptr;
    }
    if (sc != VK_NULL_HANDLE) {
        if (destroyFn) destroyFn(g_vkDevice, sc, nullptr, sc);
        else if (g_vk.DestroySwapchainKHR) g_vk.DestroySwapchainKHR(g_vkDevice, sc, nullptr);
    }
    g_fgSwapchain = VK_NULL_HANDLE;
    g_fgSwapchainW = g_fgSwapchainH = 0;
    g_fgDisplayW = g_fgDisplayH = 0;
    g_fgMaxRenderW = g_fgMaxRenderH = g_fgFlags = 0;
    g_swapchainImages.clear();
    g_fgSwapchainActive.store(false);
    g_fgEnabledNow.store(false);
    g_fgPreparedThisFrame.store(false);
    std::memset(&g_fgFuncs, 0, sizeof(g_fgFuncs));
}

bool ensurePresenterSwapchainLocked(uint32_t desiredW, uint32_t desiredH, uint32_t vsync) {
    if (!g_surface || !g_vkDevice || !g_vkPhysDev || desiredW < 64 || desiredH < 64) return false;
    if (g_fgSwapchain != VK_NULL_HANDLE && g_fgSwapchainActive.load() &&
        g_fgSwapchainW == desiredW && g_fgSwapchainH == desiredH && g_fgSwapchainVsync == vsync) {
        return true;
    }

    destroyPresenterSwapchainLocked();

    if (g_childHwnd) {
        SetWindowPos(g_childHwnd, HWND_TOP, 0, 0, static_cast<int>(desiredW), static_cast<int>(desiredH),
                     SWP_NOACTIVATE | SWP_NOZORDER);
    }

    VkBool32 supported = VK_FALSE;
    if (!g_vk.GetSurfaceSupportKHR ||
        g_vk.GetSurfaceSupportKHR(g_vkPhysDev, g_presentFam, g_surface, &supported) != VK_SUCCESS ||
        !supported) return false;
    VkSurfaceCapabilitiesKHR caps{};
    if (g_vk.GetSurfaceCapsKHR(g_vkPhysDev, g_surface, &caps) != VK_SUCCESS) return false;
    uint32_t swW = (caps.currentExtent.width != UINT32_MAX && caps.currentExtent.width > 0)
        ? caps.currentExtent.width : std::clamp(desiredW, caps.minImageExtent.width, caps.maxImageExtent.width);
    uint32_t swH = (caps.currentExtent.height != UINT32_MAX && caps.currentExtent.height > 0)
        ? caps.currentExtent.height : std::clamp(desiredH, caps.minImageExtent.height, caps.maxImageExtent.height);
    if (swW < 64 || swH < 64) return false;

    uint32_t fmtCount = 0;
    g_vk.GetSurfaceFormatsKHR(g_vkPhysDev, g_surface, &fmtCount, nullptr);
    std::vector<VkSurfaceFormatKHR> fmts(fmtCount);
    if (fmtCount > 0) g_vk.GetSurfaceFormatsKHR(g_vkPhysDev, g_surface, &fmtCount, fmts.data());
    VkSurfaceFormatKHR chosenFmt = { VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR };
    for (const auto& f : fmts) {
        if ((f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) &&
            f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            chosenFmt = f;
            break;
        }
    }

    uint32_t pmCount = 0;
    g_vk.GetSurfacePresentModesKHR(g_vkPhysDev, g_surface, &pmCount, nullptr);
    std::vector<VkPresentModeKHR> pms(pmCount);
    if (pmCount > 0) g_vk.GetSurfacePresentModesKHR(g_vkPhysDev, g_surface, &pmCount, pms.data());
    VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR;
    if (!vsync) {
        for (auto pm : pms) {
            if (pm == VK_PRESENT_MODE_IMMEDIATE_KHR) { presentMode = pm; break; }
            if (pm == VK_PRESENT_MODE_MAILBOX_KHR) presentMode = pm;
        }
    }

    uint32_t imgCount = std::max(3u, caps.minImageCount);
    if (caps.maxImageCount > 0 && imgCount > caps.maxImageCount) imgCount = caps.maxImageCount;

    VkSwapchainCreateInfoKHR ci{};
    ci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    ci.surface = g_surface;
    ci.minImageCount = imgCount;
    ci.imageFormat = chosenFmt.format;
    ci.imageColorSpace = chosenFmt.colorSpace;
    ci.imageExtent = { swW, swH };
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                    VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.preTransform = caps.currentTransform;
    ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    ci.presentMode = presentMode;
    ci.clipped = VK_TRUE;

    if (!g_ffxCreateContext || !g_ffxQuery) return false;

    VkSwapchainKHR newSc = VK_NULL_HANDLE;
    ffxCreateContextDescFrameGenerationSwapChainVersionVK verDesc{};
    verDesc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_VERSION_VK;
    verDesc.version = FFX_FRAMEGENERATION_SWAPCHAIN_VK_VERSION;

    ffxCreateContextDescFrameGenerationSwapChainVK scDesc{};
    scDesc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FGSWAPCHAIN_VK;
    scDesc.header.pNext = &verDesc.header;
    scDesc.physicalDevice = g_vkPhysDev;
    scDesc.device = g_vkDevice;
    scDesc.swapchain = &newSc;
    scDesc.createInfo = ci;
    scDesc.gameQueue         = { g_gfxQueue, g_gfxFam, ffxGameQueueSubmit };
    scDesc.asyncComputeQueue = { g_computeQueue, g_computeFam, ffxComputeQueueSubmit };
    scDesc.presentQueue      = { g_presentQueue, g_presentFam, ffxPresentQueueSubmit };
    scDesc.imageAcquireQueue = { g_acquireQueue, g_acquireFam, ffxAcquireQueueSubmit };

    ffxReturnCode_t rc = g_ffxCreateContext(&g_fgSwapchainContext, &scDesc.header, nullptr);
    g_fgLastRc = static_cast<int32_t>(rc);
    if (rc != FFX_API_RETURN_OK || newSc == VK_NULL_HANDLE) {
        g_fgSwapchainContext = nullptr;
        return false;
    }

    g_fgFuncs.header.type = FFX_API_QUERY_DESC_TYPE_FGSWAPCHAIN_FUNCTIONS_VK;
    if (g_ffxQuery(&g_fgSwapchainContext, &g_fgFuncs.header) != FFX_API_RETURN_OK ||
        !g_fgFuncs.pOutGetSwapchainImagesKHR || !g_fgFuncs.pOutAcquireNextImageKHR || !g_fgFuncs.pOutQueuePresentKHR) {
        g_ffxDestroyContext(&g_fgSwapchainContext, nullptr);
        g_fgSwapchainContext = nullptr;
        return false;
    }

    if (g_ffxConfigure) {
        FfxApiSwapchainFramePacingTuning tuning{};
        tuning.safetyMarginInMs = 0.6f;
        tuning.varianceFactor = 0.5f;
        tuning.allowHybridSpin = true;
        tuning.hybridSpinTime = 2;
        tuning.allowWaitForSingleObjectOnFence = false;

        ffxConfigureDescFrameGenerationSwapChainKeyValueVK kv{};
        kv.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_KEYVALUE_VK;
        kv.key = FFX_API_CONFIGURE_FG_SWAPCHAIN_KEY_FRAMEPACINGTUNING;
        kv.ptr = &tuning;
        g_ffxConfigure(&g_fgSwapchainContext, &kv.header);
    }

    g_fgSwapchain = newSc;
    uint32_t actualImgs = 0;
    auto getImages = g_fgFuncs.pOutGetSwapchainImagesKHR;
    if (getImages(g_vkDevice, newSc, &actualImgs, nullptr) != VK_SUCCESS || !actualImgs) {
        destroyPresenterSwapchainLocked();
        return false;
    }
    g_swapchainImages.resize(actualImgs);
    if (getImages(g_vkDevice, newSc, &actualImgs, g_swapchainImages.data()) != VK_SUCCESS || !actualImgs) {
        destroyPresenterSwapchainLocked();
        return false;
    }
    g_swapchainImages.resize(actualImgs);
    g_fgSwapchainW = swW;
    g_fgSwapchainH = swH;
    g_fgSwapchainVsync = vsync;
    g_fgBackBufferVkFmt = chosenFmt.format;
    g_fgSwapchainActive.store(true);
    std::fprintf(stderr, "[RDNA4Boost-GLVK] Child-HWND Vulkan FSR 4.0.2 FG Swapchain ACTIVE (%ux%u, fmt=%d, imgs=%u)\n",
                 swW, swH, static_cast<int>(g_fgBackBufferVkFmt), actualImgs);
    return true;
}

bool ensureFgContextLocked(uint32_t displayW, uint32_t displayH, uint32_t maxRenderW, uint32_t maxRenderH, uint32_t depthMode) {
    if (!g_ffxCreateContext || !g_vkPhysDev || !g_vkDevice) return false;
    uint32_t desiredFlags = FFX_FRAMEGENERATION_ENABLE_ASYNC_WORKLOAD_SUPPORT;
    if (depthMode == RDNA4_DEPTH_REVERSED_Z) desiredFlags |= FFX_FRAMEGENERATION_ENABLE_DEPTH_INVERTED;

    if (g_fgContext && g_fgDisplayW == displayW && g_fgDisplayH == displayH &&
        g_fgMaxRenderW >= maxRenderW && g_fgMaxRenderH >= maxRenderH && g_fgFlags == desiredFlags) {
        return true;
    }

    drainFgPresentsLocked();
    safeDeviceWaitIdle();
    if (g_fgContext) {
        g_ffxDestroyContext(&g_fgContext, nullptr);
        g_fgContext = nullptr;
    }

    ffxCreateBackendVKDesc vkBackend{};
    vkBackend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK;
    vkBackend.deviceContext = { g_vkDevice, g_vkPhysDev, g_vkGetDeviceProcAddr };

    ffxCreateContextDescFrameGenerationVersion verDesc{};
    verDesc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION_VERSION;
    verDesc.version = FFX_FRAMEGENERATION_VERSION;
    vkBackend.header.pNext = &verDesc.header;

    uint32_t ffxBackFmt = ffxApiGetSurfaceFormatVK(g_fgBackBufferVkFmt);
    if (ffxBackFmt == FFX_API_SURFACE_FORMAT_UNKNOWN) ffxBackFmt = FFX_API_SURFACE_FORMAT_B8G8R8A8_UNORM;

    ffxCreateContextDescFrameGenerationHudless hudlessDesc{};
    hudlessDesc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION_HUDLESS;
    hudlessDesc.hudlessBackBufferFormat = ffxBackFmt;
    verDesc.header.pNext = &hudlessDesc.header;

    ffxCreateContextDescFrameGeneration fgDesc{};
    fgDesc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION;
    fgDesc.header.pNext = &vkBackend.header;
    fgDesc.flags = desiredFlags;
    fgDesc.displaySize = { displayW, displayH };
    fgDesc.maxRenderSize = { maxRenderW, maxRenderH };
    fgDesc.backBufferFormat = ffxBackFmt;

    ffxReturnCode_t rc = g_ffxCreateContext(&g_fgContext, &fgDesc.header, nullptr);
    g_fgLastRc = static_cast<int32_t>(rc);
    if (rc != FFX_API_RETURN_OK) {
        g_fgContext = nullptr;
        return false;
    }
    g_fgDisplayW = displayW;
    g_fgDisplayH = displayH;
    g_fgMaxRenderW = maxRenderW;
    g_fgMaxRenderH = maxRenderH;
    g_fgFlags = desiredFlags;

    if (g_ffxQuery) {
        ffxQueryGetProviderVersion qProv{};
        qProv.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
        if (g_ffxQuery(&g_fgContext, &qProv.header) == FFX_API_RETURN_OK && qProv.versionName) {
            g_activeFgVersion = qProv.versionName;
        }
    }
    return true;
}

void destroyPipelineResourcesLocked(bool hasGlContext) {
    if (!g_vkDevice) return;
    if (hasGlContext && g_gl.Finish && g_res.worldColor[0].glTex) g_gl.Finish();
    drainFgPresentsLocked();
    safeDeviceWaitIdle();

    for (uint32_t i = 0; i < kFrameRing; ++i) {
        destroySharedImage(g_res.worldColor[i], hasGlContext);
        destroySharedImage(g_res.worldDepthR32F[i], hasGlContext);
        destroySharedImage(g_res.noHandDepthR32F[i], hasGlContext);
        destroySharedImage(g_res.upscaledColor[i], hasGlContext);
        destroySharedImage(g_res.finalBackbuffer[i], hasGlContext);
        g_res.descSet[i] = VK_NULL_HANDLE;
    }

    for (uint32_t i = 0; i < kFrameRing; ++i) {
        destroySingleImage(g_res.mvImage[i], g_res.mvMem[i], g_res.mvView[i]);
        destroySingleImage(g_res.outImage[i], g_res.outMem[i], g_res.outView[i]);
        destroySingleImage(g_res.fgMvImage[i], g_res.fgMvMem[i], g_res.fgMvView[i]);
        destroySingleImage(g_res.fgDepthImage[i], g_res.fgDepthMem[i], g_res.fgDepthView[i]);
        destroySingleImage(g_res.fgHudlessImage[i], g_res.fgHudlessMem[i], g_res.fgHudlessView[i]);
    }

    if (g_res.mvPipeline) { g_vk.DestroyPipeline(g_vkDevice, g_res.mvPipeline, nullptr); g_res.mvPipeline = VK_NULL_HANDLE; }
    if (g_res.pipeLayout) { g_vk.DestroyPipelineLayout(g_vkDevice, g_res.pipeLayout, nullptr); g_res.pipeLayout = VK_NULL_HANDLE; }
    if (g_res.descPool) { g_vk.DestroyDescriptorPool(g_vkDevice, g_res.descPool, nullptr); g_res.descPool = VK_NULL_HANDLE; }
    if (g_res.descSetLayout) { g_vk.DestroyDescriptorSetLayout(g_vkDevice, g_res.descSetLayout, nullptr); g_res.descSetLayout = VK_NULL_HANDLE; }
    if (g_res.nearestSampler) { g_vk.DestroySampler(g_vkDevice, g_res.nearestSampler, nullptr); g_res.nearestSampler = VK_NULL_HANDLE; }
    if (g_res.tsPool) { g_vk.DestroyQueryPool(g_vkDevice, g_res.tsPool, nullptr); g_res.tsPool = VK_NULL_HANDLE; }

    g_res.renderW = g_res.renderH = g_res.upscaleW = g_res.upscaleH = g_res.hudlessW = g_res.hudlessH = 0;
    g_res.fgHudlessFmt = VK_FORMAT_UNDEFINED;
    std::memset(g_res.tsHasData, 0, sizeof(g_res.tsHasData));
    g_res.lastGpuMs = 0.0f;
}

void destroyFrameRingLocked(bool hasGlContext) {
    for (uint32_t i = 0; i < kFrameRing; ++i) {
        destroySharedSemaphore(g_res.semGlToVkWorld[i], hasGlContext);
        destroySharedSemaphore(g_res.semVkToGlUpscale[i], hasGlContext);
        destroySharedSemaphore(g_res.semGlToVkPresent[i], hasGlContext);
    }

    if (g_vkDevice) {
        for (uint32_t i = 0; i < kFrameRing; ++i) {
            if (g_res.worldFence[i])    { g_vk.DestroyFence(g_vkDevice, g_res.worldFence[i], nullptr); g_res.worldFence[i] = VK_NULL_HANDLE; }
            if (g_res.presentFence[i])  { g_vk.DestroyFence(g_vkDevice, g_res.presentFence[i], nullptr); g_res.presentFence[i] = VK_NULL_HANDLE; }
            if (g_res.worldCmdPool[i])  { g_vk.DestroyCommandPool(g_vkDevice, g_res.worldCmdPool[i], nullptr); g_res.worldCmdPool[i] = VK_NULL_HANDLE; }
            if (g_res.presentCmdPool[i]){ g_vk.DestroyCommandPool(g_vkDevice, g_res.presentCmdPool[i], nullptr); g_res.presentCmdPool[i] = VK_NULL_HANDLE; }
            if (g_res.imgAvailSem[i])   { g_vk.DestroySemaphore(g_vkDevice, g_res.imgAvailSem[i], nullptr); g_res.imgAvailSem[i] = VK_NULL_HANDLE; }
            if (g_res.renderDoneSem[i]) { g_vk.DestroySemaphore(g_vkDevice, g_res.renderDoneSem[i], nullptr); g_res.renderDoneSem[i] = VK_NULL_HANDLE; }
        }
    }
    g_res.ringReady = false;
    g_res.worldRingIdx = g_res.presentRingIdx = 0;
}

bool ensureFrameRingLocked(bool importToGl) {
    if (g_res.ringReady) return true;
    if (!createFrameRingLocked()) {
        destroyFrameRingLocked(importToGl);
        return false;
    }
    for (uint32_t i = 0; i < kFrameRing; ++i) {
        if (!createSharedSemaphore(g_res.semGlToVkWorld[i], importToGl) ||
            !createSharedSemaphore(g_res.semVkToGlUpscale[i], importToGl) ||
            !createSharedSemaphore(g_res.semGlToVkPresent[i], importToGl)) {
            destroyFrameRingLocked(importToGl);
            return false;
        }
    }
    g_res.ringReady = true;
    return true;
}

bool ensurePipelineResourcesLocked(uint32_t renderW, uint32_t renderH, uint32_t upscaleW, uint32_t upscaleH,
                                   uint32_t hudlessW, uint32_t hudlessH, bool importToGl) {
    VkFormat hudlessFmt = (g_fgBackBufferVkFmt == VK_FORMAT_B8G8R8A8_UNORM || g_fgBackBufferVkFmt == VK_FORMAT_R8G8B8A8_UNORM)
        ? g_fgBackBufferVkFmt : VK_FORMAT_R8G8B8A8_UNORM;
    if (g_res.worldColor[0].vkImage && g_res.mvImage[0] && g_res.fgHudlessImage[0] && g_res.mvPipeline &&
        g_res.renderW == renderW && g_res.renderH == renderH &&
        g_res.upscaleW == upscaleW && g_res.upscaleH == upscaleH &&
        g_res.hudlessW == hudlessW && g_res.hudlessH == hudlessH &&
        g_res.fgHudlessFmt == hudlessFmt) {
        return true;
    }

    destroyPipelineResourcesLocked(importToGl);
    if (!ensureFrameRingLocked(importToGl)) return false;

    auto allocationFailed = [&]() {
        destroyPipelineResourcesLocked(importToGl);
        return false;
    };

    for (uint32_t i = 0; i < kFrameRing; ++i) {
        if (!createSharedImage(g_res.worldColor[i], renderW, renderH, VK_FORMAT_R8G8B8A8_UNORM, GL_RGBA8,
                               VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, importToGl) ||
            !createSharedImage(g_res.worldDepthR32F[i], renderW, renderH, VK_FORMAT_R32_SFLOAT, GL_R32F,
                               VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, importToGl) ||
            !createSharedImage(g_res.noHandDepthR32F[i], renderW, renderH, VK_FORMAT_R32_SFLOAT, GL_R32F,
                               VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, importToGl) ||
            !createSharedImage(g_res.upscaledColor[i], upscaleW, upscaleH, VK_FORMAT_R8G8B8A8_UNORM, GL_RGBA8,
                               VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, importToGl) ||
            !createSharedImage(g_res.finalBackbuffer[i], upscaleW, upscaleH, VK_FORMAT_R8G8B8A8_UNORM, GL_RGBA8,
                               VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, importToGl)) {
            return allocationFailed();
        }
    }

    for (uint32_t i = 0; i < kFrameRing; ++i) {
        if (!createDeviceImage(renderW, renderH, VK_FORMAT_R16G16_SFLOAT, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                               &g_res.mvImage[i], &g_res.mvMem[i], &g_res.mvView[i]) ||
            !createDeviceImage(upscaleW, upscaleH, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                               &g_res.outImage[i], &g_res.outMem[i], &g_res.outView[i]) ||
            !createDeviceImage(renderW, renderH, VK_FORMAT_R16G16_SFLOAT, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                               &g_res.fgMvImage[i], &g_res.fgMvMem[i], &g_res.fgMvView[i]) ||
            !createDeviceImage(renderW, renderH, VK_FORMAT_R32_SFLOAT, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                               &g_res.fgDepthImage[i], &g_res.fgDepthMem[i], &g_res.fgDepthView[i]) ||
            !createDeviceImage(hudlessW, hudlessH, hudlessFmt,
                               VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                               &g_res.fgHudlessImage[i], &g_res.fgHudlessMem[i], &g_res.fgHudlessView[i])) {
            return allocationFailed();
        }
    }
    g_res.fgHudlessFmt = hudlessFmt;

    VkSamplerCreateInfo sci{};
    sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sci.magFilter = VK_FILTER_NEAREST;
    sci.minFilter = VK_FILTER_NEAREST;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (g_vk.CreateSampler(g_vkDevice, &sci, nullptr, &g_res.nearestSampler) != VK_SUCCESS) return allocationFailed();

    if (g_glvkTimestampBits && g_vk.CreateQueryPool && g_vk.GetQueryPoolResults && g_vk.CmdResetQueryPool && g_vk.CmdWriteTimestamp) {
        VkQueryPoolCreateInfo qpci{};
        qpci.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
        qpci.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qpci.queryCount = 2 * kFrameRing;
        if (g_vk.CreateQueryPool(g_vkDevice, &qpci, nullptr, &g_res.tsPool) != VK_SUCCESS) g_res.tsPool = VK_NULL_HANDLE;
    }

    if (!g_mvSpirv.empty()) {
        VkDescriptorSetLayoutBinding bindings[5]{};
        bindings[0] = { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
        bindings[1] = { 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
        bindings[2] = { 2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
        bindings[3] = { 3, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
        bindings[4] = { 4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };

        VkDescriptorSetLayoutCreateInfo dslci{};
        dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        dslci.bindingCount = 5;
        dslci.pBindings = bindings;
        if (g_vk.CreateDescriptorSetLayout(g_vkDevice, &dslci, nullptr, &g_res.descSetLayout) != VK_SUCCESS) return allocationFailed();

        VkPushConstantRange pcr{ VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(MvPushConstants) };
        VkPipelineLayoutCreateInfo plci{};
        plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        plci.setLayoutCount = 1;
        plci.pSetLayouts = &g_res.descSetLayout;
        plci.pushConstantRangeCount = 1;
        plci.pPushConstantRanges = &pcr;
        if (g_vk.CreatePipelineLayout(g_vkDevice, &plci, nullptr, &g_res.pipeLayout) != VK_SUCCESS) return allocationFailed();

        VkShaderModuleCreateInfo smci{};
        smci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        smci.codeSize = g_mvSpirv.size() * sizeof(uint32_t);
        smci.pCode = g_mvSpirv.data();
        VkShaderModule mod = VK_NULL_HANDLE;
        if (g_vk.CreateShaderModule(g_vkDevice, &smci, nullptr, &mod) != VK_SUCCESS) return allocationFailed();

        VkComputePipelineCreateInfo cpci{};
        cpci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
        cpci.stage = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, mod, "main", nullptr };
        cpci.layout = g_res.pipeLayout;
        VkResult pipelineRc = g_vk.CreateComputePipelines(g_vkDevice, VK_NULL_HANDLE, 1, &cpci, nullptr, &g_res.mvPipeline);
        g_vk.DestroyShaderModule(g_vkDevice, mod, nullptr);
        if (pipelineRc != VK_SUCCESS) return allocationFailed();

        VkDescriptorPoolSize sizes[2] = {
            { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 * kFrameRing },
            { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 3 * kFrameRing }
        };
        VkDescriptorPoolCreateInfo dpci{};
        dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        dpci.maxSets = kFrameRing;
        dpci.poolSizeCount = 2;
        dpci.pPoolSizes = sizes;
        if (g_vk.CreateDescriptorPool(g_vkDevice, &dpci, nullptr, &g_res.descPool) != VK_SUCCESS) return allocationFailed();

        VkDescriptorSetLayout layouts[kFrameRing];
        for (uint32_t i = 0; i < kFrameRing; ++i) layouts[i] = g_res.descSetLayout;
        VkDescriptorSetAllocateInfo dsai{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, g_res.descPool, kFrameRing, layouts };
        if (g_vk.AllocateDescriptorSets(g_vkDevice, &dsai, g_res.descSet) != VK_SUCCESS) return allocationFailed();

        for (uint32_t i = 0; i < kFrameRing; ++i) {
            VkDescriptorImageInfo depthInfo  = { g_res.nearestSampler, g_res.worldDepthR32F[i].vkView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
            VkDescriptorImageInfo mvInfo     = { VK_NULL_HANDLE, g_res.mvView[i], VK_IMAGE_LAYOUT_GENERAL };
            VkDescriptorImageInfo fgMvInfo   = { VK_NULL_HANDLE, g_res.fgMvView[i], VK_IMAGE_LAYOUT_GENERAL };
            VkDescriptorImageInfo fgDepInfo  = { VK_NULL_HANDLE, g_res.fgDepthView[i], VK_IMAGE_LAYOUT_GENERAL };
            VkDescriptorImageInfo noHandInfo = { g_res.nearestSampler, g_res.noHandDepthR32F[i].vkView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };

            VkWriteDescriptorSet w[5]{};
            w[0] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, g_res.descSet[i], 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &depthInfo, nullptr, nullptr };
            w[1] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, g_res.descSet[i], 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &mvInfo, nullptr, nullptr };
            w[2] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, g_res.descSet[i], 2, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &fgMvInfo, nullptr, nullptr };
            w[3] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, g_res.descSet[i], 3, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &fgDepInfo, nullptr, nullptr };
            w[4] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, g_res.descSet[i], 4, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &noHandInfo, nullptr, nullptr };
            g_vk.UpdateDescriptorSets(g_vkDevice, 5, w, 0, nullptr);
        }
    }

    if (!g_res.mvPipeline || !g_res.descSet[0]) return allocationFailed();
    g_res.renderW = renderW;
    g_res.renderH = renderH;
    g_res.upscaleW = upscaleW;
    g_res.upscaleH = upscaleH;
    g_res.hudlessW = hudlessW;
    g_res.hudlessH = hudlessH;
    return true;
}

// Saves & restores ALL OpenGL state touched by interop blits and compute copies
// (including FBOs, program, texture unit 0 + sampler binding, image unit 0, color mask, scissor, sRGB, viewport)
struct GlStateGuard {
    GLint drawFbo = 0, readFbo = 0, prog = 0, activeTex = 0, tex2d = 0, sampler0 = 0;
    GLint imgName = 0, imgLevel = 0, imgLayered = 0, imgLayer = 0, imgAccess = GL_WRITE_ONLY, imgFormat = GL_R32F;
    bool savedImg = false;
    GLboolean colorMask[4] = { GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE };
    bool savedColorMask = false;
    GLint vp[4] = {};
    GLboolean scissor = GL_FALSE, srgb = GL_FALSE;

    GlStateGuard() {
        g_gl.GetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
        g_gl.GetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFbo);
        g_gl.GetIntegerv(GL_CURRENT_PROGRAM, &prog);
        g_gl.GetIntegerv(GL_ACTIVE_TEXTURE, &activeTex);
        g_gl.ActiveTexture(GL_TEXTURE0);
        g_gl.GetIntegerv(GL_TEXTURE_BINDING_2D, &tex2d);
        if (g_gl.BindSampler) {
            g_gl.GetIntegerv(GL_SAMPLER_BINDING, &sampler0);
            g_gl.BindSampler(0, 0);
        }
        if (g_gl.GetIntegeri_v) {
            g_gl.GetIntegeri_v(GL_IMAGE_BINDING_NAME, 0, &imgName);
            g_gl.GetIntegeri_v(GL_IMAGE_BINDING_LEVEL, 0, &imgLevel);
            g_gl.GetIntegeri_v(GL_IMAGE_BINDING_LAYERED, 0, &imgLayered);
            g_gl.GetIntegeri_v(GL_IMAGE_BINDING_LAYER, 0, &imgLayer);
            g_gl.GetIntegeri_v(GL_IMAGE_BINDING_ACCESS, 0, &imgAccess);
            g_gl.GetIntegeri_v(GL_IMAGE_BINDING_FORMAT, 0, &imgFormat);
            savedImg = true;
        }
        if (g_gl.GetBooleanv && g_gl.ColorMask) {
            g_gl.GetBooleanv(GL_COLOR_WRITEMASK, colorMask);
            savedColorMask = true;
            g_gl.ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        }
        g_gl.GetIntegerv(GL_VIEWPORT, vp);
        scissor = g_gl.IsEnabled(GL_SCISSOR_TEST);
        srgb = g_gl.IsEnabled(GL_FRAMEBUFFER_SRGB);
        if (scissor) g_gl.Disable(GL_SCISSOR_TEST);
        if (srgb) g_gl.Disable(GL_FRAMEBUFFER_SRGB);
    }

    ~GlStateGuard() {
        if (savedColorMask) g_gl.ColorMask(colorMask[0], colorMask[1], colorMask[2], colorMask[3]);
        if (savedImg && g_gl.BindImageTexture) {
            g_gl.BindImageTexture(0, static_cast<GLuint>(imgName), imgLevel,
                                  imgLayered ? GL_TRUE : GL_FALSE, imgLayer,
                                  static_cast<GLenum>(imgAccess), static_cast<GLenum>(imgFormat));
        }
        if (scissor) g_gl.Enable(GL_SCISSOR_TEST);
        if (srgb) g_gl.Enable(GL_FRAMEBUFFER_SRGB);
        g_gl.Viewport(vp[0], vp[1], vp[2], vp[3]);
        g_gl.UseProgram(static_cast<GLuint>(prog));
        g_gl.ActiveTexture(GL_TEXTURE0);
        if (g_gl.BindSampler) g_gl.BindSampler(0, static_cast<GLuint>(sampler0));
        g_gl.BindTexture(GL_TEXTURE_2D, static_cast<GLuint>(tex2d));
        g_gl.ActiveTexture(static_cast<GLenum>(activeTex));
        g_gl.BindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFbo));
        g_gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFbo));
    }
};

void glBlitColorTex(GLuint srcTex, uint32_t srcW, uint32_t srcH, GLuint dstTex, uint32_t dstW, uint32_t dstH) {
    g_gl.BindFramebuffer(GL_READ_FRAMEBUFFER, g_res.glCopyReadFbo);
    g_gl.FramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, srcTex, 0);
    g_gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, g_res.glCopyDrawFbo);
    g_gl.FramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, dstTex, 0);
    GLenum filter = (srcW == dstW && srcH == dstH) ? GL_NEAREST : GL_LINEAR;
    g_gl.BlitFramebuffer(0, 0, static_cast<GLint>(srcW), static_cast<GLint>(srcH),
                         0, 0, static_cast<GLint>(dstW), static_cast<GLint>(dstH),
                         GL_COLOR_BUFFER_BIT, filter);
}

void glCopyDepthToR32F(GLuint srcDepthTex, GLuint dstR32FTex, uint32_t w, uint32_t h) {
    g_gl.UseProgram(g_res.glDepthCopyProg);
    g_gl.ActiveTexture(GL_TEXTURE0);
    g_gl.BindTexture(GL_TEXTURE_2D, srcDepthTex);
    g_gl.BindImageTexture(0, dstR32FTex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32F);
    g_gl.DispatchCompute((w + 7) / 8, (h + 7) / 8, 1);
}

void beginInteropGlChecks() {
    static bool warned = false;
    for (int i = 0; i < 16; ++i) {
        GLenum error = g_gl.GetError();
        if (!error) break;
        if (!warned) {
            std::fprintf(stderr, "[RDNA4Boost-GLVK] Pre-existing OpenGL error 0x%x before interop\n", error);
            warned = true;
        }
    }
}

void hidePresenterLocked() {
    if (g_childHwnd && g_childVisible) {
        ShowWindow(g_childHwnd, SW_HIDE);
        g_childVisible = false;
    }
}

VkResult submitFrameLocked(VkFence fence, const VkSubmitInfo& si) {
    VkResult rc = g_vk.ResetFences(g_vkDevice, 1, &fence);
    if (rc != VK_SUCCESS) return rc;
    std::lock_guard<std::mutex> ql(mutexForQueue(g_gfxQueue));
    return g_vk.QueueSubmit(g_gfxQueue, 1, &si, fence);
}

void recoverFrameLocked(const char* stage, VkResult rc) {
    std::fprintf(stderr, "[RDNA4Boost-GLVK] %s failed (%d), falling back to OpenGL\n", stage, int(rc));
    g_fgLastRc = static_cast<int32_t>(rc);
    hidePresenterLocked();
    g_fgPreparedThisFrame.store(false);
    g_fgResetThisFrame.store(true);
    if (rc == VK_ERROR_DEVICE_LOST) {
        g_initialized = false;
        g_fgEnabledNow.store(false);
        return;
    }
    destroyPresenterSwapchainLocked();
    if (g_fsrContext && g_ffxDestroyContext) {
        g_ffxDestroyContext(&g_fsrContext, nullptr);
        g_fsrContext = nullptr;
    }
    destroyPipelineResourcesLocked(true);
    destroyFrameRingLocked(true);
}

} // anonymous namespace

ffxContext* activeFsrContextPtr() {
    return g_fsrContext ? &g_fsrContext : nullptr;
}

int32_t antiLagUpdate(uint32_t enabled, uint32_t stageIsPresent, uint64_t frameIndex, uint32_t maxFps) {
    if (!g_initialized || !g_vkDevice || !g_vkAntiLagUpdateAMD) return -1;
    g_antiLagFrame.mark(g_vkAntiLagUpdateAMD, g_vkDevice, enabled != 0, stageIsPresent != 0,
                        frameIndex, maxFps, g_fgEnabledNow.load());
    return 0;
}

float getLastGpuMs() {
    return g_res.lastGpuMs;
}

void destroyFsrContextLocked() {
    drainFgPresentsLocked();
    safeDeviceWaitIdle();
    if (g_fsrContext && g_ffxDestroyContext) {
        g_ffxDestroyContext(&g_fsrContext, nullptr);
        g_fsrContext = nullptr;
    }
    g_ctxRenderW = g_ctxRenderH = g_ctxUpscaleW = g_ctxUpscaleH = g_ctxFlags = 0;
    g_ctxVersionId = 0;
}

uint64_t fgGetPresentCount() {
    if (g_initialized && g_fgSwapchainActive.load() && g_fgSwapchain != VK_NULL_HANDLE && g_fgFuncs.pOutGetLastPresentCountFFXAPI) {
        return g_fgFuncs.pOutGetLastPresentCountFFXAPI(g_fgSwapchain);
    }
    return 0;
}

int32_t fgIsSwapchainActive() {
    return g_initialized && g_fgSwapchainActive.load() ? 1 : 0;
}

int32_t fgGetStatusLocked(char* outVersionBuf, uint32_t bufLen, int32_t* outLastRc) {
    safeCopyStr(outVersionBuf, bufLen, g_activeFgVersion.c_str());
    if (outLastRc) *outLastRc = g_fgLastRc;
    return !g_initialized ? 0 : (g_fgEnabledNow.load() ? 2 : (g_fgSwapchainActive.load() ? 1 : 0));
}

void onMvSpirvUpdatedLocked() {
    if (g_vkDevice && g_res.mvPipeline) {
        using CurrentContext = HGLRC (WINAPI*)();
        auto current = g_opengl32Dll ? reinterpret_cast<CurrentContext>(GetProcAddress(g_opengl32Dll, "wglGetCurrentContext")) : nullptr;
        bool hasGl = g_gl.hasInterop && current && current();
        destroyPipelineResourcesLocked(hasGl);
    }
}

void shutdownLocked() {
    destroyPresenterSwapchainLocked();
    if (g_fsrContext && g_ffxDestroyContext) {
        g_ffxDestroyContext(&g_fsrContext, nullptr);
        g_fsrContext = nullptr;
    }
    using CurrentContext = HGLRC (WINAPI*)();
    auto current = g_opengl32Dll ? reinterpret_cast<CurrentContext>(GetProcAddress(g_opengl32Dll, "wglGetCurrentContext")) : nullptr;
    bool hasGlContext = g_gl.hasInterop && current && current();
    destroyPipelineResourcesLocked(hasGlContext);
    destroyFrameRingLocked(hasGlContext);
    if (g_surface && g_vkInstance && g_vk.DestroySurfaceKHR) {
        g_vk.DestroySurfaceKHR(g_vkInstance, g_surface, nullptr);
        g_surface = VK_NULL_HANDLE;
    }
    if (g_childHwnd) {
        DestroyWindow(g_childHwnd);
        g_childHwnd = nullptr;
        g_childVisible = false;
    }
    if (g_vkDevice && g_vk.DestroyDevice) { g_vk.DestroyDevice(g_vkDevice, nullptr); g_vkDevice = VK_NULL_HANDLE; }
    if (g_vkInstance && g_vk.DestroyInstance) { g_vk.DestroyInstance(g_vkInstance, nullptr); g_vkInstance = VK_NULL_HANDLE; }
    g_vkPhysDev = VK_NULL_HANDLE;
    g_initialized = false;
}

} // namespace rdna4::glvk

extern "C" {

using namespace rdna4;
using namespace rdna4::glvk;

RDNA4_API int32_t rdna4_glvk_init(const char* nativeDirUtf8, uint64_t mcHwnd,
                                  char* outFsrVerBuf, uint32_t fsrBufLen,
                                  char* outFgVerBuf, uint32_t fgBufLen) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!nativeDirUtf8 || !nativeDirUtf8[0]) return -1;
    if (!ensureVulkanDeviceLocked()) return -2;
    if (!g_hasExtMem || !g_hasExtSem) return -3;

    GlDeviceIdentity gl;
    if (!gl.read() || !gl.matches(g_glvkAdapter)) {
        std::fprintf(stderr, "[RDNA4Boost-GLVK] GL/Vulkan adapter mismatch or unavailable device identity, interop disabled\n");
        return -8;
    }

    int32_t sdkRc = loadFfxSdkLocked(nativeDirUtf8);
    if (sdkRc != 0) return sdkRc == -3 ? -5 : -6;

    queryFfxVersionsForEffect(FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE, g_vkPhysDev, g_vkDevice, g_activeFsrVersion);
    queryFfxVersionsForEffect(FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION, g_vkPhysDev, g_vkDevice, g_activeFgVersion);

    safeCopyStr(outFsrVerBuf, fsrBufLen, g_activeFsrVersion.c_str());
    safeCopyStr(outFgVerBuf, fgBufLen, g_activeFgVersion.c_str());

    bool glOk = ensureGlLoaded();
    if (mcHwnd != 0) {
        ensureChildWindowAndSurfaceLocked(reinterpret_cast<HWND>(static_cast<uintptr_t>(mcHwnd)));
    }

    g_skipPresent = false;
    g_initialized = glOk;
    if (glOk) g_activeBackend.store(ActiveBackendKind::GlVkInterop);
    return glOk ? 0 : -7;
}

RDNA4_API int32_t rdna4_glvk_is_ready(void) {
    return (g_initialized && g_vkDevice && g_gl.hasInterop && g_ffxDispatch) ? 1 : 0;
}

RDNA4_API int32_t rdna4_glvk_is_antilag2_ready(void) {
    return (g_initialized && g_vkDevice && g_vkAntiLagUpdateAMD) ? 1 : 0;
}

RDNA4_API int32_t rdna4_glvk_execute_world(const Rdna4GlVkWorldParams* p) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_skipPresent = false;
    if (!p || !g_gl.hasInterop || !p->glWorldColorTex || !p->glDstMainColorTex) return -2;
    bool wantUpscale = (p->runUpscaler != 0);
    auto fallback = [&](int32_t error) {
        g_skipPresent = true;
        hidePresenterLocked();
        if (wantUpscale && p->glWorldColorTex != p->glDstMainColorTex &&
            g_res.glCopyReadFbo && g_res.glCopyDrawFbo) {
            GlStateGuard guard;
            glBlitColorTex(p->glWorldColorTex, p->renderWidth, p->renderHeight,
                           p->glDstMainColorTex, p->upscaleWidth, p->upscaleHeight);
        }
        return error;
    };
    auto failWorld = [&](const char* stage, VkResult rc) {
        recoverFrameLocked(stage, rc);
        return fallback(-11);
    };
    if (!g_initialized || !g_vkDevice || !p->glWorldDepthTex) return fallback(-1);
    beginInteropGlChecks();
    if (!ensureGlHelpers()) return fallback(-1);
    bool wantFg = (p->enableFrameGen != 0) && g_fgSwapchainActive.load();
    if (!wantUpscale && !wantFg) return 0;

    uint32_t hudlessW = (g_fgSwapchainW > 0) ? g_fgSwapchainW : p->upscaleWidth;
    uint32_t hudlessH = (g_fgSwapchainH > 0) ? g_fgSwapchainH : p->upscaleHeight;

    if (!ensurePipelineResourcesLocked(p->renderWidth, p->renderHeight, p->upscaleWidth, p->upscaleHeight, hudlessW, hudlessH, true)) {
        return fallback(-3);
    }

    bool fsrReady = false;
    if (wantUpscale && g_ffxDispatch) {
        uint32_t desiredFlags = FFX_UPSCALE_ENABLE_AUTO_EXPOSURE | FFX_UPSCALE_ENABLE_NON_LINEAR_COLORSPACE;
        if (p->depthMode == RDNA4_DEPTH_REVERSED_Z) desiredFlags |= FFX_UPSCALE_ENABLE_DEPTH_INVERTED;

        fsrReady = g_fsrContext &&
                   g_ctxRenderW == p->renderWidth && g_ctxRenderH == p->renderHeight &&
                   g_ctxUpscaleW == p->upscaleWidth && g_ctxUpscaleH == p->upscaleHeight &&
                   g_ctxFlags == desiredFlags &&
                   g_ctxVersionId == g_desiredUpscaleVersionId;
        if (!fsrReady && g_ffxCreateContext) {
            safeDeviceWaitIdle();
            if (g_fsrContext) {
                g_ffxDestroyContext(&g_fsrContext, nullptr);
                g_fsrContext = nullptr;
            }
            ffxCreateBackendVKDesc vkBackend{};
            vkBackend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK;
            vkBackend.deviceContext = { g_vkDevice, g_vkPhysDev, g_vkGetDeviceProcAddr };

            ffxCreateContextDescUpscaleVersion verDesc{};
            verDesc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE_VERSION;
            verDesc.version = FFX_UPSCALER_VERSION;

            ffxOverrideVersion ovrDesc{};
            ovrDesc.header.type = FFX_API_DESC_TYPE_OVERRIDE_VERSION;
            ovrDesc.versionId = g_desiredUpscaleVersionId;

            vkBackend.header.pNext = (g_desiredUpscaleVersionId != 0) ? &ovrDesc.header : &verDesc.header;

            ffxCreateContextDescUpscale uDesc{};
            uDesc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
            uDesc.header.pNext = &vkBackend.header;
            uDesc.flags = desiredFlags;
            uDesc.maxRenderSize = { p->renderWidth, p->renderHeight };
            uDesc.maxUpscaleSize = { p->upscaleWidth, p->upscaleHeight };
            uDesc.fpMessage = ffxDebugCallback;

            if (g_ffxCreateContext(&g_fsrContext, &uDesc.header, nullptr) == FFX_API_RETURN_OK) {
                g_ctxRenderW = p->renderWidth;
                g_ctxRenderH = p->renderHeight;
                g_ctxUpscaleW = p->upscaleWidth;
                g_ctxUpscaleH = p->upscaleHeight;
                g_ctxFlags = desiredFlags;
                g_ctxVersionId = g_desiredUpscaleVersionId;
                fsrReady = true;
                if (g_ffxQuery) {
                    ffxQueryGetProviderVersion qProv{};
                    qProv.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
                    if (g_ffxQuery(&g_fsrContext, &qProv.header) == FFX_API_RETURN_OK && qProv.versionName) {
                        g_activeFsrVersion = qProv.versionName;
                    }
                }
            }
        }
    }

    uint32_t slot = g_res.worldRingIdx % kFrameRing;
    ++g_res.worldRingIdx;
    VkResult status = g_vk.WaitForFences(g_vkDevice, 1, &g_res.worldFence[slot], VK_TRUE, kWaitNs);
    if (status == VK_TIMEOUT) return fallback(-12);
    if (status != VK_SUCCESS) return failWorld("world fence wait", status);

    const uint32_t tsBase = slot * 2;
    if (g_res.tsPool && g_res.tsHasData[slot]) {
        uint64_t ticks[2]{};
        if (g_vk.GetQueryPoolResults(g_vkDevice, g_res.tsPool, tsBase, 2, sizeof(ticks), ticks,
                                     sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
            recordTime(g_res.lastGpuMs, ticks, g_glvkTimestampBits, g_glvkTimestampPeriodNs);
        }
        g_res.tsHasData[slot] = false;
    }
    status = g_vk.ResetCommandPool(g_vkDevice, g_res.worldCmdPool[slot], 0);
    if (status != VK_SUCCESS) return failWorld("world pool reset", status);

    SharedImage& sColor = g_res.worldColor[slot];
    SharedImage& sDepth = g_res.worldDepthR32F[slot];
    SharedImage& sNoHand = g_res.noHandDepthR32F[slot];
    SharedImage& sUpscaled = g_res.upscaledColor[slot];
    SharedSemaphore& sSemIn = g_res.semGlToVkWorld[slot];
    SharedSemaphore& sSemOut = g_res.semVkToGlUpscale[slot];

    {
        GlStateGuard guard;
        glBlitColorTex(p->glWorldColorTex, p->renderWidth, p->renderHeight,
                       sColor.glTex, p->renderWidth, p->renderHeight);
        glCopyDepthToR32F(p->glWorldDepthTex, sDepth.glTex, p->renderWidth, p->renderHeight);
        if (p->glNoHandDepthTex != 0 && p->glNoHandDepthTex != p->glWorldDepthTex) {
            glCopyDepthToR32F(p->glNoHandDepthTex, sNoHand.glTex, p->renderWidth, p->renderHeight);
        }
        g_gl.MemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_FRAMEBUFFER_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);

        GLuint sigTextures[3] = { sColor.glTex, sDepth.glTex, sNoHand.glTex };
        GLenum sigLayouts[3]  = { GL_LAYOUT_GENERAL_EXT, GL_LAYOUT_GENERAL_EXT, GL_LAYOUT_GENERAL_EXT };
        g_gl.SignalSemaphoreEXT(sSemIn.glSem, 0, nullptr, 3, sigTextures, sigLayouts);
        g_gl.Flush();
    }
    if (g_gl.GetError() != 0) return failWorld("world GL signal", VK_ERROR_UNKNOWN);

    VkCommandBuffer cmd = g_res.worldCmdBuf[slot];
    VkCommandBufferBeginInfo cbi{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr };
    status = g_vk.BeginCommandBuffer(cmd, &cbi);
    if (status != VK_SUCCESS) return failWorld("world begin", status);

    if (g_res.tsPool && g_vk.CmdResetQueryPool && g_vk.CmdWriteTimestamp) {
        g_vk.CmdResetQueryPool(cmd, g_res.tsPool, tsBase, 2);
        g_vk.CmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, g_res.tsPool, tsBase);
    }

    bool ranMv = false;
    bool ranFsr = false;
    int32_t fsrRc = wantUpscale ? -10 : 0;
    VkImageLayout sColorLayout = VK_IMAGE_LAYOUT_GENERAL;
    VkImageLayout sDepthLayout = VK_IMAGE_LAYOUT_GENERAL;
    VkImageLayout sNoHandLayout = VK_IMAGE_LAYOUT_GENERAL;

    if (g_res.mvPipeline && g_res.descSet[slot]) {
        VkImageMemoryBarrier preMv[6] = {
            makeBarrier(sColor.vkImage, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                        sColorLayout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),
            makeBarrier(sDepth.vkImage, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                        sDepthLayout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),
            makeBarrier(sNoHand.vkImage, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                        sNoHandLayout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),
            makeBarrier(g_res.mvImage[slot], 0, VK_ACCESS_SHADER_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL),
            makeBarrier(g_res.fgMvImage[slot], 0, VK_ACCESS_SHADER_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL),
            makeBarrier(g_res.fgDepthImage[slot], 0, VK_ACCESS_SHADER_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL),
        };
        g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                0, 0, nullptr, 0, nullptr, 6, preMv);
        sColorLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        sDepthLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        sNoHandLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        MvPushConstants pc{};
        std::memcpy(pc.reprojectMatrix, p->reprojectMatrix, sizeof(pc.reprojectMatrix));
        pc.invRenderW = 1.0f / static_cast<float>(p->renderWidth);
        pc.invRenderH = 1.0f / static_cast<float>(p->renderHeight);
        pc.curJitterNdcX = p->curJitterNdcX;
        pc.curJitterNdcY = p->curJitterNdcY;
        pc.prevJitterNdcX = p->prevJitterNdcX;
        pc.prevJitterNdcY = p->prevJitterNdcY;
        pc.hasNoHandDepth = (p->glNoHandDepthTex != 0 && p->glNoHandDepthTex != p->glWorldDepthTex) ? 1.0f : 0.0f;
        pc.depthMode = p->depthMode;

        g_vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_res.mvPipeline);
        g_vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_res.pipeLayout, 0, 1, &g_res.descSet[slot], 0, nullptr);
        g_vk.CmdPushConstants(cmd, g_res.pipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
        g_vk.CmdDispatch(cmd, (p->renderWidth + 7) / 8, (p->renderHeight + 7) / 8, 1);
        ranMv = true;
    }

    if (wantUpscale && fsrReady && ranMv) {
        VkImageMemoryBarrier preFsr[2] = {
            makeBarrier(g_res.mvImage[slot], VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                        VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),
            makeBarrier(g_res.outImage[slot], 0, VK_ACCESS_SHADER_WRITE_BIT,
                        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL)
        };
        g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                0, 0, nullptr, 0, nullptr, 2, preFsr);

        ffxDispatchDescUpscale dispatch{};
        dispatch.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
        dispatch.commandList = reinterpret_cast<void*>(cmd);
        dispatch.color = makeVkFfxResource(sColor.vkImage, VK_FORMAT_R8G8B8A8_UNORM, p->renderWidth, p->renderHeight,
                                           FFX_API_RESOURCE_USAGE_READ_ONLY, FFX_API_RESOURCE_STATE_COMPUTE_READ);
        dispatch.depth = makeVkFfxResource(sDepth.vkImage, VK_FORMAT_R32_SFLOAT, p->renderWidth, p->renderHeight,
                                           FFX_API_RESOURCE_USAGE_READ_ONLY, FFX_API_RESOURCE_STATE_COMPUTE_READ);
        dispatch.motionVectors = makeVkFfxResource(g_res.mvImage[slot], VK_FORMAT_R16G16_SFLOAT, p->renderWidth, p->renderHeight,
                                                   FFX_API_RESOURCE_USAGE_READ_ONLY, FFX_API_RESOURCE_STATE_COMPUTE_READ);
        dispatch.output = makeVkFfxResource(g_res.outImage[slot], VK_FORMAT_R8G8B8A8_UNORM, p->upscaleWidth, p->upscaleHeight,
                                            FFX_API_RESOURCE_USAGE_UAV, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);

        dispatch.jitterOffset = { p->jitterX, p->jitterY };
        dispatch.motionVectorScale = { static_cast<float>(p->renderWidth), static_cast<float>(p->renderHeight) };
        dispatch.renderSize = { p->renderWidth, p->renderHeight };
        dispatch.upscaleSize = { p->upscaleWidth, p->upscaleHeight };
        dispatch.enableSharpening = p->enableSharpening != 0;
        dispatch.sharpness = p->sharpness;
        dispatch.frameTimeDelta = std::max(0.1f, p->frameTimeDeltaMs);
        dispatch.preExposure = 1.0f;
        dispatch.reset = p->resetHistory != 0;
        dispatch.cameraNear = std::max(0.01f, p->cameraNear);
        dispatch.cameraFar = std::max(1.0f, p->cameraFar);
        dispatch.cameraFovAngleVertical = std::max(0.1f, p->cameraFovVerticalRad);
        dispatch.viewSpaceToMetersFactor = 1.0f;
        dispatch.flags = FFX_UPSCALE_FLAG_NON_LINEAR_COLOR_SRGB;

        ffxReturnCode_t rc = g_ffxDispatch(&g_fsrContext, &dispatch.header);
        fsrRc = static_cast<int32_t>(rc);
        if (rc == FFX_API_RETURN_OK) {
            ranFsr = true;
            VkImageMemoryBarrier postFsr[2] = {
                makeBarrier(g_res.outImage[slot], VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                            VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL),
                makeBarrier(sUpscaled.vkImage, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)
            };
            g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                    0, 0, nullptr, 0, nullptr, 2, postFsr);

            VkImageCopy region{};
            region.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            region.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            region.extent = { p->upscaleWidth, p->upscaleHeight, 1 };
            g_vk.CmdCopyImage(cmd, g_res.outImage[slot], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                              sUpscaled.vkImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

            VkImageMemoryBarrier toGl = makeBarrier(sUpscaled.vkImage, VK_ACCESS_TRANSFER_WRITE_BIT,
                                                    VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
                                                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL);
            g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                    0, 0, nullptr, 0, nullptr, 1, &toGl);
        }
    }

    if (wantUpscale && !ranFsr) {
        VkImageMemoryBarrier preB[2] = {
            makeBarrier(sColor.vkImage, VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                        sColorLayout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL),
            makeBarrier(sUpscaled.vkImage, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)
        };
        g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 2, preB);
        sColorLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        VkImageBlit blit{};
        blit.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        blit.srcOffsets[1] = { static_cast<int32_t>(p->renderWidth), static_cast<int32_t>(p->renderHeight), 1 };
        blit.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        blit.dstOffsets[1] = { static_cast<int32_t>(p->upscaleWidth), static_cast<int32_t>(p->upscaleHeight), 1 };
        g_vk.CmdBlitImage(cmd, sColor.vkImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                          sUpscaled.vkImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
        VkImageMemoryBarrier postB = makeBarrier(sUpscaled.vkImage, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT,
                                                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL);
        g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &postB);
    }

    if (wantFg && ranMv && g_fgSwapchain != VK_NULL_HANDLE &&
        ensureFgContextLocked(hudlessW, hudlessH,
                              std::max(hudlessW, p->renderWidth),
                              std::max(hudlessH, p->renderHeight),
                              p->depthMode)) {

        ++g_fgFrameId;
        VkImage curHudless = g_res.fgHudlessImage[slot];
        VkImage hudlessSrc = ranFsr ? g_res.outImage[slot] : sColor.vkImage;
        VkImageLayout hudlessSrcOld = ranFsr ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : sColorLayout;
        uint32_t srcW = ranFsr ? p->upscaleWidth : p->renderWidth;
        uint32_t srcH = ranFsr ? p->upscaleHeight : p->renderHeight;

        VkImageMemoryBarrier preH[2] = {
            makeBarrier(hudlessSrc, VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                        hudlessSrcOld, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL),
            makeBarrier(curHudless, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)
        };
        g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 2, preH);
        if (!ranFsr) sColorLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;

        VkImageBlit flipBlit{};
        flipBlit.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        flipBlit.srcOffsets[0] = { 0, static_cast<int32_t>(srcH), 0 };
        flipBlit.srcOffsets[1] = { static_cast<int32_t>(srcW), 0, 1 };
        flipBlit.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        flipBlit.dstOffsets[0] = { 0, 0, 0 };
        flipBlit.dstOffsets[1] = { static_cast<int32_t>(hudlessW), static_cast<int32_t>(hudlessH), 1 };
        g_vk.CmdBlitImage(cmd, hudlessSrc, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                          curHudless, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &flipBlit,
                          (srcW == hudlessW && srcH == hudlessH) ? VK_FILTER_NEAREST : VK_FILTER_LINEAR);

        VkImageMemoryBarrier postH[3] = {
            makeBarrier(curHudless, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),
            makeBarrier(g_res.fgMvImage[slot], VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                        VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),
            makeBarrier(g_res.fgDepthImage[slot], VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                        VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
        };
        g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 3, postH);

        ffxConfigureDescFrameGeneration fgCfg{};
        fgCfg.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
        fgCfg.swapChain = reinterpret_cast<void*>(g_fgSwapchain);
        fgCfg.frameGenerationCallback = fgDispatchCallback;
        fgCfg.frameGenerationCallbackUserContext = &g_fgContext;
        fgCfg.frameGenerationEnabled = true;
        fgCfg.allowAsyncWorkloads = true;
        fgCfg.HUDLessColor = makeVkFfxResource(curHudless, g_res.fgHudlessFmt, hudlessW, hudlessH,
                                               FFX_API_RESOURCE_USAGE_READ_ONLY, FFX_API_RESOURCE_STATE_COMPUTE_READ);
        fgCfg.generationRect = { 0, 0, static_cast<int32_t>(hudlessW), static_cast<int32_t>(hudlessH) };
        fgCfg.frameID = g_fgFrameId;
        ffxReturnCode_t cfgRc = g_ffxConfigure(&g_fgContext, &fgCfg.header);

        ffxDispatchDescFrameGenerationPrepareV2 fgPrep{};
        fgPrep.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE_V2;
        fgPrep.frameID = g_fgFrameId;
        fgPrep.commandList = reinterpret_cast<void*>(cmd);
        fgPrep.renderSize = { p->renderWidth, p->renderHeight };
        fgPrep.jitterOffset = { p->jitterX, -p->jitterY };
        fgPrep.motionVectorScale = { static_cast<float>(p->renderWidth), static_cast<float>(p->renderHeight) };
        fgPrep.frameTimeDelta = std::max(0.1f, p->frameTimeDeltaMs);
        fgPrep.reset = p->resetHistory != 0;
        fgPrep.cameraNear = std::max(0.01f, p->cameraNear);
        fgPrep.cameraFar = std::max(1.0f, p->cameraFar);
        fgPrep.cameraFovAngleVertical = std::max(0.1f, p->cameraFovVerticalRad);
        fgPrep.viewSpaceToMetersFactor = 1.0f;
        fgPrep.depth = makeVkFfxResource(g_res.fgDepthImage[slot], VK_FORMAT_R32_SFLOAT, p->renderWidth, p->renderHeight,
                                         FFX_API_RESOURCE_USAGE_READ_ONLY, FFX_API_RESOURCE_STATE_COMPUTE_READ);
        fgPrep.motionVectors = makeVkFfxResource(g_res.fgMvImage[slot], VK_FORMAT_R16G16_SFLOAT, p->renderWidth, p->renderHeight,
                                                 FFX_API_RESOURCE_USAGE_READ_ONLY, FFX_API_RESOURCE_STATE_COMPUTE_READ);
        std::memcpy(fgPrep.cameraPosition, p->cameraPos, sizeof(fgPrep.cameraPosition));
        std::memcpy(fgPrep.cameraUp,       p->cameraUp, sizeof(fgPrep.cameraUp));
        std::memcpy(fgPrep.cameraRight,    p->cameraRight, sizeof(fgPrep.cameraRight));
        std::memcpy(fgPrep.cameraForward,  p->cameraForward, sizeof(fgPrep.cameraForward));

        if (p->resetHistory != 0) g_fgResetThisFrame.store(true);
        ffxReturnCode_t prepRc = (cfgRc == FFX_API_RETURN_OK) ? g_ffxDispatch(&g_fgContext, &fgPrep.header) : cfgRc;
        g_fgLastRc = (cfgRc != FFX_API_RETURN_OK) ? static_cast<int32_t>(cfgRc) : static_cast<int32_t>(prepRc);
        bool fgOk = (cfgRc == FFX_API_RETURN_OK && prepRc == FFX_API_RETURN_OK);
        if (!fgOk && cfgRc == FFX_API_RETURN_OK) {
            fgCfg.frameGenerationEnabled = false;
            g_ffxConfigure(&g_fgContext, &fgCfg.header);
        }
        g_fgPreparedThisFrame.store(fgOk);
        g_fgEnabledNow.store(fgOk);
    }

    {
        VkImageMemoryBarrier backGl[3];
        uint32_t n = 0;
        if (sColorLayout != VK_IMAGE_LAYOUT_GENERAL) {
            backGl[n++] = makeBarrier(sColor.vkImage, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT,
                                      VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_MEMORY_READ_BIT, sColorLayout, VK_IMAGE_LAYOUT_GENERAL);
        }
        if (sDepthLayout != VK_IMAGE_LAYOUT_GENERAL) {
            backGl[n++] = makeBarrier(sDepth.vkImage, VK_ACCESS_SHADER_READ_BIT,
                                      VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_MEMORY_READ_BIT, sDepthLayout, VK_IMAGE_LAYOUT_GENERAL);
        }
        if (sNoHandLayout != VK_IMAGE_LAYOUT_GENERAL) {
            backGl[n++] = makeBarrier(sNoHand.vkImage, VK_ACCESS_SHADER_READ_BIT,
                                      VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_MEMORY_READ_BIT, sNoHandLayout, VK_IMAGE_LAYOUT_GENERAL);
        }
        if (n > 0) {
            g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, n, backGl);
        }
    }

    if (g_res.tsPool && g_vk.CmdWriteTimestamp) {
        g_vk.CmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g_res.tsPool, tsBase + 1);
    }
    status = g_vk.EndCommandBuffer(cmd);
    if (status != VK_SUCCESS) return failWorld("world end", status);

    VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores = &sSemIn.vkSem;
    si.pWaitDstStageMask = &waitStage;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    if (wantUpscale) {
        si.signalSemaphoreCount = 1;
        si.pSignalSemaphores = &sSemOut.vkSem;
    }
    status = submitFrameLocked(g_res.worldFence[slot], si);
    if (status != VK_SUCCESS) return failWorld("world submit", status);

    g_res.tsHasData[slot] = g_res.tsPool != VK_NULL_HANDLE;

    if (wantUpscale) {
        GlStateGuard guard;
        GLuint waitTex = sUpscaled.glTex;
        GLenum waitLay = GL_LAYOUT_GENERAL_EXT;
        g_gl.WaitSemaphoreEXT(sSemOut.glSem, 0, nullptr, 1, &waitTex, &waitLay);
        glBlitColorTex(sUpscaled.glTex, p->upscaleWidth, p->upscaleHeight,
                       p->glDstMainColorTex, p->upscaleWidth, p->upscaleHeight);
    }

    if (wantUpscale && g_gl.GetError() != 0) return failWorld("world GL wait/blit", VK_ERROR_UNKNOWN);
    return wantUpscale ? (ranFsr ? 0 : fsrRc) : 0;
}

RDNA4_API void rdna4_glvk_set_presenter_visible(uint32_t visible) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_childHwnd) return;
    bool v = (visible != 0);
    if (!v) drainFgPresentsLocked();
    if (v != g_childVisible) {
        ShowWindow(g_childHwnd, v ? SW_SHOWNOACTIVATE : SW_HIDE);
        g_childVisible = v;
    }
}

RDNA4_API void rdna4_glvk_suspend_idle(void) {
    std::lock_guard<std::mutex> lock(g_mutex);
    hidePresenterLocked();
    g_skipPresent = false;
    destroyPresenterSwapchainLocked();
    if (g_fsrContext && g_ffxDestroyContext) {
        safeDeviceWaitIdle();
        g_ffxDestroyContext(&g_fsrContext, nullptr);
        g_fsrContext = nullptr;
    }
    g_ctxRenderW = g_ctxRenderH = g_ctxUpscaleW = g_ctxUpscaleH = g_ctxFlags = 0;
    g_ctxVersionId = 0;
    destroyPipelineResourcesLocked(true);
    destroyFrameRingLocked(true);
    g_res.lastGpuMs = 0.0f;
}

RDNA4_API int32_t rdna4_glvk_present(uint32_t glFinalColorTex, uint32_t width, uint32_t height, uint32_t wantPresenter, uint32_t vsync) {
    std::lock_guard<std::mutex> lock(g_mutex);
    auto fallback = []() {
        hidePresenterLocked();
        return 0;
    };
    auto failPresent = [](const char* stage, VkResult error) {
        recoverFrameLocked(stage, error);
        return 0;
    };
    if (g_skipPresent) {
        g_skipPresent = false;
        return fallback();
    }
    if (!g_initialized || !g_vkDevice || !g_surface || !g_gl.hasInterop) return fallback();
    if (!wantPresenter || !glFinalColorTex || width < 64 || height < 64 || (g_mcHwnd && IsIconic(g_mcHwnd))) {
        if (g_childVisible) drainFgPresentsLocked();
        return fallback();
    }

    RECT rc{};
    if (g_mcHwnd) GetClientRect(g_mcHwnd, &rc);
    uint32_t clientW = (rc.right > rc.left) ? static_cast<uint32_t>(rc.right - rc.left) : width;
    uint32_t clientH = (rc.bottom > rc.top) ? static_cast<uint32_t>(rc.bottom - rc.top) : height;
    if (clientW < 64 || clientH < 64) return fallback();
    if (!ensurePresenterSwapchainLocked(clientW, clientH, vsync)) return fallback();
    beginInteropGlChecks();

    if (!g_res.finalBackbuffer[0].vkImage || g_res.upscaleW != width || g_res.upscaleH != height) {
        uint32_t rw = g_res.renderW > 0 ? g_res.renderW : width;
        uint32_t rh = g_res.renderH > 0 ? g_res.renderH : height;
        if (!ensurePipelineResourcesLocked(rw, rh, width, height, g_fgSwapchainW, g_fgSwapchainH, true)) {
            return fallback();
        }
    }
    if (!ensureGlHelpers()) return fallback();

    if (!g_fgPreparedThisFrame.exchange(false) && g_fgEnabledNow.load()) {
        drainFgPresentsLocked();
    }

    uint32_t slot = g_res.presentRingIdx % kFrameRing;
    ++g_res.presentRingIdx;
    VkResult status = g_vk.WaitForFences(g_vkDevice, 1, &g_res.presentFence[slot], VK_TRUE, kWaitNs);
    if (status == VK_TIMEOUT) return fallback();
    if (status != VK_SUCCESS) return failPresent("present fence wait", status);
    status = g_vk.ResetCommandPool(g_vkDevice, g_res.presentCmdPool[slot], 0);
    if (status != VK_SUCCESS) return failPresent("present pool reset", status);

    uint32_t imgIdx = 0;
    VkResult ar = g_fgFuncs.pOutAcquireNextImageKHR(g_vkDevice, g_fgSwapchain, kWaitNs, g_res.imgAvailSem[slot], VK_NULL_HANDLE, &imgIdx);
    if (ar == VK_TIMEOUT || ar == VK_NOT_READY) return fallback();
    if (ar == VK_ERROR_OUT_OF_DATE_KHR) {
        destroyPresenterSwapchainLocked();
        return fallback();
    }
    if (ar != VK_SUCCESS && ar != VK_SUBOPTIMAL_KHR) return failPresent("acquire", ar);
    if (imgIdx >= g_swapchainImages.size()) return failPresent("swapchain image index", VK_ERROR_UNKNOWN);
    VkImage scImg = g_swapchainImages[imgIdx];

    SharedImage& sFinal = g_res.finalBackbuffer[slot];
    SharedSemaphore& sSemPres = g_res.semGlToVkPresent[slot];

    {
        GlStateGuard guard;
        glBlitColorTex(glFinalColorTex, width, height, sFinal.glTex, width, height);
        g_gl.MemoryBarrier(GL_FRAMEBUFFER_BARRIER_BIT);
        GLuint tex = sFinal.glTex;
        GLenum lay = GL_LAYOUT_GENERAL_EXT;
        g_gl.SignalSemaphoreEXT(sSemPres.glSem, 0, nullptr, 1, &tex, &lay);
        g_gl.Flush();
    }

    VkCommandBuffer cmd = g_res.presentCmdBuf[slot];
    VkCommandBufferBeginInfo cbi{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr };
    if (g_gl.GetError() != 0) return failPresent("present GL signal", VK_ERROR_UNKNOWN);
    status = g_vk.BeginCommandBuffer(cmd, &cbi);
    if (status != VK_SUCCESS) return failPresent("present begin", status);

    VkImageMemoryBarrier pre[2] = {
        makeBarrier(sFinal.vkImage, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                    VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL),
        makeBarrier(scImg, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                    VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)
    };
    g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 2, pre);

    VkImageBlit flip{};
    flip.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    flip.srcOffsets[0] = { 0, static_cast<int32_t>(height), 0 };
    flip.srcOffsets[1] = { static_cast<int32_t>(width), 0, 1 };
    flip.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    flip.dstOffsets[0] = { 0, 0, 0 };
    flip.dstOffsets[1] = { static_cast<int32_t>(g_fgSwapchainW), static_cast<int32_t>(g_fgSwapchainH), 1 };
    g_vk.CmdBlitImage(cmd, sFinal.vkImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                      scImg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &flip,
                      (width == g_fgSwapchainW && height == g_fgSwapchainH) ? VK_FILTER_NEAREST : VK_FILTER_LINEAR);

    VkImageMemoryBarrier post[2] = {
        makeBarrier(sFinal.vkImage, VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_MEMORY_WRITE_BIT,
                    VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL),
        makeBarrier(scImg, VK_ACCESS_TRANSFER_WRITE_BIT, 0,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR)
    };
    g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 2, post);
    status = g_vk.EndCommandBuffer(cmd);
    if (status != VK_SUCCESS) return failPresent("present end", status);

    VkSemaphore waitSems[2] = { sSemPres.vkSem, g_res.imgAvailSem[slot] };
    VkPipelineStageFlags waitStages[2] = { VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT };
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.waitSemaphoreCount = 2;
    si.pWaitSemaphores = waitSems;
    si.pWaitDstStageMask = waitStages;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &g_res.renderDoneSem[slot];
    status = submitFrameLocked(g_res.presentFence[slot], si);
    if (status != VK_SUCCESS) return failPresent("present submit", status);

    VkPresentInfoKHR pi{};
    pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &g_res.renderDoneSem[slot];
    pi.swapchainCount = 1;
    pi.pSwapchains = &g_fgSwapchain;
    pi.pImageIndices = &imgIdx;
    VkResult pr = g_fgFuncs.pOutQueuePresentKHR(g_gfxQueue, &pi);
    if (pr != VK_SUCCESS && pr != VK_SUBOPTIMAL_KHR) return failPresent("queue present", pr);
    if (!g_childVisible && g_childHwnd) {
        ShowWindow(g_childHwnd, SW_SHOWNOACTIVATE);
        g_childVisible = true;
    }
    return 1;
}

} // extern "C"
