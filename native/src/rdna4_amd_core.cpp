#define RDNA4_EXPORTS
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define VK_USE_PLATFORM_WIN32_KHR
#define VK_NO_PROTOTYPES

#include "rdna4_api.h"

#include <windows.h>
#include <dxgi1_4.h>
#include <vulkan/vulkan.h>
#include "rdna4_device.h"
#include <ffx_api.h>
#include <ffx_api_types.h>
#include <vk/ffx_api_vk.h>
#include <ffx_upscale.h>
#include <ffx_framegeneration.h>
#include <vk/ffx_api_framegeneration_vk.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>
#include <mutex>

namespace {

std::mutex g_mutex;

// Dynamically loaded Vulkan loader
HMODULE g_vkDll = nullptr;
PFN_vkGetInstanceProcAddr g_vkGetInstanceProcAddr = nullptr;
PFN_vkGetDeviceProcAddr g_vkGetDeviceProcAddr = nullptr;

// Internal telemetry instance & chosen AMD discrete physical device
VkInstance g_probeInstance = VK_NULL_HANDLE;
// The game owns its VkInstance. Only an instance created by our standalone
// probe may be destroyed by rdna4_shutdown.
VkInstance g_ownedProbeInstance = VK_NULL_HANDLE;
VkPhysicalDevice g_probePhysDev = VK_NULL_HANDLE;
uint32_t g_amdDeviceId = 0;
rdna4::Adapter g_adapter;
float g_timestampPeriodNs = 0;
uint32_t g_timestampBits = 0;
bool g_probeHasMemBudget = false;
PFN_vkGetPhysicalDeviceMemoryProperties2 g_vkGetPhysDevMemProps2 = nullptr;
PFN_vkGetPhysicalDeviceMemoryProperties g_vkGetPhysDevMemProps = nullptr;

// DXGI Adapter3 for exact Windows WDDM process VRAM telemetry
HMODULE g_dxgiDll = nullptr;
IDXGIAdapter3* g_dxgiAdapter3 = nullptr;

// Anti-Lag 2 attached to Minecraft's VkDevice
VkDevice g_antiLagDevice = VK_NULL_HANDLE;
PFN_vkAntiLagUpdateAMD g_vkAntiLagUpdateAMD = nullptr;
rdna4::AntiLagFrame g_antiLagFrame;

// FidelityFX SDK v2.4.0 dynamic loader
HMODULE g_ffxLoaderDll = nullptr;
PfnFfxCreateContext  g_ffxCreateContext = nullptr;
PfnFfxDestroyContext g_ffxDestroyContext = nullptr;
PfnFfxConfigure      g_ffxConfigure = nullptr;
PfnFfxQuery          g_ffxQuery = nullptr;
PfnFfxDispatch       g_ffxDispatch = nullptr;

// Attached Vulkan handles for FSR 4 + FG
VkPhysicalDevice g_fsrPhysDev = VK_NULL_HANDLE;
VkDevice g_fsrDevice = VK_NULL_HANDLE;
VkDevice g_standaloneDevice = VK_NULL_HANDLE;

// FSR 4.1.2 Upscaler context
struct FfxProviderEntry {
    uint64_t id;
    std::string name;
};
ffxContext g_fsrContext = nullptr;
uint32_t g_ctxRenderW = 0, g_ctxRenderH = 0, g_ctxUpscaleW = 0, g_ctxUpscaleH = 0, g_ctxFlags = 0;
uint64_t g_ctxVersionId = 0;
uint64_t g_desiredUpscaleVersionId = 0; // 0 = auto (default latest, e.g. 4.1.2)
std::vector<FfxProviderEntry> g_upscaleProviders;
std::string g_activeFsrVersion = "Not Loaded";

// FSR 4.0.2 Frame Generation Swapchain + FG Context
VkQueue  g_graphicsQueue = VK_NULL_HANDLE;
uint32_t g_graphicsFam   = 0;
VkQueue  g_computeQueue  = VK_NULL_HANDLE;
uint32_t g_computeFam    = 0;
VkQueue  g_transferQueue = VK_NULL_HANDLE;
uint32_t g_transferFam   = 0;
VkQueue  g_fgPresentQueue = VK_NULL_HANDLE;
uint32_t g_fgPresentFam   = 0;
VkQueue  g_fgDedicatedComputeQueue = VK_NULL_HANDLE;
uint32_t g_fgDedicatedComputeFam   = 0;

// Actual queue handles registered into FFX Swapchain (used by thread-safe submitFunc callbacks)
VkQueue  g_fgBoundGameQueue    = VK_NULL_HANDLE;
VkQueue  g_fgBoundComputeQueue = VK_NULL_HANDLE;
VkQueue  g_fgBoundPresentQueue = VK_NULL_HANDLE;

// Leaf per-queue mutexes: ONLY held around raw driver vkQueueSubmit / vkQueueSubmit2KHR / vkQueueWaitIdle / vkDeviceWaitIdle.
// NEVER held while calling into FFX API or acquiring g_mutex (100% deadlock-free).
std::mutex g_gfxQueueMutex;
std::mutex g_computeQueueMutex;
std::mutex g_presentQueueMutex;

ffxContext g_fgSwapchainContext = nullptr;
ffxContext g_fgContext = nullptr;
VkSwapchainKHR g_fgSwapchain = VK_NULL_HANDLE;
VkSwapchainKHR g_lastFgSwapchainHandle = VK_NULL_HANDLE; // Tracks FFX swapchain handle even after shutdown so raw vkDestroySwapchainKHR is NEVER called on it!
uint32_t g_fgSwapchainW = 0, g_fgSwapchainH = 0; // Exact Swapchain imageExtent (never overwritten by mainRenderTarget size!)
uint32_t g_fgDisplayW = 0, g_fgDisplayH = 0;     // Current g_fgContext displaySize
VkFormat g_fgBackBufferVkFmt = VK_FORMAT_B8G8R8A8_UNORM;
uint32_t g_fgMaxRenderW = 0, g_fgMaxRenderH = 0;
ffxQueryDescSwapchainReplacementFunctionsVK g_fgFuncs{};
std::atomic<bool> g_fgSwapchainActive{false};
std::atomic<bool> g_fgPreparedThisFrame{false};
std::atomic<bool> g_fgEnabledNow{false};
std::atomic<bool> g_fgResetThisFrame{true};
uint64_t g_fgFrameId = 0;
int32_t  g_fgLastRc = -1;
std::string g_activeFgVersion = "Not Loaded";

// Loaded Vulkan device functions
struct VkDevFuncs {
    PFN_vkDeviceWaitIdle            DeviceWaitIdle = nullptr;
    PFN_vkQueueSubmit               QueueSubmit = nullptr;
    PFN_vkQueueSubmit2KHR           QueueSubmit2KHR = nullptr;
    PFN_vkQueueWaitIdle             QueueWaitIdle = nullptr;
    PFN_vkCreateImage               CreateImage = nullptr;
    PFN_vkDestroyImage              DestroyImage = nullptr;
    PFN_vkGetImageMemoryRequirements GetImageMemoryRequirements = nullptr;
    PFN_vkAllocateMemory            AllocateMemory = nullptr;
    PFN_vkFreeMemory                FreeMemory = nullptr;
    PFN_vkBindImageMemory           BindImageMemory = nullptr;
    PFN_vkCreateImageView           CreateImageView = nullptr;
    PFN_vkDestroyImageView          DestroyImageView = nullptr;
    PFN_vkCreateSampler             CreateSampler = nullptr;
    PFN_vkDestroySampler            DestroySampler = nullptr;
    PFN_vkCreateShaderModule        CreateShaderModule = nullptr;
    PFN_vkDestroyShaderModule       DestroyShaderModule = nullptr;
    PFN_vkCreateDescriptorSetLayout CreateDescriptorSetLayout = nullptr;
    PFN_vkDestroyDescriptorSetLayout DestroyDescriptorSetLayout = nullptr;
    PFN_vkCreatePipelineLayout      CreatePipelineLayout = nullptr;
    PFN_vkDestroyPipelineLayout     DestroyPipelineLayout = nullptr;
    PFN_vkCreateComputePipelines    CreateComputePipelines = nullptr;
    PFN_vkDestroyPipeline           DestroyPipeline = nullptr;
    PFN_vkCreateDescriptorPool      CreateDescriptorPool = nullptr;
    PFN_vkDestroyDescriptorPool     DestroyDescriptorPool = nullptr;
    PFN_vkAllocateDescriptorSets    AllocateDescriptorSets = nullptr;
    PFN_vkUpdateDescriptorSets      UpdateDescriptorSets = nullptr;
    PFN_vkCreateQueryPool           CreateQueryPool = nullptr;
    PFN_vkDestroyQueryPool          DestroyQueryPool = nullptr;
    PFN_vkGetQueryPoolResults       GetQueryPoolResults = nullptr;
    PFN_vkCmdPipelineBarrier        CmdPipelineBarrier = nullptr;
    PFN_vkCmdBindPipeline           CmdBindPipeline = nullptr;
    PFN_vkCmdBindDescriptorSets     CmdBindDescriptorSets = nullptr;
    PFN_vkCmdPushConstants          CmdPushConstants = nullptr;
    PFN_vkCmdDispatch               CmdDispatch = nullptr;
    PFN_vkCmdCopyImage              CmdCopyImage = nullptr;
    PFN_vkCmdBlitImage              CmdBlitImage = nullptr;
    PFN_vkResetQueryPool ResetQueryPool = nullptr;
    PFN_vkCmdWriteTimestamp         CmdWriteTimestamp = nullptr;
    PFN_vkCreateSwapchainKHR        CreateSwapchainKHR = nullptr;
    PFN_vkDestroySwapchainKHR       DestroySwapchainKHR = nullptr;
    PFN_vkGetSwapchainImagesKHR     GetSwapchainImagesKHR = nullptr;
    PFN_vkAcquireNextImageKHR       AcquireNextImageKHR = nullptr;
    PFN_vkQueuePresentKHR           QueuePresentKHR = nullptr;
    bool loaded = false;
} g_vk;

struct MvPushConstants {
    float reprojectMatrix[16];
    float invRenderW;
    float invRenderH;
    float curJitterNdcX;
    float curJitterNdcY;
    float prevJitterNdcX;
    float prevJitterNdcY;
    float pad0;
    float pad1;
};

struct Fsr4VkResources {
    uint32_t renderW = 0;
    uint32_t renderH = 0;
    uint32_t upscaleW = 0;
    uint32_t upscaleH = 0;
    uint32_t hudlessW = 0;
    uint32_t hudlessH = 0;

    // Offscreen orientation (for FSR 4.1.2 Upscaling)
    VkImage mvImage = VK_NULL_HANDLE;
    VkDeviceMemory mvMem = VK_NULL_HANDLE;
    VkImageView mvView = VK_NULL_HANDLE;

    VkImage outImage = VK_NULL_HANDLE;
    VkDeviceMemory outMem = VK_NULL_HANDLE;
    VkImageView outView = VK_NULL_HANDLE;

    // Right-side-up swapchain orientation (for FSR 4.0.2 Frame Generation)
    VkImage fgMvImage = VK_NULL_HANDLE;
    VkDeviceMemory fgMvMem = VK_NULL_HANDLE;
    VkImageView fgMvView = VK_NULL_HANDLE;

    VkImage fgDepthImage = VK_NULL_HANDLE;
    VkDeviceMemory fgDepthMem = VK_NULL_HANDLE;
    VkImageView fgDepthView = VK_NULL_HANDLE;

    static constexpr uint32_t kHudlessRing = 3;
    VkImage fgHudlessImage[kHudlessRing] = { VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE };
    VkDeviceMemory fgHudlessMem[kHudlessRing] = { VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE };
    VkImageView fgHudlessView[kHudlessRing] = { VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE };
    VkFormat fgHudlessFmt = VK_FORMAT_UNDEFINED;

    VkImage cachedDepthImage = VK_NULL_HANDLE;
    VkImageView cachedDepthView = VK_NULL_HANDLE;
    VkImage cachedNoHandDepthImage = VK_NULL_HANDLE;
    VkImageView cachedNoHandDepthView = VK_NULL_HANDLE;

    VkSampler nearestSampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout descSetLayout = VK_NULL_HANDLE;
    VkPipelineLayout pipeLayout = VK_NULL_HANDLE;
    VkPipeline mvPipeline = VK_NULL_HANDLE;
    VkDescriptorPool descPool = VK_NULL_HANDLE;
    VkDescriptorSet descSet = VK_NULL_HANDLE;

    VkQueryPool tsPool = VK_NULL_HANDLE;
    static constexpr uint32_t timerSlots = 8;
    bool tsHasData[timerSlots] = {};
    uint32_t tsCursor = 0;
    float lastGpuMs = 0.0f;
} g_res;

std::vector<uint32_t> g_mvSpirv;

HMODULE g_avrtDll = nullptr;
HMODULE g_winmmDll = nullptr;
bool g_timerBoosted = false;

bool ensureVulkanLoader() {
    if (g_vkDll && g_vkGetInstanceProcAddr) return true;
    g_vkDll = LoadLibraryW(L"vulkan-1.dll");
    if (!g_vkDll) return false;
    g_vkGetInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(
        GetProcAddress(g_vkDll, "vkGetInstanceProcAddr"));
    g_vkGetDeviceProcAddr = reinterpret_cast<PFN_vkGetDeviceProcAddr>(
        GetProcAddress(g_vkDll, "vkGetDeviceProcAddr"));
    return g_vkGetInstanceProcAddr != nullptr && g_vkGetDeviceProcAddr != nullptr;
}

template<typename T>
T loadInstanceProc(VkInstance inst, const char* name) {
    return reinterpret_cast<T>(g_vkGetInstanceProcAddr(inst, name));
}

template<typename T>
T loadDeviceProc(VkDevice dev, const char* name) {
    return reinterpret_cast<T>(g_vkGetDeviceProcAddr(dev, name));
}

bool loadVkDeviceFunctions(VkDevice dev) {
    if (!dev || !ensureVulkanLoader()) return false;
#define LOAD_VK(name) g_vk.name = loadDeviceProc<PFN_vk##name>(dev, "vk" #name)
    LOAD_VK(DeviceWaitIdle);
    LOAD_VK(QueueSubmit);
    LOAD_VK(QueueSubmit2KHR);
    if (!g_vk.QueueSubmit2KHR) {
        g_vk.QueueSubmit2KHR = loadDeviceProc<PFN_vkQueueSubmit2KHR>(dev, "vkQueueSubmit2");
    }
    LOAD_VK(QueueWaitIdle);
    LOAD_VK(CreateImage);
    LOAD_VK(DestroyImage);
    LOAD_VK(GetImageMemoryRequirements);
    LOAD_VK(AllocateMemory);
    LOAD_VK(FreeMemory);
    LOAD_VK(BindImageMemory);
    LOAD_VK(CreateImageView);
    LOAD_VK(DestroyImageView);
    LOAD_VK(CreateSampler);
    LOAD_VK(DestroySampler);
    LOAD_VK(CreateShaderModule);
    LOAD_VK(DestroyShaderModule);
    LOAD_VK(CreateDescriptorSetLayout);
    LOAD_VK(DestroyDescriptorSetLayout);
    LOAD_VK(CreatePipelineLayout);
    LOAD_VK(DestroyPipelineLayout);
    LOAD_VK(CreateComputePipelines);
    LOAD_VK(DestroyPipeline);
    LOAD_VK(CreateDescriptorPool);
    LOAD_VK(DestroyDescriptorPool);
    LOAD_VK(AllocateDescriptorSets);
    LOAD_VK(UpdateDescriptorSets);
    LOAD_VK(CreateQueryPool);
    LOAD_VK(DestroyQueryPool);
    LOAD_VK(GetQueryPoolResults);
    LOAD_VK(CmdPipelineBarrier);
    LOAD_VK(CmdBindPipeline);
    LOAD_VK(CmdBindDescriptorSets);
    LOAD_VK(CmdPushConstants);
    LOAD_VK(CmdDispatch);
    LOAD_VK(CmdCopyImage);
    LOAD_VK(CmdBlitImage);
    LOAD_VK(ResetQueryPool);
    LOAD_VK(CmdWriteTimestamp);
    LOAD_VK(CreateSwapchainKHR);
    LOAD_VK(DestroySwapchainKHR);
    LOAD_VK(GetSwapchainImagesKHR);
    LOAD_VK(AcquireNextImageKHR);
    LOAD_VK(QueuePresentKHR);
#undef LOAD_VK
    g_vk.loaded = g_vk.CreateImage && g_vk.CmdPipelineBarrier && g_vk.CmdCopyImage && g_vk.CmdBlitImage;
    return g_vk.loaded;
}

void ensureDxgiAdapter() {
    if (g_dxgiAdapter3) return;
    if (!g_dxgiDll) g_dxgiDll = LoadLibraryW(L"dxgi.dll");
    if (!g_dxgiDll) return;

    using PfnCreateDXGIFactory1 = HRESULT(WINAPI*)(REFIID, void**);
    auto pfnCreate = reinterpret_cast<PfnCreateDXGIFactory1>(GetProcAddress(g_dxgiDll, "CreateDXGIFactory1"));
    if (!pfnCreate) return;

    IDXGIFactory1* factory = nullptr;
    if (FAILED(pfnCreate(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory))) || !factory) return;

    IDXGIAdapter1* best = nullptr;
    for (UINT i = 0; ; ++i) {
        IDXGIAdapter1* adapter = nullptr;
        if (FAILED(factory->EnumAdapters1(i, &adapter)) || !adapter) break;
        DXGI_ADAPTER_DESC1 desc{};
        if (SUCCEEDED(adapter->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) &&
            g_adapter.matches(&desc.AdapterLuid, nullptr)) {
            best = adapter;
            break;
        }
        adapter->Release();
    }
    factory->Release();

    if (best) {
        best->QueryInterface(__uuidof(IDXGIAdapter3), reinterpret_cast<void**>(&g_dxgiAdapter3));
        best->Release();
    }
}

bool queryDxgiVramMiB(uint64_t* outUsedMiB, uint64_t* outBudgetMiB) {
    ensureDxgiAdapter();
    if (!g_dxgiAdapter3) return false;
    DXGI_QUERY_VIDEO_MEMORY_INFO info{};
    if (FAILED(g_dxgiAdapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info))) return false;
    *outUsedMiB = info.CurrentUsage / (1024ULL * 1024ULL);
    *outBudgetMiB = info.Budget / (1024ULL * 1024ULL);
    return true;
}

typedef void* (__stdcall *AdlMallocCb)(int);
void* __stdcall adlMainAlloc(int sz) { return std::malloc(static_cast<size_t>(sz)); }

struct AdlAdapterInfo {
    int iSize;
    int iAdapterIndex;
    char strUDID[256];
    int iBusNumber;
    int iDeviceNumber;
    int iFunctionNumber;
    int iVendorID;
    char strAdapterName[256];
    char strDisplayName[256];
    int iPresent;
    int iExist;
    char strDriverPath[256];
    char strDriverPathExt[256];
    char strPNPString[256];
    int iOSDisplayIndex;
};

struct AdlSingleSensorData { int supported; int value; };
struct AdlPmLogDataOutput  { int size; AdlSingleSensorData sensors[256]; };

HMODULE g_adlDll = nullptr;
void*   g_adlCtx = nullptr;
int     g_adlAdapterIdx = -1;
bool    g_adlTriedInit = false;
using PfnAdl2Destroy = int(*)(void*);
using PfnAdl2QueryPm = int(*)(void*, int, AdlPmLogDataOutput*);
PfnAdl2Destroy g_adl2Destroy = nullptr;
PfnAdl2QueryPm g_adl2QueryPm = nullptr;

bool ensureAdl2() {
    if (g_adlCtx && g_adlAdapterIdx >= 0 && g_adl2QueryPm) return true;
    if (g_adlTriedInit) return false;
    g_adlTriedInit = true;

    g_adlDll = LoadLibraryW(L"atiadlxx.dll");
    if (!g_adlDll) return false;

    using PfnCreate = int(*)(AdlMallocCb, int, void**);
    using PfnNum    = int(*)(void*, int*);
    using PfnInfo   = int(*)(void*, AdlAdapterInfo*, int);
    auto pCreate = reinterpret_cast<PfnCreate>(GetProcAddress(g_adlDll, "ADL2_Main_Control_Create"));
    auto pNum    = reinterpret_cast<PfnNum>(GetProcAddress(g_adlDll, "ADL2_Adapter_NumberOfAdapters_Get"));
    auto pInfo   = reinterpret_cast<PfnInfo>(GetProcAddress(g_adlDll, "ADL2_Adapter_AdapterInfo_Get"));
    g_adl2Destroy = reinterpret_cast<PfnAdl2Destroy>(GetProcAddress(g_adlDll, "ADL2_Main_Control_Destroy"));
    g_adl2QueryPm = reinterpret_cast<PfnAdl2QueryPm>(GetProcAddress(g_adlDll, "ADL2_New_QueryPMLogData_Get"));
    if (!pCreate || !pNum || !pInfo || !g_adl2QueryPm) return false;

    if (pCreate(adlMainAlloc, 1, &g_adlCtx) != 0 || !g_adlCtx) {
        g_adlCtx = nullptr;
        return false;
    }

    int count = 0;
    if (pNum(g_adlCtx, &count) != 0 || count <= 0) return false;
    std::vector<AdlAdapterInfo> infos(static_cast<size_t>(count));
    if (pInfo(g_adlCtx, infos.data(), static_cast<int>(infos.size() * sizeof(AdlAdapterInfo))) != 0) return false;

    char devTag[32] = {};
    if (g_amdDeviceId != 0) {
        std::snprintf(devTag, sizeof(devTag), "DEV_%04X", g_amdDeviceId);
    }

    // ADL may list several outputs of the same board. Do not substitute
    // another GPU when the requested PCI device cannot be identified.
    int match = -1;
    for (const auto& info : infos) {
        if (!devTag[0] || !std::strstr(info.strPNPString, devTag)) continue;
        if (g_adapter.hasPci && (info.iBusNumber != int(g_adapter.pci.pciBus) ||
            info.iDeviceNumber != int(g_adapter.pci.pciDevice) ||
            info.iFunctionNumber != int(g_adapter.pci.pciFunction))) continue;
        if (match >= 0 && infos[match].iBusNumber != info.iBusNumber) return false;
        if (match < 0) match = int(&info - infos.data());
    }
    if (match >= 0) g_adlAdapterIdx = infos[match].iAdapterIndex;
    return g_adlAdapterIdx >= 0;
}

bool queryAdl2Telemetry(int32_t* outPowerW, int32_t* outUsagePct, int32_t* outEdgeTempC, int32_t* outClockMhz) {
    if (!ensureAdl2()) return false;
    AdlPmLogDataOutput out{};
    out.size = sizeof(out);
    if (g_adl2QueryPm(g_adlCtx, g_adlAdapterIdx, &out) != 0) return false;
    if (outPowerW)    *outPowerW    = out.sensors[73].supported ? out.sensors[73].value : -1;
    if (outUsagePct)  *outUsagePct  = out.sensors[19].supported ? out.sensors[19].value : -1;
    if (outEdgeTempC) *outEdgeTempC = out.sensors[8].supported  ? out.sensors[8].value  : -1;
    if (outClockMhz)  *outClockMhz  = out.sensors[1].supported  ? out.sensors[1].value  : -1;
    return true;
}

bool ensureProbeInstance() {
    if (g_probeInstance != VK_NULL_HANDLE && g_probePhysDev != VK_NULL_HANDLE) return true;
    if (!ensureVulkanLoader()) return false;

    auto pfnCreateInstance = loadInstanceProc<PFN_vkCreateInstance>(VK_NULL_HANDLE, "vkCreateInstance");
    if (!pfnCreateInstance) return false;

    VkApplicationInfo appInfo{};
    appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pApplicationName = "RDNA4Boost";
    appInfo.applicationVersion = VK_MAKE_VERSION(0, 3, 0);
    appInfo.pEngineName = "RDNA4BoostNative";
    appInfo.engineVersion = VK_MAKE_VERSION(0, 3, 0);
    appInfo.apiVersion = VK_API_VERSION_1_3;

    VkInstanceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    createInfo.pApplicationInfo = &appInfo;

    if (!g_probeInstance && pfnCreateInstance(&createInfo, nullptr, &g_probeInstance) != VK_SUCCESS) {
        appInfo.apiVersion = VK_API_VERSION_1_2;
        if (pfnCreateInstance(&createInfo, nullptr, &g_probeInstance) != VK_SUCCESS) return false;
    }

    g_ownedProbeInstance = g_probeInstance;
    auto pfnEnumeratePhysDevs = loadInstanceProc<PFN_vkEnumeratePhysicalDevices>(g_probeInstance, "vkEnumeratePhysicalDevices");
    auto pfnGetProps = loadInstanceProc<PFN_vkGetPhysicalDeviceProperties>(g_probeInstance, "vkGetPhysicalDeviceProperties");
    if (!pfnEnumeratePhysDevs || !pfnGetProps) return false;

    uint32_t count = 0;
    pfnEnumeratePhysDevs(g_probeInstance, &count, nullptr);
    if (count == 0) return false;
    std::vector<VkPhysicalDevice> devs(count);
    pfnEnumeratePhysDevs(g_probeInstance, &count, devs.data());

    VkPhysicalDevice bestAmdDiscrete = VK_NULL_HANDLE;
    VkPhysicalDevice bestAmdAny = VK_NULL_HANDLE;


    for (auto d : devs) {
        VkPhysicalDeviceProperties props{};
        pfnGetProps(d, &props);
        if (props.vendorID == 0x1002) {
            if (!bestAmdAny) bestAmdAny = d;
            if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU && !bestAmdDiscrete) bestAmdDiscrete = d;
        }
    }
    g_probePhysDev = bestAmdDiscrete ? bestAmdDiscrete : bestAmdAny;
    if (!g_probePhysDev) return false;
    auto props2 = loadInstanceProc<PFN_vkGetPhysicalDeviceProperties2>(g_probeInstance, "vkGetPhysicalDeviceProperties2");
    if (!props2) return false;
    g_adapter.read(g_probePhysDev, props2);
    g_amdDeviceId = g_adapter.props.deviceID;
    g_timestampPeriodNs = g_adapter.props.limits.timestampPeriod;

    g_vkGetPhysDevMemProps2 = loadInstanceProc<PFN_vkGetPhysicalDeviceMemoryProperties2>(
        g_probeInstance, "vkGetPhysicalDeviceMemoryProperties2");
    g_vkGetPhysDevMemProps = loadInstanceProc<PFN_vkGetPhysicalDeviceMemoryProperties>(
        g_probeInstance, "vkGetPhysicalDeviceMemoryProperties");
    return g_probePhysDev != VK_NULL_HANDLE;
}

uint32_t findDeviceLocalMemoryType(uint32_t typeBits) {
    if (!ensureProbeInstance() || !g_vkGetPhysDevMemProps) return UINT32_MAX;
    VkPhysicalDeviceMemoryProperties memProps{};
    g_vkGetPhysDevMemProps(g_probePhysDev, &memProps);
    for (uint32_t i = 0; i < memProps.memoryTypeCount; ++i) {
        if ((typeBits & (1u << i)) && (memProps.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {
            return i;
        }
    }
    for (uint32_t i = 0; i < memProps.memoryTypeCount; ++i) {
        if (typeBits & (1u << i)) return i;
    }
    return UINT32_MAX;
}

bool createDeviceImage(VkDevice dev, uint32_t w, uint32_t h, VkFormat fmt, VkImageUsageFlags usage,
                       VkImageAspectFlags aspect, VkImage* outImg, VkDeviceMemory* outMem, VkImageView* outView) {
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

    if (g_vk.CreateImage(dev, &ici, nullptr, outImg) != VK_SUCCESS) return false;

    VkMemoryRequirements req{};
    g_vk.GetImageMemoryRequirements(dev, *outImg, &req);
    uint32_t memType = findDeviceLocalMemoryType(req.memoryTypeBits);
    if (memType == UINT32_MAX) return false;

    VkMemoryAllocateInfo mai{};
    mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = memType;
    if (g_vk.AllocateMemory(dev, &mai, nullptr, outMem) != VK_SUCCESS) return false;
    if (g_vk.BindImageMemory(dev, *outImg, *outMem, 0) != VK_SUCCESS) return false;

    VkImageViewCreateInfo ivci{};
    ivci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    ivci.image = *outImg;
    ivci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    ivci.format = fmt;
    ivci.subresourceRange = { aspect, 0, 1, 0, 1 };
    if (g_vk.CreateImageView(dev, &ivci, nullptr, outView) != VK_SUCCESS) return false;
    return true;
}

void destroySingleImage(VkDevice dev, VkImage& img, VkDeviceMemory& mem, VkImageView& view) {
    if (view) { g_vk.DestroyImageView(dev, view, nullptr); view = VK_NULL_HANDLE; }
    if (img)  { g_vk.DestroyImage(dev, img, nullptr); img = VK_NULL_HANDLE; }
    if (mem)  { g_vk.FreeMemory(dev, mem, nullptr); mem = VK_NULL_HANDLE; }
}

// Thread-safe VkQueue submit callbacks passed to AMD FFX FG Swapchain via VkQueueInfoFFXAPI::submitFunc.
// Serialize ALL CPU-side vkQueueSubmit/vkQueueSubmit2KHR calls on this VkDevice through ONE mutex!
// AMD driver amdvlk64.dll 26.12.1 shares a single non-thread-safe VirtualStackAllocator across queues
// on the same VkDevice; serializing the ~5us CPU submission call eliminates amdvlk64.dll+0x1a951e
// races while preserving 100% GPU Async Compute parallelism.
std::mutex& mutexForQueue(VkQueue /*q*/) {
    return g_gfxQueueMutex;
}

VkResult ffxGameQueueSubmit(uint32_t submitCount, const VkSubmitInfo* pSubmits, VkFence fence) {
    if (!g_vk.QueueSubmit || g_fgBoundGameQueue == VK_NULL_HANDLE) return VK_ERROR_DEVICE_LOST;
    std::lock_guard<std::mutex> qlock(mutexForQueue(g_fgBoundGameQueue));
    return g_vk.QueueSubmit(g_fgBoundGameQueue, submitCount, pSubmits, fence);
}

VkResult ffxComputeQueueSubmit(uint32_t submitCount, const VkSubmitInfo* pSubmits, VkFence fence) {
    if (!g_vk.QueueSubmit || g_fgBoundComputeQueue == VK_NULL_HANDLE) return VK_ERROR_DEVICE_LOST;
    std::lock_guard<std::mutex> qlock(mutexForQueue(g_fgBoundComputeQueue));
    return g_vk.QueueSubmit(g_fgBoundComputeQueue, submitCount, pSubmits, fence);
}

VkResult ffxPresentQueueSubmit(uint32_t submitCount, const VkSubmitInfo* pSubmits, VkFence fence) {
    if (!g_vk.QueueSubmit || g_fgBoundPresentQueue == VK_NULL_HANDLE) return VK_ERROR_DEVICE_LOST;
    std::lock_guard<std::mutex> qlock(mutexForQueue(g_fgBoundPresentQueue));
    return g_vk.QueueSubmit(g_fgBoundPresentQueue, submitCount, pSubmits, fence);
}

void safeDeviceWaitIdle(VkDevice dev) {
    if (!dev || !g_vk.DeviceWaitIdle) return;
    std::scoped_lock qlocks(g_gfxQueueMutex, g_computeQueueMutex, g_presentQueueMutex);
    g_vk.DeviceWaitIdle(dev);
}

// Must be called with g_mutex held BEFORE destroying FG-referenced VkImages or g_fgContext!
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

void destroyFsr4VkResources() {
    if (!g_fsrDevice || !g_vk.loaded) return;
    // Drain AMD FFX FG Presenter/Async Compute threads BEFORE destroying fgHudlessImage / fgMvImage / fgDepthImage!
    drainFgPresentsLocked();
    safeDeviceWaitIdle(g_fsrDevice);

    if (g_res.cachedDepthView) { g_vk.DestroyImageView(g_fsrDevice, g_res.cachedDepthView, nullptr); g_res.cachedDepthView = VK_NULL_HANDLE; }
    g_res.cachedDepthImage = VK_NULL_HANDLE;
    if (g_res.cachedNoHandDepthView) { g_vk.DestroyImageView(g_fsrDevice, g_res.cachedNoHandDepthView, nullptr); g_res.cachedNoHandDepthView = VK_NULL_HANDLE; }
    g_res.cachedNoHandDepthImage = VK_NULL_HANDLE;

    destroySingleImage(g_fsrDevice, g_res.mvImage, g_res.mvMem, g_res.mvView);
    destroySingleImage(g_fsrDevice, g_res.outImage, g_res.outMem, g_res.outView);
    destroySingleImage(g_fsrDevice, g_res.fgMvImage, g_res.fgMvMem, g_res.fgMvView);
    destroySingleImage(g_fsrDevice, g_res.fgDepthImage, g_res.fgDepthMem, g_res.fgDepthView);
    for (uint32_t i = 0; i < Fsr4VkResources::kHudlessRing; ++i) {
        destroySingleImage(g_fsrDevice, g_res.fgHudlessImage[i], g_res.fgHudlessMem[i], g_res.fgHudlessView[i]);
    }

    if (g_res.mvPipeline) { g_vk.DestroyPipeline(g_fsrDevice, g_res.mvPipeline, nullptr); g_res.mvPipeline = VK_NULL_HANDLE; }
    if (g_res.pipeLayout) { g_vk.DestroyPipelineLayout(g_fsrDevice, g_res.pipeLayout, nullptr); g_res.pipeLayout = VK_NULL_HANDLE; }
    if (g_res.descPool) { g_vk.DestroyDescriptorPool(g_fsrDevice, g_res.descPool, nullptr); g_res.descPool = VK_NULL_HANDLE; g_res.descSet = VK_NULL_HANDLE; }
    if (g_res.descSetLayout) { g_vk.DestroyDescriptorSetLayout(g_fsrDevice, g_res.descSetLayout, nullptr); g_res.descSetLayout = VK_NULL_HANDLE; }
    if (g_res.nearestSampler) { g_vk.DestroySampler(g_fsrDevice, g_res.nearestSampler, nullptr); g_res.nearestSampler = VK_NULL_HANDLE; }
    if (g_res.tsPool) { g_vk.DestroyQueryPool(g_fsrDevice, g_res.tsPool, nullptr); g_res.tsPool = VK_NULL_HANDLE; }

    g_res.renderW = g_res.renderH = g_res.upscaleW = g_res.upscaleH = g_res.hudlessW = g_res.hudlessH = 0;
    g_res.fgHudlessFmt = VK_FORMAT_UNDEFINED;
    g_res.tsCursor = 0;
    std::memset(g_res.tsHasData, 0, sizeof(g_res.tsHasData));
    g_res.lastGpuMs = 0.0f;
}

bool ensureFsr4VkResources(uint32_t renderW, uint32_t renderH, uint32_t upscaleW, uint32_t upscaleH, uint32_t hudlessW, uint32_t hudlessH) {
    if (!g_fsrDevice || !g_vk.loaded) return false;
    VkFormat hudlessFmt = (g_fgBackBufferVkFmt == VK_FORMAT_B8G8R8A8_UNORM || g_fgBackBufferVkFmt == VK_FORMAT_R8G8B8A8_UNORM)
        ? g_fgBackBufferVkFmt : VK_FORMAT_R8G8B8A8_UNORM;
    if (g_res.mvImage && g_res.outImage && g_res.fgHudlessImage[0] &&
        g_res.renderW == renderW && g_res.renderH == renderH &&
        g_res.upscaleW == upscaleW && g_res.upscaleH == upscaleH &&
        g_res.hudlessW == hudlessW && g_res.hudlessH == hudlessH &&
        g_res.fgHudlessFmt == hudlessFmt) {
        return true;
    }

    destroyFsr4VkResources();

    // 1. Offscreen orientation images for FSR 4.1.2 Upscaling
    if (!createDeviceImage(g_fsrDevice, renderW, renderH, VK_FORMAT_R16G16_SFLOAT,
                           VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                           VK_IMAGE_ASPECT_COLOR_BIT, &g_res.mvImage, &g_res.mvMem, &g_res.mvView)) {
        destroyFsr4VkResources();
        return false;
    }
    if (!createDeviceImage(g_fsrDevice, upscaleW, upscaleH, VK_FORMAT_R8G8B8A8_UNORM,
                           VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                           VK_IMAGE_ASPECT_COLOR_BIT, &g_res.outImage, &g_res.outMem, &g_res.outView)) {
        destroyFsr4VkResources();
        return false;
    }

    // 2. Right-side-up swapchain-orientation images for FSR 4.0.2 Frame Generation
    if (!createDeviceImage(g_fsrDevice, renderW, renderH, VK_FORMAT_R16G16_SFLOAT,
                           VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                           VK_IMAGE_ASPECT_COLOR_BIT, &g_res.fgMvImage, &g_res.fgMvMem, &g_res.fgMvView)) {
        destroyFsr4VkResources();
        return false;
    }
    if (!createDeviceImage(g_fsrDevice, renderW, renderH, VK_FORMAT_R32_SFLOAT,
                           VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                           VK_IMAGE_ASPECT_COLOR_BIT, &g_res.fgDepthImage, &g_res.fgDepthMem, &g_res.fgDepthView)) {
        destroyFsr4VkResources();
        return false;
    }
    // Match HUDLessColor VkFormat and dimensions 1:1 with the swapchain backbuffer + triple-buffer for race-free Async Compute FG!
    for (uint32_t i = 0; i < Fsr4VkResources::kHudlessRing; ++i) {
        if (!createDeviceImage(g_fsrDevice, hudlessW, hudlessH, hudlessFmt,
                               VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                               VK_IMAGE_ASPECT_COLOR_BIT, &g_res.fgHudlessImage[i], &g_res.fgHudlessMem[i], &g_res.fgHudlessView[i])) {
            destroyFsr4VkResources();
            return false;
        }
    }
    g_res.fgHudlessFmt = hudlessFmt;

    // 3. Nearest sampler for depth sampling
    VkSamplerCreateInfo sci{};
    sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sci.magFilter = VK_FILTER_NEAREST;
    sci.minFilter = VK_FILTER_NEAREST;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    auto allocationFailed = [&]() {
        destroyFsr4VkResources();
        return false;
    };
    if (g_vk.CreateSampler(g_fsrDevice, &sci, nullptr, &g_res.nearestSampler) != VK_SUCCESS) return allocationFailed();

    // 4. Independent timestamp pairs for queued frames
    if (g_timestampBits && g_vk.CreateQueryPool && g_vk.GetQueryPoolResults && g_vk.ResetQueryPool && g_vk.CmdWriteTimestamp) {
        VkQueryPoolCreateInfo qpci{};
        qpci.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
        qpci.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qpci.queryCount = 2 * g_res.timerSlots;
        if (g_vk.CreateQueryPool(g_fsrDevice, &qpci, nullptr, &g_res.tsPool) != VK_SUCCESS) g_res.tsPool = VK_NULL_HANDLE;
    }

    // 5. Build 5-binding Motion Vector + FG Depth + Pre-Hand Depth compute pipeline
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
        if (g_vk.CreateDescriptorSetLayout(g_fsrDevice, &dslci, nullptr, &g_res.descSetLayout) == VK_SUCCESS) {
            VkPushConstantRange pcr{};
            pcr.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
            pcr.offset = 0;
            pcr.size = sizeof(MvPushConstants);

            VkPipelineLayoutCreateInfo plci{};
            plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
            plci.setLayoutCount = 1;
            plci.pSetLayouts = &g_res.descSetLayout;
            plci.pushConstantRangeCount = 1;
            plci.pPushConstantRanges = &pcr;
            if (g_vk.CreatePipelineLayout(g_fsrDevice, &plci, nullptr, &g_res.pipeLayout) != VK_SUCCESS) return allocationFailed();

            VkShaderModuleCreateInfo smci{};
            smci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
            smci.codeSize = g_mvSpirv.size() * sizeof(uint32_t);
            smci.pCode = g_mvSpirv.data();
            VkShaderModule mod = VK_NULL_HANDLE;
            if (g_vk.CreateShaderModule(g_fsrDevice, &smci, nullptr, &mod) == VK_SUCCESS) {
                VkComputePipelineCreateInfo cpci{};
                cpci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
                cpci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
                cpci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
                cpci.stage.module = mod;
                cpci.stage.pName = "main";
                cpci.layout = g_res.pipeLayout;
                VkResult pipelineRc = g_vk.CreateComputePipelines(g_fsrDevice, VK_NULL_HANDLE, 1, &cpci, nullptr, &g_res.mvPipeline);
                g_vk.DestroyShaderModule(g_fsrDevice, mod, nullptr);
                if (pipelineRc != VK_SUCCESS) return allocationFailed();
            }

            VkDescriptorPoolSize poolSizes[2]{};
            poolSizes[0] = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 };
            poolSizes[1] = { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 3 };
            VkDescriptorPoolCreateInfo dpci{};
            dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
            dpci.maxSets = 1;
            dpci.poolSizeCount = 2;
            dpci.pPoolSizes = poolSizes;
            if (g_vk.CreateDescriptorPool(g_fsrDevice, &dpci, nullptr, &g_res.descPool) == VK_SUCCESS) {
                VkDescriptorSetAllocateInfo dsai{};
                dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
                dsai.descriptorPool = g_res.descPool;
                dsai.descriptorSetCount = 1;
                dsai.pSetLayouts = &g_res.descSetLayout;
                if (g_vk.AllocateDescriptorSets(g_fsrDevice, &dsai, &g_res.descSet) != VK_SUCCESS) return allocationFailed();
            }
        }
    }

    if (!g_res.mvPipeline || !g_res.descSet) return allocationFailed();
    g_res.renderW = renderW;
    g_res.renderH = renderH;
    g_res.upscaleW = upscaleW;
    g_res.upscaleH = upscaleH;
    g_res.hudlessW = hudlessW;
    g_res.hudlessH = hudlessH;
    return true;
}

bool updateMvDescriptors(VkImage worldDepthImage, VkImage noHandDepthImage) {
    if (!g_res.descSet || !worldDepthImage) return false;
    VkImage effectiveNoHand = noHandDepthImage ? noHandDepthImage : worldDepthImage;
    bool changed = false;
    if (g_res.cachedDepthImage != worldDepthImage) {
        if (g_res.cachedDepthView) {
            g_vk.DestroyImageView(g_fsrDevice, g_res.cachedDepthView, nullptr);
            g_res.cachedDepthView = VK_NULL_HANDLE;
            g_res.cachedDepthImage = VK_NULL_HANDLE;
        }
        VkImageViewCreateInfo ivci{};
        ivci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        ivci.image = worldDepthImage;
        ivci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        ivci.format = VK_FORMAT_D32_SFLOAT;
        ivci.subresourceRange = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1 };
        if (g_vk.CreateImageView(g_fsrDevice, &ivci, nullptr, &g_res.cachedDepthView) != VK_SUCCESS) return false;
        g_res.cachedDepthImage = worldDepthImage;
        changed = true;
    }
    if (g_res.cachedNoHandDepthImage != effectiveNoHand) {
        if (g_res.cachedNoHandDepthView) {
            g_vk.DestroyImageView(g_fsrDevice, g_res.cachedNoHandDepthView, nullptr);
            g_res.cachedNoHandDepthView = VK_NULL_HANDLE;
        }
        if (effectiveNoHand != worldDepthImage) {
            VkImageViewCreateInfo ivci{};
            ivci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            ivci.image = effectiveNoHand;
            ivci.viewType = VK_IMAGE_VIEW_TYPE_2D;
            ivci.format = VK_FORMAT_D32_SFLOAT;
            ivci.subresourceRange = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1 };
            if (g_vk.CreateImageView(g_fsrDevice, &ivci, nullptr, &g_res.cachedNoHandDepthView) != VK_SUCCESS) {
                effectiveNoHand = worldDepthImage;
            }
        }
        g_res.cachedNoHandDepthImage = effectiveNoHand;
        changed = true;
    }

    if (changed) {
        VkImageView noHandView = (g_res.cachedNoHandDepthImage != worldDepthImage && g_res.cachedNoHandDepthView)
            ? g_res.cachedNoHandDepthView : g_res.cachedDepthView;
        VkDescriptorImageInfo depthInfo   = { g_res.nearestSampler, g_res.cachedDepthView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        VkDescriptorImageInfo mvInfo      = { VK_NULL_HANDLE, g_res.mvView, VK_IMAGE_LAYOUT_GENERAL };
        VkDescriptorImageInfo fgMvInfo    = { VK_NULL_HANDLE, g_res.fgMvView, VK_IMAGE_LAYOUT_GENERAL };
        VkDescriptorImageInfo fgDepInfo   = { VK_NULL_HANDLE, g_res.fgDepthView, VK_IMAGE_LAYOUT_GENERAL };
        VkDescriptorImageInfo noHandInfo  = { g_res.nearestSampler, noHandView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };

        VkWriteDescriptorSet writes[5]{};
        writes[0] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, g_res.descSet, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &depthInfo, nullptr, nullptr };
        writes[1] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, g_res.descSet, 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &mvInfo, nullptr, nullptr };
        writes[2] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, g_res.descSet, 2, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &fgMvInfo, nullptr, nullptr };
        writes[3] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, g_res.descSet, 3, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &fgDepInfo, nullptr, nullptr };
        writes[4] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, g_res.descSet, 4, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &noHandInfo, nullptr, nullptr };

        g_vk.UpdateDescriptorSets(g_fsrDevice, 5, writes, 0, nullptr);
    }
    return true;
}

VkImageMemoryBarrier makeBarrier(VkImage img, VkImageAspectFlags aspect,
                                 VkAccessFlags srcAccess, VkAccessFlags dstAccess,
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
    b.subresourceRange = { aspect, 0, 1, 0, 1 };
    return b;
}

FfxApiResource makeVkFfxResource(VkImage img, VkFormat fmt, uint32_t w, uint32_t h, uint32_t usage, uint32_t state) {
    VkImageCreateInfo ci{};
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = fmt;
    ci.extent = { w, h, 1 };
    ci.mipLevels = 1;
    ci.arrayLayers = 1;
    ci.usage = (usage & FFX_API_RESOURCE_USAGE_UAV) ? VK_IMAGE_USAGE_STORAGE_BIT : VK_IMAGE_USAGE_SAMPLED_BIT;
    FfxApiResourceDescription desc = ffxApiGetImageResourceDescriptionVK(img, ci, usage);
    return ffxApiGetResourceVK(reinterpret_cast<void*>(img), desc, state);
}

void ffxDebugCallback(uint32_t type, const wchar_t* message) {
    if (!message) return;
    const char* tag = (type == FFX_API_MESSAGE_TYPE_ERROR) ? "ERROR" : "WARN";
    std::fprintf(stderr, "[RDNA4Boost][FFX-%s] %ls\n", tag, message);
}

// Callback invoked by AMD's Frame Generation Swapchain during present to generate interpolated frame
ffxReturnCode_t fgDispatchCallback(ffxDispatchDescFrameGeneration* params, void* pUserCtx) {
    if (!params || !pUserCtx || !g_ffxDispatch) return FFX_API_RETURN_ERROR_PARAMETER;
    ffxContext* ctxPtr = reinterpret_cast<ffxContext*>(pUserCtx);
    if (!ctxPtr || !(*ctxPtr)) return FFX_API_RETURN_ERROR_PARAMETER;
    params->backbufferTransferFunction = FFX_API_BACKBUFFER_TRANSFER_FUNCTION_SRGB;
    params->minMaxLuminance[0] = 0.0f;
    params->minMaxLuminance[1] = 1.0f;
    params->reset = g_fgResetThisFrame.exchange(false);
    return g_ffxDispatch(ctxPtr, &params->header);
}

void safeCopyStr(char* dst, size_t dstSize, const char* src) {
    if (!dst || dstSize == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    std::strncpy(dst, src, dstSize - 1);
    dst[dstSize - 1] = '\0';
}

bool queryFfxVersionsForEffect(uint64_t createDescType, VkPhysicalDevice physDev, VkDevice dev, std::string& outVer) {
    if (!g_ffxQuery || !physDev || !dev) return false;
    VkDeviceContext devCtx{ dev, physDev, g_vkGetDeviceProcAddr };
    uint64_t count = 0;
    ffxQueryDescGetVersions qCount{};
    qCount.header.type = FFX_API_QUERY_DESC_TYPE_GET_VERSIONS;
    qCount.createDescType = createDescType;
    qCount.device = &devCtx;
    qCount.outputCount = &count;
    if (g_ffxQuery(nullptr, &qCount.header) != FFX_API_RETURN_OK || count == 0) return false;

    std::vector<uint64_t> ids(count);
    std::vector<const char*> names(count);
    ffxQueryDescGetVersions qList = qCount;
    qList.versionIds = ids.data();
    qList.versionNames = names.data();
    if (g_ffxQuery(nullptr, &qList.header) != FFX_API_RETURN_OK || count == 0) return false;

    std::string combined;
    if (createDescType == FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE) {
        g_upscaleProviders.clear();
    }
    for (uint64_t i = 0; i < count; ++i) {
        if (names[i]) {
            if (!combined.empty()) combined += ", ";
            combined += names[i];
            if (createDescType == FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE) {
                g_upscaleProviders.push_back({ ids[i], std::string(names[i]) });
            }
        }
    }
    outVer = combined.empty() ? "Unknown" : combined;
    return true;
}

bool ensureFgContext(uint32_t displayW, uint32_t displayH, uint32_t maxRenderW, uint32_t maxRenderH, VkFormat backBufFmt) {
    if (!g_ffxCreateContext || !g_fsrPhysDev || !g_fsrDevice) return false;
    if (g_fgContext && g_fgDisplayW == displayW && g_fgDisplayH == displayH &&
        g_fgMaxRenderW >= maxRenderW && g_fgMaxRenderH >= maxRenderH && g_fgBackBufferVkFmt == backBufFmt) {
        return true;
    }

    drainFgPresentsLocked();
    safeDeviceWaitIdle(g_fsrDevice);
    if (g_fgContext) {
        g_ffxDestroyContext(&g_fgContext, nullptr);
        g_fgContext = nullptr;
    }

    ffxCreateBackendVKDesc vkBackend{};
    vkBackend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK;
    vkBackend.deviceContext.vkDevice = g_fsrDevice;
    vkBackend.deviceContext.vkPhysicalDevice = g_fsrPhysDev;
    vkBackend.deviceContext.vkDeviceProcAddr = g_vkGetDeviceProcAddr;

    ffxCreateContextDescFrameGenerationVersion verDesc{};
    verDesc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION_VERSION;
    verDesc.version = FFX_FRAMEGENERATION_VERSION;
    vkBackend.header.pNext = &verDesc.header;

    ffxCreateContextDescFrameGenerationHudless hudlessDesc{};
    hudlessDesc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION_HUDLESS;
    uint32_t ffxBackFmt = ffxApiGetSurfaceFormatVK(backBufFmt);
    if (ffxBackFmt == FFX_API_SURFACE_FORMAT_UNKNOWN) {
        ffxBackFmt = FFX_API_SURFACE_FORMAT_B8G8R8A8_UNORM;
    }
    hudlessDesc.hudlessBackBufferFormat = ffxBackFmt;
    verDesc.header.pNext = &hudlessDesc.header;

    ffxCreateContextDescFrameGeneration fgDesc{};
    fgDesc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION;
    fgDesc.header.pNext = &vkBackend.header;
    fgDesc.flags = FFX_FRAMEGENERATION_ENABLE_DEPTH_INVERTED | FFX_FRAMEGENERATION_ENABLE_ASYNC_WORKLOAD_SUPPORT;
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
    g_fgBackBufferVkFmt = backBufFmt;

    if (g_ffxQuery) {
        ffxQueryGetProviderVersion qProv{};
        qProv.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
        if (g_ffxQuery(&g_fgContext, &qProv.header) == FFX_API_RETURN_OK && qProv.versionName) {
            g_activeFgVersion = qProv.versionName;
        }
    }
    if (g_fgSwapchainContext && g_ffxConfigure) {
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
    return true;
}

uint32_t beginGpuTimer(VkCommandBuffer cmd) {
    // RenderPearl enables hostQueryReset. Reset on the host only after
    // consuming both results, so an unsubmitted reset cannot expose stale data.
    uint32_t timer = g_res.tsCursor;
    bool measure = g_res.tsPool != VK_NULL_HANDLE;
    if (measure) {
        g_res.tsCursor = (timer + 1) % g_res.timerSlots;
        if (g_res.tsHasData[timer]) {
            uint64_t ticks[2]{};
            measure = g_vk.GetQueryPoolResults(g_fsrDevice, g_res.tsPool, timer * 2, 2,
                sizeof(ticks), ticks, sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS;
            if (measure) rdna4::recordTime(g_res.lastGpuMs, ticks, g_timestampBits, g_timestampPeriodNs);
        }
        if (measure) {
            g_vk.ResetQueryPool(g_fsrDevice, g_res.tsPool, timer * 2, 2);
            g_vk.CmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, g_res.tsPool, timer * 2);
        }
    }
    return measure ? timer : UINT32_MAX;
}

} // anonymous namespace

extern "C" {

// Use RenderPearl's exact device for memory type indices, GPU timings and
// telemetry. Physical device handles are local to their creating instance.
RDNA4_API int32_t rdna4_bind_render_gpu(uint64_t instance, uint64_t physical, uint32_t graphicsFamily) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!instance || !physical || !ensureVulkanLoader()) return -1;
    auto inst = reinterpret_cast<VkInstance>(instance);
    auto gpu = reinterpret_cast<VkPhysicalDevice>(physical);
    auto props = loadInstanceProc<PFN_vkGetPhysicalDeviceProperties2>(inst, "vkGetPhysicalDeviceProperties2");
    auto queues = loadInstanceProc<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(inst, "vkGetPhysicalDeviceQueueFamilyProperties");
    auto memory = loadInstanceProc<PFN_vkGetPhysicalDeviceMemoryProperties>(inst, "vkGetPhysicalDeviceMemoryProperties");
    if (!props || !queues || !memory) return -2;
    uint32_t count = 0;
    queues(gpu, &count, nullptr);
    if (graphicsFamily >= count) return -3;
    std::vector<VkQueueFamilyProperties> families(count);
    queues(gpu, &count, families.data());
    if (graphicsFamily >= count || !(families[graphicsFamily].queueFlags & VK_QUEUE_GRAPHICS_BIT)) return -3;
    if (g_probePhysDev != gpu || g_probeInstance != inst) {
        if (g_dxgiAdapter3) { g_dxgiAdapter3->Release(); g_dxgiAdapter3 = nullptr; }
        if (g_adlCtx && g_adl2Destroy) { g_adl2Destroy(g_adlCtx); g_adlCtx = nullptr; }
        g_adlTriedInit = false;
        g_adlAdapterIdx = -1;
    }
    g_probeInstance = inst;
    g_probePhysDev = gpu;
    g_vkGetPhysDevMemProps = memory;
    g_vkGetPhysDevMemProps2 = loadInstanceProc<PFN_vkGetPhysicalDeviceMemoryProperties2>(inst, "vkGetPhysicalDeviceMemoryProperties2");
    g_adapter.read(gpu, props);
    g_amdDeviceId = g_adapter.props.vendorID == 0x1002 ? g_adapter.props.deviceID : 0;
    g_timestampPeriodNs = g_adapter.props.limits.timestampPeriod;
    g_timestampBits = families[graphicsFamily].timestampValidBits;
    return g_amdDeviceId ? 0 : -4;
}

RDNA4_API int32_t rdna4_probe_amd_gpu(Rdna4GpuInfo* outInfo) {
    if (!outInfo) return -1;
    std::lock_guard<std::mutex> lock(g_mutex);
    std::memset(outInfo, 0, sizeof(Rdna4GpuInfo));

    if (!ensureProbeInstance()) return -2;

    auto pfnEnumExt = loadInstanceProc<PFN_vkEnumerateDeviceExtensionProperties>(
        g_probeInstance, "vkEnumerateDeviceExtensionProperties");
    auto pfnGetProps2 = loadInstanceProc<PFN_vkGetPhysicalDeviceProperties2>(
        g_probeInstance, "vkGetPhysicalDeviceProperties2");
    if (!pfnEnumExt || !pfnGetProps2) return -3;

    uint32_t extCount = 0;
    pfnEnumExt(g_probePhysDev, nullptr, &extCount, nullptr);
    std::vector<VkExtensionProperties> exts(extCount);
    if (extCount > 0) pfnEnumExt(g_probePhysDev, nullptr, &extCount, exts.data());

    bool hasCoreProps1 = false;
    bool hasCoreProps2 = false;
    for (const auto& e : exts) {
        if (std::strcmp(e.extensionName, VK_AMD_ANTI_LAG_EXTENSION_NAME) == 0) outInfo->hasAntiLag2 = 1;
        else if (std::strcmp(e.extensionName, VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME) == 0) outInfo->hasCooperativeMatrix = 1;
        else if (std::strcmp(e.extensionName, VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME) == 0 ||
                 std::strcmp(e.extensionName, VK_AMD_GPU_SHADER_HALF_FLOAT_EXTENSION_NAME) == 0) outInfo->hasFloat16 = 1;
        else if (std::strcmp(e.extensionName, VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME) == 0) outInfo->hasExternalMemoryWin32 = 1;
        else if (std::strcmp(e.extensionName, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME) == 0) {
            outInfo->hasMemoryBudget = 1;
            g_probeHasMemBudget = true;
        }
        else if (std::strcmp(e.extensionName, VK_AMD_SHADER_CORE_PROPERTIES_EXTENSION_NAME) == 0) hasCoreProps1 = true;
        else if (std::strcmp(e.extensionName, VK_AMD_SHADER_CORE_PROPERTIES_2_EXTENSION_NAME) == 0) hasCoreProps2 = true;
    }

    auto getFeatures = loadInstanceProc<PFN_vkGetPhysicalDeviceFeatures2>(g_probeInstance, "vkGetPhysicalDeviceFeatures2");
    if (!getFeatures) return -3;
    rdna4::Features features;
    features.query(g_probePhysDev, getFeatures, outInfo->hasAntiLag2, outInfo->hasCooperativeMatrix);
    outInfo->hasAntiLag2 = features.lag.antiLag;
    outInfo->hasCooperativeMatrix = features.matrix.cooperativeMatrix;
    outInfo->hasFloat16 = features.v12.shaderFloat16;
    const bool hasPci = std::any_of(exts.begin(), exts.end(), [](const auto& e) {
        return std::strcmp(e.extensionName, VK_EXT_PCI_BUS_INFO_EXTENSION_NAME) == 0;
    });
    g_adapter.read(g_probePhysDev, pfnGetProps2, hasPci);
    VkPhysicalDeviceProperties2 props2{};
    props2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    VkPhysicalDeviceDriverProperties driverProps{};
    driverProps.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;
    VkPhysicalDeviceShaderCorePropertiesAMD coreProps1{};
    coreProps1.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_CORE_PROPERTIES_AMD;
    VkPhysicalDeviceShaderCoreProperties2AMD coreProps2{};
    coreProps2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_CORE_PROPERTIES_2_AMD;

    void** pNextTail = &props2.pNext;
    *pNextTail = &driverProps; pNextTail = &driverProps.pNext;
    if (hasCoreProps1) { *pNextTail = &coreProps1; pNextTail = &coreProps1.pNext; }
    if (hasCoreProps2) { *pNextTail = &coreProps2; pNextTail = &coreProps2.pNext; }

    pfnGetProps2(g_probePhysDev, &props2);

    const auto& base = props2.properties;
    outInfo->vendorId = base.vendorID;
    outInfo->deviceId = base.deviceID;
    outInfo->apiVersion = base.apiVersion;
    outInfo->driverVersion = base.driverVersion;
    outInfo->foundAmdDiscrete = (base.vendorID == 0x1002 && base.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) ? 1 : 0;

    safeCopyStr(outInfo->deviceName, sizeof(outInfo->deviceName), base.deviceName);
    safeCopyStr(outInfo->driverInfo, sizeof(outInfo->driverInfo), driverProps.driverInfo);

    if (hasCoreProps1) {
        outInfo->shaderEngineCount = coreProps1.shaderEngineCount;
        outInfo->simdsPerComputeUnit = coreProps1.simdPerComputeUnit;
        outInfo->wavefrontSize = coreProps1.wavefrontSize;
        outInfo->vgprsPerSimd = coreProps1.vgprsPerSimd;
        outInfo->computeUnitCount = coreProps1.shaderEngineCount *
                                    coreProps1.shaderArraysPerEngineCount *
                                    coreProps1.computeUnitsPerShaderArray;
    }
    if (hasCoreProps2 && coreProps2.activeComputeUnitCount > 0) {
        outInfo->computeUnitCount = coreProps2.activeComputeUnitCount;
    }

    if (g_vkGetPhysDevMemProps2) {
        VkPhysicalDeviceMemoryProperties2 memProps2{};
        memProps2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2;
        g_vkGetPhysDevMemProps2(g_probePhysDev, &memProps2);
        uint64_t totalDevLocal = 0;
        for (uint32_t i = 0; i < memProps2.memoryProperties.memoryHeapCount; ++i) {
            if (memProps2.memoryProperties.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) {
                totalDevLocal += memProps2.memoryProperties.memoryHeaps[i].size;
            }
        }
        outInfo->vramTotalMiB = totalDevLocal / (1024ULL * 1024ULL);
    }

    uint64_t dxUsed = 0, dxBud = 0;
    if (queryDxgiVramMiB(&dxUsed, &dxBud)) {
        outInfo->vramUsedMiB = dxUsed;
        outInfo->vramBudgetMiB = dxBud;
    } else {
        outInfo->vramBudgetMiB = outInfo->vramTotalMiB;
    }

    safeCopyStr(outInfo->fsr4ProviderVersion, sizeof(outInfo->fsr4ProviderVersion), g_activeFsrVersion.c_str());
    return 0;
}

RDNA4_API int32_t rdna4_query_vram_mib(uint64_t* outUsedMiB, uint64_t* outBudgetMiB) {
    if (!outUsedMiB || !outBudgetMiB) return -1;
    std::lock_guard<std::mutex> lock(g_mutex);
    return queryDxgiVramMiB(outUsedMiB, outBudgetMiB) ? 0 : -2;
}

RDNA4_API int32_t rdna4_query_gpu_telemetry(int32_t* outPowerWatts, int32_t* outGpuUsagePct,
                                            int32_t* outEdgeTempC, int32_t* outGfxClockMhz) {
    std::lock_guard<std::mutex> lock(g_mutex);
    return queryAdl2Telemetry(outPowerWatts, outGpuUsagePct, outEdgeTempC, outGfxClockMhz) ? 0 : -1;
}

RDNA4_API int32_t rdna4_boost_render_thread(void) {
    int32_t result = 0;
    if (!g_avrtDll) g_avrtDll = LoadLibraryW(L"avrt.dll");
    if (g_avrtDll) {
        using PfnAvSetMm = HANDLE(WINAPI*)(LPCWSTR, LPDWORD);
        auto pfn = reinterpret_cast<PfnAvSetMm>(GetProcAddress(g_avrtDll, "AvSetMmThreadCharacteristicsW"));
        if (pfn) {
            DWORD taskIndex = 0;
            if (pfn(L"Games", &taskIndex) != nullptr) result |= 1;
        }
    }
    if (!g_timerBoosted) {
        if (!g_winmmDll) g_winmmDll = LoadLibraryW(L"winmm.dll");
        if (g_winmmDll) {
            using PfnTimeBegin = UINT(WINAPI*)(UINT);
            auto pfn = reinterpret_cast<PfnTimeBegin>(GetProcAddress(g_winmmDll, "timeBeginPeriod"));
            if (pfn && pfn(1) == 0) {
                g_timerBoosted = true;
                result |= 2;
            }
        }
    }
    return result;
}

RDNA4_API int32_t rdna4_antilag_attach(uint64_t vkDeviceHandle) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!vkDeviceHandle || !ensureVulkanLoader()) return -1;

    VkDevice dev = reinterpret_cast<VkDevice>(static_cast<uintptr_t>(vkDeviceHandle));
    auto pfn = reinterpret_cast<PFN_vkAntiLagUpdateAMD>(g_vkGetDeviceProcAddr(dev, "vkAntiLagUpdateAMD"));
    if (!pfn) {
        g_antiLagDevice = VK_NULL_HANDLE;
        g_vkAntiLagUpdateAMD = nullptr;
        return -2;
    }
    g_antiLagDevice = dev;
    g_vkAntiLagUpdateAMD = pfn;
    return 0;
}

RDNA4_API void rdna4_antilag_detach(void) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_antiLagDevice = VK_NULL_HANDLE;
    g_vkAntiLagUpdateAMD = nullptr;
}

RDNA4_API int32_t rdna4_antilag_update(uint32_t enabled, uint32_t stageIsPresent, uint64_t frameIndex, uint32_t maxFps) {
    if (!g_antiLagDevice || !g_vkAntiLagUpdateAMD) return -1;

    g_antiLagFrame.mark(g_vkAntiLagUpdateAMD, g_antiLagDevice, enabled, stageIsPresent,
                        frameIndex, maxFps, g_fgEnabledNow.load());
    return 0;
}

RDNA4_API int32_t rdna4_fsr4_load_sdk(const char* nativeDirUtf8) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_ffxLoaderDll && g_ffxCreateContext) return 0;
    if (!nativeDirUtf8 || !nativeDirUtf8[0]) return -1;

    int wlen = MultiByteToWideChar(CP_UTF8, 0, nativeDirUtf8, -1, nullptr, 0);
    if (wlen <= 0) return -2;
    std::wstring wdir(wlen - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, nativeDirUtf8, -1, wdir.data(), wlen);

    SetDllDirectoryW(wdir.c_str());

    std::wstring loaderPath = wdir + L"\\amd_fidelityfx_loader_vk.dll";
    g_ffxLoaderDll = LoadLibraryExW(loaderPath.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!g_ffxLoaderDll) g_ffxLoaderDll = LoadLibraryW(loaderPath.c_str());
    if (!g_ffxLoaderDll) {
        g_activeFsrVersion = "SDK DLL Missing";
        return -3;
    }

    g_ffxCreateContext  = reinterpret_cast<PfnFfxCreateContext>(GetProcAddress(g_ffxLoaderDll, "ffxCreateContext"));
    g_ffxDestroyContext = reinterpret_cast<PfnFfxDestroyContext>(GetProcAddress(g_ffxLoaderDll, "ffxDestroyContext"));
    g_ffxConfigure      = reinterpret_cast<PfnFfxConfigure>(GetProcAddress(g_ffxLoaderDll, "ffxConfigure"));
    g_ffxQuery          = reinterpret_cast<PfnFfxQuery>(GetProcAddress(g_ffxLoaderDll, "ffxQuery"));
    g_ffxDispatch       = reinterpret_cast<PfnFfxDispatch>(GetProcAddress(g_ffxLoaderDll, "ffxDispatch"));

    if (!g_ffxCreateContext || !g_ffxDestroyContext || !g_ffxQuery || !g_ffxDispatch) {
        FreeLibrary(g_ffxLoaderDll);
        g_ffxLoaderDll = nullptr;
        g_activeFsrVersion = "Invalid FFX Loader";
        return -4;
    }

    g_activeFsrVersion = "FFX Loader Ready";
    return 0;
}

RDNA4_API int32_t rdna4_fsr4_attach_device(uint64_t vkPhysicalDeviceHandle, uint64_t vkDeviceHandle, char* outVersionBuf, uint32_t bufLen) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!ensureVulkanLoader() || !vkPhysicalDeviceHandle || !vkDeviceHandle) return -1;

    if (!g_amdDeviceId || g_probePhysDev != reinterpret_cast<VkPhysicalDevice>(vkPhysicalDeviceHandle)) return -4;
    g_fsrPhysDev = g_probePhysDev;
    g_fsrDevice = reinterpret_cast<VkDevice>(static_cast<uintptr_t>(vkDeviceHandle));
    if (!loadVkDeviceFunctions(g_fsrDevice)) return -5;

    std::string fgVer;
    if (queryFfxVersionsForEffect(FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION, g_fsrPhysDev, g_fsrDevice, fgVer)) {
        g_activeFgVersion = fgVer;
    }

    std::string ver;
    if (queryFfxVersionsForEffect(FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE, g_fsrPhysDev, g_fsrDevice, ver)) {
        g_activeFsrVersion = ver;
        safeCopyStr(outVersionBuf, bufLen, ver.c_str());
        return 0;
    }
    safeCopyStr(outVersionBuf, bufLen, g_activeFsrVersion.c_str());
    return g_ffxQuery ? -2 : -3;
}

RDNA4_API int32_t rdna4_fsr4_init_standalone_probe(char* outVersionBuf, uint32_t bufLen) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!ensureProbeInstance()) return -1;

    if (!g_amdDeviceId || g_probeInstance != g_ownedProbeInstance) return -2;
    if (g_standaloneDevice == VK_NULL_HANDLE) {
        auto pfnCreateDevice = loadInstanceProc<PFN_vkCreateDevice>(g_probeInstance, "vkCreateDevice");
        auto pfnEnumExt = loadInstanceProc<PFN_vkEnumerateDeviceExtensionProperties>(
            g_probeInstance, "vkEnumerateDeviceExtensionProperties");
        if (!pfnCreateDevice || !pfnEnumExt) return -2;

        uint32_t extCount = 0;
        pfnEnumExt(g_probePhysDev, nullptr, &extCount, nullptr);
        std::vector<VkExtensionProperties> available(extCount);
        if (extCount > 0) pfnEnumExt(g_probePhysDev, nullptr, &extCount, available.data());

        auto hasExt = [&](const char* name) {
            for (const auto& e : available) {
                if (std::strcmp(e.extensionName, name) == 0) return true;
            }
            return false;
        };

        std::vector<const char*> enabledExts;
        const char* desired[] = {
            VK_AMD_ANTI_LAG_EXTENSION_NAME,
            VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME,
            VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME,
            VK_KHR_16BIT_STORAGE_EXTENSION_NAME,
            VK_KHR_8BIT_STORAGE_EXTENSION_NAME,
            VK_KHR_SHADER_SUBGROUP_EXTENDED_TYPES_EXTENSION_NAME,
        };
        for (const char* d : desired) {
            if (hasExt(d)) enabledExts.push_back(d);
        }

        float prio = 1.0f;
        VkDeviceQueueCreateInfo qci{};
        qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        auto getQueues = loadInstanceProc<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(
            g_probeInstance, "vkGetPhysicalDeviceQueueFamilyProperties");
        if (!getQueues) return -2;
        uint32_t queueCount = 0;
        getQueues(g_probePhysDev, &queueCount, nullptr);
        std::vector<VkQueueFamilyProperties> queues(queueCount);
        getQueues(g_probePhysDev, &queueCount, queues.data());
        auto family = std::find_if(queues.begin(), queues.end(), [](const auto& q) {
            return q.queueCount && (q.queueFlags & VK_QUEUE_COMPUTE_BIT);
        });
        if (family == queues.end()) return -2;
        qci.queueFamilyIndex = static_cast<uint32_t>(family - queues.begin());
        qci.queueCount = 1;
        qci.pQueuePriorities = &prio;

        auto getFeatures = loadInstanceProc<PFN_vkGetPhysicalDeviceFeatures2>(g_probeInstance, "vkGetPhysicalDeviceFeatures2");
        if (!getFeatures) return -2;
        rdna4::Features features;
        features.query(g_probePhysDev, getFeatures, hasExt(VK_AMD_ANTI_LAG_EXTENSION_NAME),
                       hasExt(VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME));

        VkDeviceCreateInfo dci{};
        dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        dci.pNext = &features.v12;
        dci.pEnabledFeatures = &features.base;
        dci.queueCreateInfoCount = 1;
        dci.pQueueCreateInfos = &qci;
        dci.enabledExtensionCount = static_cast<uint32_t>(enabledExts.size());
        dci.ppEnabledExtensionNames = enabledExts.data();

        if (pfnCreateDevice(g_probePhysDev, &dci, nullptr, &g_standaloneDevice) != VK_SUCCESS) {
            dci.pNext = nullptr;
            dci.enabledExtensionCount = 0;
            if (pfnCreateDevice(g_probePhysDev, &dci, nullptr, &g_standaloneDevice) != VK_SUCCESS) return -3;
        }
    }

    g_fsrPhysDev = g_probePhysDev;
    g_fsrDevice = g_standaloneDevice;
    loadVkDeviceFunctions(g_fsrDevice);

    std::string fgVer;
    if (queryFfxVersionsForEffect(FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION, g_fsrPhysDev, g_fsrDevice, fgVer)) {
        g_activeFgVersion = fgVer;
    }

    std::string ver;
    if (queryFfxVersionsForEffect(FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE, g_fsrPhysDev, g_fsrDevice, ver)) {
        g_activeFsrVersion = ver;
        safeCopyStr(outVersionBuf, bufLen, ver.c_str());
        return 0;
    }
    safeCopyStr(outVersionBuf, bufLen, g_activeFsrVersion.c_str());
    return -4;
}

RDNA4_API int32_t rdna4_fsr4_set_mv_spirv(const void* spirvBytes, uint32_t byteLength) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!spirvBytes || byteLength == 0 || (byteLength % 4) != 0) return -1;
    g_mvSpirv.resize(byteLength / 4);
    std::memcpy(g_mvSpirv.data(), spirvBytes, byteLength);
    return 0;
}

RDNA4_API int32_t rdna4_fsr4_get_render_resolution(uint32_t displayW, uint32_t displayH, uint32_t qualityMode, uint32_t* outRenderW, uint32_t* outRenderH) {
    if (!outRenderW || !outRenderH || displayW == 0 || displayH == 0) return -1;

    // Custom Ultra Quality mode (1.25x, e.g. 2048x1152 -> 2560x1440) not in FFX enum 0..4
    if (qualityMode == 100u) {
        uint32_t rw = static_cast<uint32_t>(std::round(displayW / 1.25f));
        uint32_t rh = static_cast<uint32_t>(std::round(displayH / 1.25f));
        rw = std::max(64u, std::min(displayW, (rw + 1u) & ~1u));
        rh = std::max(64u, std::min(displayH, (rh + 1u) & ~1u));
        *outRenderW = rw;
        *outRenderH = rh;
        return 0;
    }

    if (g_ffxQuery) {
        ffxQueryDescUpscaleGetRenderResolutionFromQualityMode q{};
        q.header.type = FFX_API_QUERY_DESC_TYPE_UPSCALE_GETRENDERRESOLUTIONFROMQUALITYMODE;
        q.displayWidth = displayW;
        q.displayHeight = displayH;
        q.qualityMode = qualityMode;
        q.pOutRenderWidth = outRenderW;
        q.pOutRenderHeight = outRenderH;
        if (g_ffxQuery(g_fsrContext ? &g_fsrContext : nullptr, &q.header) == FFX_API_RETURN_OK &&
            *outRenderW > 0 && *outRenderH > 0) {
            return 0;
        }
    }

    float ratio = 1.0f;
    switch (qualityMode) {
        case FFX_UPSCALE_QUALITY_MODE_NATIVEAA:          ratio = 1.0f; break;
        case FFX_UPSCALE_QUALITY_MODE_QUALITY:           ratio = 1.5f; break;
        case FFX_UPSCALE_QUALITY_MODE_BALANCED:          ratio = 1.7f; break;
        case FFX_UPSCALE_QUALITY_MODE_PERFORMANCE:       ratio = 2.0f; break;
        case FFX_UPSCALE_QUALITY_MODE_ULTRA_PERFORMANCE: ratio = 3.0f; break;
        default:                                         ratio = 1.5f; break;
    }
    *outRenderW = std::max(64u, static_cast<uint32_t>(std::round(displayW / ratio)));
    *outRenderH = std::max(64u, static_cast<uint32_t>(std::round(displayH / ratio)));
    return 0;
}

RDNA4_API int32_t rdna4_fsr4_get_jitter_offset(int32_t frameIndex, uint32_t renderW, uint32_t displayW, float* outJitterX, float* outJitterY, int32_t* outPhaseCount) {
    if (!outJitterX || !outJitterY || renderW == 0 || displayW == 0) return -1;

    int32_t phaseCount = 8;
    if (g_ffxQuery) {
        ffxQueryDescUpscaleGetJitterPhaseCount qPhase{};
        qPhase.header.type = FFX_API_QUERY_DESC_TYPE_UPSCALE_GETJITTERPHASECOUNT;
        qPhase.renderWidth = renderW;
        qPhase.displayWidth = displayW;
        qPhase.pOutPhaseCount = &phaseCount;
        if (g_ffxQuery(g_fsrContext ? &g_fsrContext : nullptr, &qPhase.header) == FFX_API_RETURN_OK && phaseCount > 0) {
            ffxQueryDescUpscaleGetJitterOffset qOff{};
            qOff.header.type = FFX_API_QUERY_DESC_TYPE_UPSCALE_GETJITTEROFFSET;
            qOff.index = frameIndex % phaseCount;
            qOff.phaseCount = phaseCount;
            qOff.pOutX = outJitterX;
            qOff.pOutY = outJitterY;
            if (g_ffxQuery(g_fsrContext ? &g_fsrContext : nullptr, &qOff.header) == FFX_API_RETURN_OK) {
                if (outPhaseCount) *outPhaseCount = phaseCount;
                return 0;
            }
        }
    }

    float ratio = static_cast<float>(displayW) / static_cast<float>(renderW);
    phaseCount = std::max(8, static_cast<int32_t>(std::ceil(8.0f * ratio * ratio)));
    int32_t idx = (frameIndex % phaseCount) + 1;
    auto halton = [](int32_t index, int32_t base) -> float {
        float f = 1.0f, r = 0.0f;
        int32_t i = index;
        while (i > 0) {
            f /= static_cast<float>(base);
            r += f * static_cast<float>(i % base);
            i /= base;
        }
        return r - 0.5f;
    };
    *outJitterX = halton(idx, 2);
    *outJitterY = halton(idx, 3);
    if (outPhaseCount) *outPhaseCount = phaseCount;
    return 0;
}

RDNA4_API int32_t rdna4_fsr4_set_provider_version(const char* versionNameUtf8) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!versionNameUtf8 || !versionNameUtf8[0] || _stricmp(versionNameUtf8, "auto") == 0) {
        g_desiredUpscaleVersionId = 0;
        return 0;
    }
    for (const auto& p : g_upscaleProviders) {
        if (p.name == versionNameUtf8 || p.name.rfind(versionNameUtf8, 0) == 0) {
            g_desiredUpscaleVersionId = p.id;
            return 0;
        }
    }
    return -1;
}

RDNA4_API int32_t rdna4_fsr4_get_active_provider(char* outBuf, uint32_t bufLen) {
    std::lock_guard<std::mutex> lock(g_mutex);
    safeCopyStr(outBuf, bufLen, g_activeFsrVersion.c_str());
    return 0;
}

RDNA4_API int32_t rdna4_fsr4_create_context(uint32_t maxRenderW, uint32_t maxRenderH, uint32_t maxUpscaleW, uint32_t maxUpscaleH, uint32_t flags) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_ffxCreateContext || !g_fsrPhysDev || !g_fsrDevice) return -1;

    if (g_fsrContext &&
        g_ctxRenderW == maxRenderW && g_ctxRenderH == maxRenderH &&
        g_ctxUpscaleW == maxUpscaleW && g_ctxUpscaleH == maxUpscaleH &&
        g_ctxFlags == flags && g_ctxVersionId == g_desiredUpscaleVersionId) {
        return 0;
    }

    safeDeviceWaitIdle(g_fsrDevice);
    if (g_fsrContext) {
        g_ffxDestroyContext(&g_fsrContext, nullptr);
        g_fsrContext = nullptr;
    }

    ffxCreateBackendVKDesc vkBackend{};
    vkBackend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK;
    vkBackend.deviceContext.vkDevice = g_fsrDevice;
    vkBackend.deviceContext.vkPhysicalDevice = g_fsrPhysDev;
    vkBackend.deviceContext.vkDeviceProcAddr = g_vkGetDeviceProcAddr;

    ffxCreateContextDescUpscaleVersion verDesc{};
    verDesc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE_VERSION;
    verDesc.version = FFX_UPSCALER_VERSION;

    ffxOverrideVersion ovrDesc{};
    ovrDesc.header.type = FFX_API_DESC_TYPE_OVERRIDE_VERSION;
    ovrDesc.versionId = g_desiredUpscaleVersionId;

    if (g_desiredUpscaleVersionId != 0) {
        vkBackend.header.pNext = &ovrDesc.header;
    } else {
        vkBackend.header.pNext = &verDesc.header;
    }

    ffxCreateContextDescUpscale upscaleDesc{};
    upscaleDesc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
    upscaleDesc.header.pNext = &vkBackend.header;
    upscaleDesc.flags = flags;
    upscaleDesc.maxRenderSize = { maxRenderW, maxRenderH };
    upscaleDesc.maxUpscaleSize = { maxUpscaleW, maxUpscaleH };
    upscaleDesc.fpMessage = ffxDebugCallback;

    ffxReturnCode_t rc = g_ffxCreateContext(&g_fsrContext, &upscaleDesc.header, nullptr);
    if (rc != FFX_API_RETURN_OK) {
        g_fsrContext = nullptr;
        return static_cast<int32_t>(rc);
    }

    g_ctxRenderW = maxRenderW;
    g_ctxRenderH = maxRenderH;
    g_ctxUpscaleW = maxUpscaleW;
    g_ctxUpscaleH = maxUpscaleH;
    g_ctxFlags = flags;
    g_ctxVersionId = g_desiredUpscaleVersionId;

    if (g_ffxQuery) {
        ffxQueryGetProviderVersion qProv{};
        qProv.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
        if (g_ffxQuery(&g_fsrContext, &qProv.header) == FFX_API_RETURN_OK && qProv.versionName) {
            g_activeFsrVersion = qProv.versionName;
        }
    }
    return 0;
}

// PrepareV2 records commands before the game ends and submits its buffer.
// A discarded buffer must never authorize interpolation at the next present.
RDNA4_API void rdna4_fg_cancel_prepared_frame(void) {
    g_fgPreparedThisFrame.store(false);
    g_fgResetThisFrame.store(true);
}

RDNA4_API int32_t rdna4_fsr4_execute_vk(const Rdna4Fsr4ExecuteParams* params) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!params || !g_vk.loaded || !g_fsrDevice) return -1;
    if (!params->vkCommandBuffer || !params->worldColorImage || !params->worldDepthImage || !params->dstMainColorImage) {
        return -2;
    }

    VkCommandBuffer cmd = reinterpret_cast<VkCommandBuffer>(static_cast<uintptr_t>(params->vkCommandBuffer));
    VkImage worldColor  = reinterpret_cast<VkImage>(static_cast<uintptr_t>(params->worldColorImage));
    VkImage worldDepth  = reinterpret_cast<VkImage>(static_cast<uintptr_t>(params->worldDepthImage));
    VkImage dstMain     = reinterpret_cast<VkImage>(static_cast<uintptr_t>(params->dstMainColorImage));
    VkImage noHandDepth = reinterpret_cast<VkImage>(static_cast<uintptr_t>(params->noHandDepthImage));
    bool hasDistinctNoHand = (noHandDepth != VK_NULL_HANDLE && noHandDepth != worldDepth);

    bool wantUpscale = (params->runUpscaler != 0);
    bool wantFg = (params->enableFrameGen != 0) && g_fgSwapchainActive.load();
    uint32_t hudlessW = (g_fgSwapchainW > 0) ? g_fgSwapchainW : params->upscaleWidth;
    uint32_t hudlessH = (g_fgSwapchainH > 0) ? g_fgSwapchainH : params->upscaleHeight;

    bool resOk = ensureFsr4VkResources(params->renderWidth, params->renderHeight,
                                       params->upscaleWidth, params->upscaleHeight,
                                       hudlessW, hudlessH);

    // Ensure FSR 4.1.2 Upscaler context if upscaling requested
    bool fsrReady = false;
    if (wantUpscale && resOk && g_ffxDispatch) {
        uint32_t desiredFlags = FFX_UPSCALE_ENABLE_AUTO_EXPOSURE | FFX_UPSCALE_ENABLE_NON_LINEAR_COLORSPACE;
        if (params->depthInverted) desiredFlags |= FFX_UPSCALE_ENABLE_DEPTH_INVERTED;

        fsrReady = g_fsrContext &&
                   g_ctxRenderW == params->renderWidth && g_ctxRenderH == params->renderHeight &&
                   g_ctxUpscaleW == params->upscaleWidth && g_ctxUpscaleH == params->upscaleHeight &&
                   g_ctxVersionId == g_desiredUpscaleVersionId;
        if (!fsrReady && g_ffxCreateContext) {
            safeDeviceWaitIdle(g_fsrDevice);
            if (g_fsrContext) {
                g_ffxDestroyContext(&g_fsrContext, nullptr);
                g_fsrContext = nullptr;
            }
            ffxCreateBackendVKDesc vkBackend{};
            vkBackend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK;
            vkBackend.deviceContext.vkDevice = g_fsrDevice;
            vkBackend.deviceContext.vkPhysicalDevice = g_fsrPhysDev;
            vkBackend.deviceContext.vkDeviceProcAddr = g_vkGetDeviceProcAddr;

            ffxCreateContextDescUpscaleVersion verDesc{};
            verDesc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE_VERSION;
            verDesc.version = FFX_UPSCALER_VERSION;

            ffxOverrideVersion ovrDesc{};
            ovrDesc.header.type = FFX_API_DESC_TYPE_OVERRIDE_VERSION;
            ovrDesc.versionId = g_desiredUpscaleVersionId;

            if (g_desiredUpscaleVersionId != 0) {
                vkBackend.header.pNext = &ovrDesc.header;
            } else {
                vkBackend.header.pNext = &verDesc.header;
            }

            ffxCreateContextDescUpscale upscaleDesc{};
            upscaleDesc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
            upscaleDesc.header.pNext = &vkBackend.header;
            upscaleDesc.flags = desiredFlags;
            upscaleDesc.maxRenderSize = { params->renderWidth, params->renderHeight };
            upscaleDesc.maxUpscaleSize = { params->upscaleWidth, params->upscaleHeight };
            upscaleDesc.fpMessage = ffxDebugCallback;

            if (g_ffxCreateContext(&g_fsrContext, &upscaleDesc.header, nullptr) == FFX_API_RETURN_OK) {
                g_ctxRenderW = params->renderWidth;
                g_ctxRenderH = params->renderHeight;
                g_ctxUpscaleW = params->upscaleWidth;
                g_ctxUpscaleH = params->upscaleHeight;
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

    const uint32_t timer = beginGpuTimer(cmd);

    bool ranMv = false;
    bool ranFsr4 = false;
    int32_t fsrRc = wantUpscale ? -10 : 0;

    // Step 1 & 2: Run Motion Vector + Right-Side-Up FG Depth/MV Compute Shader (needed for BOTH FSR 4 & FG!)
    if (resOk && g_res.mvPipeline && g_res.descSet && (fsrReady || wantFg) &&
        updateMvDescriptors(worldDepth, hasDistinctNoHand ? noHandDepth : VK_NULL_HANDLE)) {

        VkImageMemoryBarrier preMv[6] = {
            makeBarrier(worldColor, VK_IMAGE_ASPECT_COLOR_BIT,
                        VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                        VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),
            makeBarrier(worldDepth, VK_IMAGE_ASPECT_DEPTH_BIT,
                        VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                        VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),
            makeBarrier(g_res.mvImage, VK_IMAGE_ASPECT_COLOR_BIT,
                        0, VK_ACCESS_SHADER_WRITE_BIT,
                        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL),
            makeBarrier(g_res.fgMvImage, VK_IMAGE_ASPECT_COLOR_BIT,
                        0, VK_ACCESS_SHADER_WRITE_BIT,
                        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL),
            makeBarrier(g_res.fgDepthImage, VK_IMAGE_ASPECT_COLOR_BIT,
                        0, VK_ACCESS_SHADER_WRITE_BIT,
                        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL),
            makeBarrier(hasDistinctNoHand ? noHandDepth : worldDepth, VK_IMAGE_ASPECT_DEPTH_BIT,
                        VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                        VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
        };
        g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                0, 0, nullptr, 0, nullptr, hasDistinctNoHand ? 6u : 5u, preMv);

        MvPushConstants pc{};
        std::memcpy(pc.reprojectMatrix, params->reprojectMatrix, sizeof(pc.reprojectMatrix));
        pc.invRenderW = 1.0f / static_cast<float>(params->renderWidth);
        pc.invRenderH = 1.0f / static_cast<float>(params->renderHeight);
        pc.curJitterNdcX = params->curJitterNdcX;
        pc.curJitterNdcY = params->curJitterNdcY;
        pc.prevJitterNdcX = params->prevJitterNdcX;
        pc.prevJitterNdcY = params->prevJitterNdcY;

        g_vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_res.mvPipeline);
        g_vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_res.pipeLayout, 0, 1, &g_res.descSet, 0, nullptr);
        g_vk.CmdPushConstants(cmd, g_res.pipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
        g_vk.CmdDispatch(cmd, (params->renderWidth + 7) / 8, (params->renderHeight + 7) / 8, 1);
        ranMv = true;

        // Immediately restore noHandDepth back to GENERAL so Iris owns it cleanly next frame
        if (hasDistinctNoHand) {
            VkImageMemoryBarrier restoreNoHand = makeBarrier(
                noHandDepth, VK_IMAGE_ASPECT_DEPTH_BIT,
                VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL);
            g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                    0, 0, nullptr, 0, nullptr, 1, &restoreNoHand);
        }
    }

    // Step 3: Run AMD FSR 4.1.2 Upscaling (if requested)
    if (wantUpscale && fsrReady && ranMv) {
        VkImageMemoryBarrier preFsr[2] = {
            makeBarrier(g_res.mvImage, VK_IMAGE_ASPECT_COLOR_BIT,
                        VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                        VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),
            makeBarrier(g_res.outImage, VK_IMAGE_ASPECT_COLOR_BIT,
                        0, VK_ACCESS_SHADER_WRITE_BIT,
                        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL)
        };
        g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                0, 0, nullptr, 0, nullptr, 2, preFsr);

        ffxDispatchDescUpscale dispatch{};
        dispatch.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
        dispatch.commandList = reinterpret_cast<void*>(cmd);
        dispatch.color = makeVkFfxResource(worldColor, VK_FORMAT_R8G8B8A8_UNORM, params->renderWidth, params->renderHeight,
                                           FFX_API_RESOURCE_USAGE_READ_ONLY, FFX_API_RESOURCE_STATE_COMPUTE_READ);
        dispatch.depth = makeVkFfxResource(worldDepth, VK_FORMAT_D32_SFLOAT, params->renderWidth, params->renderHeight,
                                           FFX_API_RESOURCE_USAGE_READ_ONLY | FFX_API_RESOURCE_USAGE_DEPTHTARGET,
                                           FFX_API_RESOURCE_STATE_COMPUTE_READ);
        dispatch.motionVectors = makeVkFfxResource(g_res.mvImage, VK_FORMAT_R16G16_SFLOAT, params->renderWidth, params->renderHeight,
                                                   FFX_API_RESOURCE_USAGE_READ_ONLY, FFX_API_RESOURCE_STATE_COMPUTE_READ);
        dispatch.output = makeVkFfxResource(g_res.outImage, VK_FORMAT_R8G8B8A8_UNORM, params->upscaleWidth, params->upscaleHeight,
                                            FFX_API_RESOURCE_USAGE_UAV, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);

        dispatch.jitterOffset = { params->jitterX, params->jitterY };
        dispatch.motionVectorScale = { static_cast<float>(params->renderWidth), static_cast<float>(params->renderHeight) };
        dispatch.renderSize = { params->renderWidth, params->renderHeight };
        dispatch.upscaleSize = { params->upscaleWidth, params->upscaleHeight };
        dispatch.enableSharpening = params->enableSharpening != 0;
        dispatch.sharpness = params->sharpness;
        dispatch.frameTimeDelta = std::max(0.1f, params->frameTimeDeltaMs);
        dispatch.preExposure = 1.0f;
        dispatch.reset = params->resetHistory != 0;
        dispatch.cameraNear = std::max(0.01f, params->cameraNear);
        dispatch.cameraFar = std::max(1.0f, params->cameraFar);
        dispatch.cameraFovAngleVertical = std::max(0.1f, params->cameraFovVerticalRad);
        dispatch.viewSpaceToMetersFactor = 1.0f;
        dispatch.flags = FFX_UPSCALE_FLAG_NON_LINEAR_COLOR_SRGB;

        ffxReturnCode_t rc = g_ffxDispatch(&g_fsrContext, &dispatch.header);
        fsrRc = static_cast<int32_t>(rc);
        if (rc == FFX_API_RETURN_OK) {
            ranFsr4 = true;

            VkImageMemoryBarrier postFsr[4] = {
                makeBarrier(worldColor, VK_IMAGE_ASPECT_COLOR_BIT,
                            VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_MEMORY_READ_BIT,
                            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL),
                makeBarrier(worldDepth, VK_IMAGE_ASPECT_DEPTH_BIT,
                            VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_MEMORY_READ_BIT,
                            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL),
                makeBarrier(g_res.outImage, VK_IMAGE_ASPECT_COLOR_BIT,
                            VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                            VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL),
                makeBarrier(dstMain, VK_IMAGE_ASPECT_COLOR_BIT,
                            VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_MEMORY_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                            VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)
            };
            g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                    0, 0, nullptr, 0, nullptr, 4, postFsr);

            VkImageCopy region{};
            region.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            region.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            region.extent = { params->upscaleWidth, params->upscaleHeight, 1 };
            g_vk.CmdCopyImage(cmd, g_res.outImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                              dstMain, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

            VkImageMemoryBarrier restoreMain = makeBarrier(
                dstMain, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL);
            g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                    0, 0, nullptr, 0, nullptr, 1, &restoreMain);
        }
    }

    // Restore worldColor/worldDepth to GENERAL if ranMv transitioned them and FSR 4 didn't restore them
    if (ranMv && !ranFsr4) {
        VkImageMemoryBarrier restorePre[2] = {
            makeBarrier(worldColor, VK_IMAGE_ASPECT_COLOR_BIT,
                        VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_MEMORY_READ_BIT,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL),
            makeBarrier(worldDepth, VK_IMAGE_ASPECT_DEPTH_BIT,
                        VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_MEMORY_READ_BIT,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL)
        };
        g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                0, 0, nullptr, 0, nullptr, 2, restorePre);
    }

    // Fallback linear blit if upscaling was wanted but didn't run
    if (wantUpscale && !ranFsr4 && worldColor != dstMain) {
        VkImageMemoryBarrier preBlit[2] = {
            makeBarrier(worldColor, VK_IMAGE_ASPECT_COLOR_BIT,
                        VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                        VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL),
            makeBarrier(dstMain, VK_IMAGE_ASPECT_COLOR_BIT,
                        VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                        VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)
        };
        g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                0, 0, nullptr, 0, nullptr, 2, preBlit);

        VkImageBlit blit{};
        blit.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        blit.srcOffsets[1] = { static_cast<int32_t>(params->renderWidth), static_cast<int32_t>(params->renderHeight), 1 };
        blit.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        blit.dstOffsets[1] = { static_cast<int32_t>(params->upscaleWidth), static_cast<int32_t>(params->upscaleHeight), 1 };
        g_vk.CmdBlitImage(cmd, worldColor, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                          dstMain, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);

        VkImageMemoryBarrier postBlit[2] = {
            makeBarrier(worldColor, VK_IMAGE_ASPECT_COLOR_BIT,
                        VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
                        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL),
            makeBarrier(dstMain, VK_IMAGE_ASPECT_COLOR_BIT,
                        VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL)
        };
        g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                0, 0, nullptr, 0, nullptr, 2, postBlit);
    }

    // Step 4: AMD FSR 4.0.2 Frame Generation HUD-Less Capture + Configure + PrepareV2 (official AMD SDK order!)
    if (wantFg && ranMv && g_fgSwapchain != VK_NULL_HANDLE &&
        ensureFgContext(hudlessW, hudlessH,
                        std::max(hudlessW, params->renderWidth),
                        std::max(hudlessH, params->renderHeight),
                        g_fgBackBufferVkFmt)) {

        // Monotonic frameID (+1 per rendered frame, shared by Configure and PrepareV2)
        ++g_fgFrameId;
        VkImage curHudless = g_res.fgHudlessImage[g_fgFrameId % Fsr4VkResources::kHudlessRing];

        // 4a. Y-flip dstMain (crisp HUD-less world) -> triple-buffered curHudless (right-side-up & matching swapchain VkFormat + exact swapchain extent!)
        VkImageMemoryBarrier preHudless[2] = {
            makeBarrier(dstMain, VK_IMAGE_ASPECT_COLOR_BIT,
                        VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                        VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL),
            makeBarrier(curHudless, VK_IMAGE_ASPECT_COLOR_BIT,
                        0, VK_ACCESS_TRANSFER_WRITE_BIT,
                        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)
        };
        g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                0, 0, nullptr, 0, nullptr, 2, preHudless);

        VkImageBlit flipBlit{};
        flipBlit.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        flipBlit.srcOffsets[0] = { 0, static_cast<int32_t>(params->upscaleHeight), 0 };
        flipBlit.srcOffsets[1] = { static_cast<int32_t>(params->upscaleWidth), 0, 1 };
        flipBlit.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        flipBlit.dstOffsets[0] = { 0, 0, 0 };
        flipBlit.dstOffsets[1] = { static_cast<int32_t>(hudlessW), static_cast<int32_t>(hudlessH), 1 };
        VkFilter flipFilter = (params->upscaleWidth == hudlessW && params->upscaleHeight == hudlessH)
            ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
        g_vk.CmdBlitImage(cmd, dstMain, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                          curHudless, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &flipBlit, flipFilter);

        VkImageMemoryBarrier postHudless[4] = {
            makeBarrier(dstMain, VK_IMAGE_ASPECT_COLOR_BIT,
                        VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
                        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL),
            makeBarrier(curHudless, VK_IMAGE_ASPECT_COLOR_BIT,
                        VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),
            makeBarrier(g_res.fgMvImage, VK_IMAGE_ASPECT_COLOR_BIT,
                        VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                        VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),
            makeBarrier(g_res.fgDepthImage, VK_IMAGE_ASPECT_COLOR_BIT,
                        VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                        VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
        };
        g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                0, 0, nullptr, 0, nullptr, 4, postHudless);

        // 4b. Configure Frame Generation Swapchain FIRST (official AMD FidelityFX SDK order)
        // Run interpolation asynchronously on RX 9070 XT's dedicated Async Compute Queue!
        ffxConfigureDescFrameGeneration fgCfg{};
        fgCfg.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
        fgCfg.swapChain = reinterpret_cast<void*>(g_fgSwapchain);
        fgCfg.presentCallback = nullptr;
        fgCfg.presentCallbackUserContext = nullptr;
        fgCfg.frameGenerationCallback = fgDispatchCallback;
        fgCfg.frameGenerationCallbackUserContext = &g_fgContext;
        fgCfg.frameGenerationEnabled = true;
        fgCfg.allowAsyncWorkloads = true;
        fgCfg.HUDLessColor = makeVkFfxResource(curHudless, g_res.fgHudlessFmt,
                                               hudlessW, hudlessH,
                                               FFX_API_RESOURCE_USAGE_READ_ONLY, FFX_API_RESOURCE_STATE_COMPUTE_READ);
        fgCfg.flags = 0;
        fgCfg.onlyPresentGenerated = false;
        fgCfg.generationRect = { 0, 0, static_cast<int32_t>(hudlessW), static_cast<int32_t>(hudlessH) };
        fgCfg.frameID = g_fgFrameId;

        ffxReturnCode_t cfgRc = g_ffxConfigure(&g_fgContext, &fgCfg.header);

        // 4c. Dispatch FrameGenerationPrepareV2
        ffxDispatchDescFrameGenerationPrepareV2 fgPrep{};
        fgPrep.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE_V2;
        fgPrep.frameID = g_fgFrameId;
        fgPrep.flags = 0;
        fgPrep.commandList = reinterpret_cast<void*>(cmd);
        fgPrep.renderSize = { params->renderWidth, params->renderHeight };
        // Right-side-up Y is flipped relative to offscreen VkImage
        fgPrep.jitterOffset = { params->jitterX, -params->jitterY };
        fgPrep.motionVectorScale = { static_cast<float>(params->renderWidth), static_cast<float>(params->renderHeight) };
        fgPrep.frameTimeDelta = std::max(0.1f, params->frameTimeDeltaMs);
        fgPrep.reset = params->resetHistory != 0;
        fgPrep.cameraNear = std::max(0.01f, params->cameraNear);
        fgPrep.cameraFar = std::max(1.0f, params->cameraFar);
        fgPrep.cameraFovAngleVertical = std::max(0.1f, params->cameraFovVerticalRad);
        fgPrep.viewSpaceToMetersFactor = 1.0f;
        // Note: fgDepthImage is VK_FORMAT_R32_SFLOAT (color aspect written by compute shader),
        // so do NOT set FFX_API_RESOURCE_USAGE_DEPTHTARGET (which forces VK_IMAGE_ASPECT_DEPTH_BIT)!
        fgPrep.depth = makeVkFfxResource(g_res.fgDepthImage, VK_FORMAT_R32_SFLOAT, params->renderWidth, params->renderHeight,
                                         FFX_API_RESOURCE_USAGE_READ_ONLY,
                                         FFX_API_RESOURCE_STATE_COMPUTE_READ);
        fgPrep.motionVectors = makeVkFfxResource(g_res.fgMvImage, VK_FORMAT_R16G16_SFLOAT, params->renderWidth, params->renderHeight,
                                                 FFX_API_RESOURCE_USAGE_READ_ONLY, FFX_API_RESOURCE_STATE_COMPUTE_READ);
        std::memcpy(fgPrep.cameraPosition, params->cameraPos, sizeof(fgPrep.cameraPosition));
        std::memcpy(fgPrep.cameraUp,       params->cameraUp, sizeof(fgPrep.cameraUp));
        std::memcpy(fgPrep.cameraRight,    params->cameraRight, sizeof(fgPrep.cameraRight));
        std::memcpy(fgPrep.cameraForward,  params->cameraForward, sizeof(fgPrep.cameraForward));

        if (params->resetHistory != 0) {
            g_fgResetThisFrame.store(true);
        }
        ffxReturnCode_t prepRc = (cfgRc == FFX_API_RETURN_OK)
            ? g_ffxDispatch(&g_fgContext, &fgPrep.header)
            : cfgRc;

        g_fgLastRc = (cfgRc != FFX_API_RETURN_OK) ? static_cast<int32_t>(cfgRc) : static_cast<int32_t>(prepRc);
        bool fgOk = (prepRc == FFX_API_RETURN_OK && cfgRc == FFX_API_RETURN_OK);
        if (!fgOk && cfgRc == FFX_API_RETURN_OK) {
            fgCfg.frameGenerationEnabled = false;
            g_ffxConfigure(&g_fgContext, &fgCfg.header);
        }
        g_fgPreparedThisFrame.store(fgOk);
        g_fgEnabledNow.store(fgOk);
    } else if (g_fgContext && g_fgSwapchain != VK_NULL_HANDLE && g_fgEnabledNow.load()) {
        // Cleanly disable FG when toggled OFF
        ffxConfigureDescFrameGeneration fgCfg{};
        fgCfg.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
        fgCfg.swapChain = reinterpret_cast<void*>(g_fgSwapchain);
        fgCfg.frameGenerationEnabled = false;
        fgCfg.frameID = ++g_fgFrameId;
        g_ffxConfigure(&g_fgContext, &fgCfg.header);
        g_fgEnabledNow.store(false);
        g_fgPreparedThisFrame.store(false);
    }

    if (timer != UINT32_MAX) {
        g_vk.CmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g_res.tsPool, timer * 2 + 1);
        g_res.tsHasData[timer] = true;
    }

    return wantUpscale ? (ranFsr4 ? 0 : fsrRc) : 0;
}

RDNA4_API float rdna4_fsr4_get_last_gpu_ms(void) {
    return g_res.lastGpuMs;
}

RDNA4_API void rdna4_fsr4_destroy_context(void) {
    std::lock_guard<std::mutex> lock(g_mutex);
    drainFgPresentsLocked();
    safeDeviceWaitIdle(g_fsrDevice);
    if (g_fsrContext && g_ffxDestroyContext) {
        g_ffxDestroyContext(&g_fsrContext, nullptr);
        g_fsrContext = nullptr;
    }
    destroyFsr4VkResources();
    g_ctxRenderW = g_ctxRenderH = g_ctxUpscaleW = g_ctxUpscaleH = g_ctxFlags = 0;
    g_ctxVersionId = 0;
    g_res.lastGpuMs = 0.0f;
}

RDNA4_API void rdna4_suspend_idle(void) {
    std::lock_guard<std::mutex> lock(g_mutex);
    drainFgPresentsLocked();
    if (g_fgSwapchainContext && g_ffxConfigure) {
        // Disable hybrid busy-spin while dormant so vanilla MC idles at minimum power!
        FfxApiSwapchainFramePacingTuning tuning{};
        tuning.safetyMarginInMs = 0.6f;
        tuning.varianceFactor = 0.5f;
        tuning.allowHybridSpin = false;
        tuning.hybridSpinTime = 0;
        tuning.allowWaitForSingleObjectOnFence = false;

        ffxConfigureDescFrameGenerationSwapChainKeyValueVK kv{};
        kv.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_KEYVALUE_VK;
        kv.key = FFX_API_CONFIGURE_FG_SWAPCHAIN_KEY_FRAMEPACINGTUNING;
        kv.ptr = &tuning;
        g_ffxConfigure(&g_fgSwapchainContext, &kv.header);
    }
    safeDeviceWaitIdle(g_fsrDevice);
    if (g_fgContext && g_ffxDestroyContext) {
        g_ffxDestroyContext(&g_fgContext, nullptr);
        g_fgContext = nullptr;
    }
    g_fgDisplayW = g_fgDisplayH = g_fgMaxRenderW = g_fgMaxRenderH = 0;
    if (g_fsrContext && g_ffxDestroyContext) {
        g_ffxDestroyContext(&g_fsrContext, nullptr);
        g_fsrContext = nullptr;
    }
    destroyFsr4VkResources();
    g_ctxRenderW = g_ctxRenderH = g_ctxUpscaleW = g_ctxUpscaleH = g_ctxFlags = 0;
    g_ctxVersionId = 0;
    g_res.lastGpuMs = 0.0f;
}

// ============================================================================
// 5. AMD FSR 4.0.2 Vulkan Frame Generation Swapchain Hooks
// ============================================================================

RDNA4_API void rdna4_fg_set_queues(uint64_t graphicsQ, uint32_t graphicsFam,
                                   uint64_t computeQ, uint32_t computeFam,
                                   uint64_t transferQ, uint32_t transferFam) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_fgPresentQueue = g_fgDedicatedComputeQueue = VK_NULL_HANDLE;
    g_graphicsQueue = reinterpret_cast<VkQueue>(static_cast<uintptr_t>(graphicsQ));
    g_graphicsFam   = graphicsFam;
    g_computeQueue  = reinterpret_cast<VkQueue>(static_cast<uintptr_t>(computeQ));
    g_computeFam    = computeFam;
    g_transferQueue = reinterpret_cast<VkQueue>(static_cast<uintptr_t>(transferQ));
    g_transferFam   = transferFam;
}

RDNA4_API void rdna4_fg_set_present_queue(uint64_t presentQ, uint32_t presentFam) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_fgPresentQueue = reinterpret_cast<VkQueue>(static_cast<uintptr_t>(presentQ));
    g_fgPresentFam   = presentFam;
}

RDNA4_API void rdna4_fg_set_async_compute_queue(uint64_t asyncComputeQ, uint32_t asyncComputeFam) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_fgDedicatedComputeQueue = reinterpret_cast<VkQueue>(static_cast<uintptr_t>(asyncComputeQ));
    g_fgDedicatedComputeFam   = asyncComputeFam;
}

// Thread-safe RenderPearl VulkanQueue$Submission::close() -> vkQueueSubmit2KHR wrapper.
// Shares leaf g_gfxQueueMutex / g_computeQueueMutex / g_presentQueueMutex with AMD FFX's submitFunc!
RDNA4_API int32_t rdna4_vk_queue_submit2(uint64_t vkQueueHandle, uint32_t submitCount, const void* pSubmits, uint64_t fenceHandle) {
    if (!vkQueueHandle || !g_vk.QueueSubmit2KHR) {
        rdna4_fg_cancel_prepared_frame();
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    VkQueue q = reinterpret_cast<VkQueue>(static_cast<uintptr_t>(vkQueueHandle));
    VkFence fence = reinterpret_cast<VkFence>(static_cast<uintptr_t>(fenceHandle));
    std::lock_guard<std::mutex> qlock(mutexForQueue(q));
    VkResult rc = g_vk.QueueSubmit2KHR(q, submitCount, reinterpret_cast<const VkSubmitInfo2*>(pSubmits), fence);
    if (rc != VK_SUCCESS) rdna4_fg_cancel_prepared_frame();
    return static_cast<int32_t>(rc);
}

RDNA4_API int32_t rdna4_vk_queue_wait_idle(uint64_t vkQueueHandle) {
    if (!vkQueueHandle || !g_vk.QueueWaitIdle) return VK_ERROR_INITIALIZATION_FAILED;
    VkQueue q = reinterpret_cast<VkQueue>(static_cast<uintptr_t>(vkQueueHandle));
    std::lock_guard<std::mutex> qlock(mutexForQueue(q));
    return static_cast<int32_t>(g_vk.QueueWaitIdle(q));
}

RDNA4_API int32_t rdna4_fg_create_swapchain(uint64_t vkDeviceHandle, const void* pCreateInfoVoid, uint64_t* pOutSwapchain) {
    if (!vkDeviceHandle || !pCreateInfoVoid || !pOutSwapchain) return VK_ERROR_INITIALIZATION_FAILED;
    std::lock_guard<std::mutex> lock(g_mutex);

    VkDevice dev = reinterpret_cast<VkDevice>(static_cast<uintptr_t>(vkDeviceHandle));
    if (!g_vk.loaded) loadVkDeviceFunctions(dev);
    const auto* origCi = reinterpret_cast<const VkSwapchainCreateInfoKHR*>(pCreateInfoVoid);

    // Tear down any previous FFX swapchain context cleanly (drain presenter thread FIRST!)
    if (g_fgSwapchainContext && g_ffxDestroyContext) {
        drainFgPresentsLocked();
        safeDeviceWaitIdle(dev);
        auto oldDestroyFn = g_fgFuncs.pOutDestroySwapchainFFXAPI;
        VkSwapchainKHR oldSc = g_fgSwapchain;
        if (g_fgContext) {
            g_ffxDestroyContext(&g_fgContext, nullptr);
            g_fgContext = nullptr;
        }
        g_ffxDestroyContext(&g_fgSwapchainContext, nullptr);
        g_fgSwapchainContext = nullptr;
        if (oldDestroyFn && oldSc != VK_NULL_HANDLE) {
            oldDestroyFn(dev, oldSc, nullptr, oldSc);
        }
    }
    g_fgSwapchain = VK_NULL_HANDLE;
    g_fgSwapchainW = g_fgSwapchainH = 0;
    g_fgSwapchainActive.store(false);
    g_fgPreparedThisFrame.store(false);
    g_fgEnabledNow.store(false);
    std::memset(&g_fgFuncs, 0, sizeof(g_fgFuncs));

    // Try creating AMD FidelityFX Frame Generation Swapchain VK
    if (g_ffxCreateContext && g_ffxQuery && g_fsrPhysDev && g_graphicsQueue) {
        VkSwapchainCreateInfoKHR ci = *origCi;
        ci.imageUsage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                         VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        ci.oldSwapchain = VK_NULL_HANDLE;

        VkSwapchainKHR newSc = VK_NULL_HANDLE;

        ffxCreateContextDescFrameGenerationSwapChainVersionVK verDesc{};
        verDesc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_VERSION_VK;
        verDesc.version = FFX_FRAMEGENERATION_SWAPCHAIN_VK_VERSION;

        // AMD FFX FG Swapchain requires 3 DISTINCT VkQueue handles: gameQueue, asyncComputeQueue, presentQueue!
        // On RX 9070 XT: gameQueue=(QF0,0), dedicated asyncComputeQueue=(QF1,1), dedicated presentQueue=(QF1,2).
        // Every queue ALSO carries a thread-safe submitFunc serialized with RenderPearl's vkQueueSubmit2KHR!
        VkQueue compQ = (g_fgDedicatedComputeQueue && g_fgDedicatedComputeQueue != g_graphicsQueue)
            ? g_fgDedicatedComputeQueue
            : ((g_computeQueue && g_computeQueue != g_graphicsQueue) ? g_computeQueue : g_graphicsQueue);
        uint32_t compFam = (compQ == g_fgDedicatedComputeQueue)
            ? g_fgDedicatedComputeFam
            : ((compQ == g_computeQueue) ? g_computeFam : g_graphicsFam);
        VkQueue presQ = (g_fgPresentQueue && g_fgPresentQueue != g_graphicsQueue && g_fgPresentQueue != compQ)
            ? g_fgPresentQueue : compQ;
        uint32_t presFam = (presQ == g_fgPresentQueue) ? g_fgPresentFam : compFam;
        VkQueue acqQ = g_transferQueue ? g_transferQueue : VK_NULL_HANDLE;
        uint32_t acqFam = g_transferQueue ? g_transferFam : 0;

        g_fgBoundGameQueue    = g_graphicsQueue;
        g_fgBoundComputeQueue = compQ;
        g_fgBoundPresentQueue = presQ;

        ffxCreateContextDescFrameGenerationSwapChainVK scDesc{};
        scDesc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FGSWAPCHAIN_VK;
        scDesc.header.pNext = &verDesc.header;
        scDesc.physicalDevice = g_fsrPhysDev;
        scDesc.device = dev;
        scDesc.swapchain = &newSc;
        scDesc.allocator = nullptr;
        scDesc.createInfo = ci;
        scDesc.gameQueue         = { g_graphicsQueue, g_graphicsFam, ffxGameQueueSubmit };
        scDesc.asyncComputeQueue = { compQ, compFam, ffxComputeQueueSubmit };
        scDesc.presentQueue      = { presQ, presFam, ffxPresentQueueSubmit };
        scDesc.imageAcquireQueue = { acqQ, acqFam, nullptr };

        ffxReturnCode_t rc = g_ffxCreateContext(&g_fgSwapchainContext, &scDesc.header, nullptr);
        if ((rc != FFX_API_RETURN_OK || newSc == VK_NULL_HANDLE) && acqQ != VK_NULL_HANDLE) {
            // Retry with null imageAcquireQueue (verified rc=0 on RX 9070 XT)
            scDesc.imageAcquireQueue = { VK_NULL_HANDLE, 0, nullptr };
            newSc = VK_NULL_HANDLE;
            g_fgSwapchainContext = nullptr;
            rc = g_ffxCreateContext(&g_fgSwapchainContext, &scDesc.header, nullptr);
        }
        g_fgLastRc = static_cast<int32_t>(rc);
        if (rc == FFX_API_RETURN_OK && newSc != VK_NULL_HANDLE) {
            g_fgFuncs.header.type = FFX_API_QUERY_DESC_TYPE_FGSWAPCHAIN_FUNCTIONS_VK;
            ffxReturnCode_t qrc = g_ffxQuery(&g_fgSwapchainContext, &g_fgFuncs.header);
            if (qrc == FFX_API_RETURN_OK &&
                g_fgFuncs.pOutGetSwapchainImagesKHR &&
                g_fgFuncs.pOutAcquireNextImageKHR &&
                g_fgFuncs.pOutQueuePresentKHR) {

                // Start with hybrid spin OFF so Title Screen / Vanilla (no shaders) idles at minimum power;
                // ensureFgContext() enables hybrid spin automatically when FG interpolation activates.
                if (g_ffxConfigure) {
                    FfxApiSwapchainFramePacingTuning tuning{};
                    tuning.safetyMarginInMs = 0.6f;
                    tuning.varianceFactor = 0.5f;
                    tuning.allowHybridSpin = false;
                    tuning.hybridSpinTime = 0;
                    tuning.allowWaitForSingleObjectOnFence = false;

                    ffxConfigureDescFrameGenerationSwapChainKeyValueVK kv{};
                    kv.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_KEYVALUE_VK;
                    kv.key = FFX_API_CONFIGURE_FG_SWAPCHAIN_KEY_FRAMEPACINGTUNING;
                    kv.ptr = &tuning;
                    g_ffxConfigure(&g_fgSwapchainContext, &kv.header);
                }

                g_fgSwapchain = newSc;
                g_lastFgSwapchainHandle = newSc;
                g_fgSwapchainW = ci.imageExtent.width;
                g_fgSwapchainH = ci.imageExtent.height;
                g_fgBackBufferVkFmt = ci.imageFormat;
                g_fgSwapchainActive.store(true);
                *pOutSwapchain = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(newSc));
                std::fprintf(stderr, "[RDNA4Boost] AMD FSR 4.0.2 Frame Generation Swapchain ACTIVE (%ux%u, fmt=%d, compFam=%u, presFam=%u, sync=MUTEX)\n",
                             g_fgSwapchainW, g_fgSwapchainH, static_cast<int>(g_fgBackBufferVkFmt), compFam, presFam);
                return VK_SUCCESS;
            } else {
                g_ffxDestroyContext(&g_fgSwapchainContext, nullptr);
                g_fgSwapchainContext = nullptr;
            }
        } else {
            std::fprintf(stderr, "[RDNA4Boost] FFX FG Swapchain create returned rc=%u, falling back to standard VkSwapchainKHR\n", rc);
        }
    }

    // Standard Vulkan swapchain fallback (never crashes MC)
    if (!g_vk.CreateSwapchainKHR) return VK_ERROR_EXTENSION_NOT_PRESENT;
    VkSwapchainKHR stdSc = VK_NULL_HANDLE;
    VkResult vr = g_vk.CreateSwapchainKHR(dev, origCi, nullptr, &stdSc);
    if (vr == VK_SUCCESS) {
        *pOutSwapchain = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(stdSc));
    }
    return static_cast<int32_t>(vr);
}

RDNA4_API void rdna4_fg_destroy_swapchain(uint64_t vkDeviceHandle, uint64_t swapchainHandle) {
    if (!vkDeviceHandle || !swapchainHandle) return;
    std::lock_guard<std::mutex> lock(g_mutex);
    VkDevice dev = reinterpret_cast<VkDevice>(static_cast<uintptr_t>(vkDeviceHandle));
    VkSwapchainKHR sc = reinterpret_cast<VkSwapchainKHR>(static_cast<uintptr_t>(swapchainHandle));

    if (g_fgSwapchainActive.load() && sc == g_fgSwapchain) {
        drainFgPresentsLocked();
        safeDeviceWaitIdle(dev);

        auto destroyFn = g_fgFuncs.pOutDestroySwapchainFFXAPI;
        if (g_fgContext && g_ffxDestroyContext) {
            g_ffxDestroyContext(&g_fgContext, nullptr);
            g_fgContext = nullptr;
        }
        if (g_fgSwapchainContext && g_ffxDestroyContext) {
            g_ffxDestroyContext(&g_fgSwapchainContext, nullptr);
            g_fgSwapchainContext = nullptr;
        }
        if (destroyFn) {
            destroyFn(dev, sc, nullptr, sc);
        }
        g_fgSwapchain = VK_NULL_HANDLE;
        g_fgSwapchainW = g_fgSwapchainH = 0;
        g_fgSwapchainActive.store(false);
        g_fgEnabledNow.store(false);
        g_fgPreparedThisFrame.store(false);
        std::memset(&g_fgFuncs, 0, sizeof(g_fgFuncs));
        return;
    }

    // Never pass an already-destroyed FFX swapchain handle to raw vkDestroySwapchainKHR (crashes RTSS/amdvlk64)!
    if (sc == g_lastFgSwapchainHandle) {
        return;
    }

    if (g_vk.DestroySwapchainKHR) {
        g_vk.DestroySwapchainKHR(dev, sc, nullptr);
    }
}

RDNA4_API int32_t rdna4_fg_get_swapchain_images(uint64_t vkDeviceHandle, uint64_t swapchainHandle, uint32_t* pImageCount, uint64_t* pImages) {
    VkDevice dev = reinterpret_cast<VkDevice>(static_cast<uintptr_t>(vkDeviceHandle));
    VkSwapchainKHR sc = reinterpret_cast<VkSwapchainKHR>(static_cast<uintptr_t>(swapchainHandle));
    VkImage* imgs = reinterpret_cast<VkImage*>(pImages);

    if (g_fgSwapchainActive.load() && sc == g_fgSwapchain && g_fgFuncs.pOutGetSwapchainImagesKHR) {
        return static_cast<int32_t>(g_fgFuncs.pOutGetSwapchainImagesKHR(dev, sc, pImageCount, imgs));
    }
    if (sc == g_lastFgSwapchainHandle) {
        return VK_ERROR_OUT_OF_DATE_KHR;
    }
    if (g_vk.GetSwapchainImagesKHR) {
        return static_cast<int32_t>(g_vk.GetSwapchainImagesKHR(dev, sc, pImageCount, imgs));
    }
    return VK_ERROR_EXTENSION_NOT_PRESENT;
}

RDNA4_API int32_t rdna4_fg_acquire_next_image(uint64_t vkDeviceHandle, uint64_t swapchainHandle,
                                              uint64_t timeout, uint64_t semaphore, uint64_t fence, uint32_t* pImageIndex) {
    VkDevice dev = reinterpret_cast<VkDevice>(static_cast<uintptr_t>(vkDeviceHandle));
    VkSwapchainKHR sc = reinterpret_cast<VkSwapchainKHR>(static_cast<uintptr_t>(swapchainHandle));
    VkSemaphore sem = reinterpret_cast<VkSemaphore>(static_cast<uintptr_t>(semaphore));
    VkFence fnc = reinterpret_cast<VkFence>(static_cast<uintptr_t>(fence));

    if (g_fgSwapchainActive.load() && sc == g_fgSwapchain && g_fgFuncs.pOutAcquireNextImageKHR) {
        return static_cast<int32_t>(g_fgFuncs.pOutAcquireNextImageKHR(dev, sc, timeout, sem, fnc, pImageIndex));
    }
    if (sc == g_lastFgSwapchainHandle) {
        return VK_ERROR_OUT_OF_DATE_KHR;
    }
    if (g_vk.AcquireNextImageKHR) {
        return static_cast<int32_t>(g_vk.AcquireNextImageKHR(dev, sc, timeout, sem, fnc, pImageIndex));
    }
    return VK_ERROR_EXTENSION_NOT_PRESENT;
}

RDNA4_API int32_t rdna4_fg_queue_present(uint64_t vkQueueHandle, const void* pPresentInfoVoid) {
    VkQueue q = reinterpret_cast<VkQueue>(static_cast<uintptr_t>(vkQueueHandle));
    const auto* pi = reinterpret_cast<const VkPresentInfoKHR*>(pPresentInfoVoid);

    if (g_fgSwapchainActive.load() && g_fgFuncs.pOutQueuePresentKHR) {
        // Safety: if this frame was a Title Screen / Pause / Loading screen where renderLevel() didn't run PrepareV2,
        // disable FG cleanly before presenting so there is zero stale frame artifact!
        if (!g_fgPreparedThisFrame.exchange(false) && g_fgEnabledNow.load() && g_fgContext && g_ffxConfigure) {
            std::lock_guard<std::mutex> lock(g_mutex);
            ffxConfigureDescFrameGeneration fgCfg{};
            fgCfg.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
            fgCfg.swapChain = reinterpret_cast<void*>(g_fgSwapchain);
            fgCfg.frameGenerationEnabled = false;
            fgCfg.frameID = ++g_fgFrameId;
            g_ffxConfigure(&g_fgContext, &fgCfg.header);
            g_fgEnabledNow.store(false);
        }
        return static_cast<int32_t>(g_fgFuncs.pOutQueuePresentKHR(q, pi));
    }
    if (pi && pi->swapchainCount > 0 && pi->pSwapchains && pi->pSwapchains[0] == g_lastFgSwapchainHandle) {
        return VK_ERROR_OUT_OF_DATE_KHR;
    }
    if (g_vk.QueuePresentKHR) {
        return static_cast<int32_t>(g_vk.QueuePresentKHR(q, pi));
    }
    return VK_ERROR_EXTENSION_NOT_PRESENT;
}

RDNA4_API uint64_t rdna4_fg_get_present_count(void) {
    if (g_fgSwapchainActive.load() && g_fgSwapchain != VK_NULL_HANDLE && g_fgFuncs.pOutGetLastPresentCountFFXAPI) {
        return g_fgFuncs.pOutGetLastPresentCountFFXAPI(g_fgSwapchain);
    }
    return 0;
}

RDNA4_API int32_t rdna4_fg_is_swapchain_active(void) {
    return g_fgSwapchainActive.load() ? 1 : 0;
}

RDNA4_API int32_t rdna4_fg_get_status(char* outVersionBuf, uint32_t bufLen, int32_t* outLastRc) {
    std::lock_guard<std::mutex> lock(g_mutex);
    safeCopyStr(outVersionBuf, bufLen, g_activeFgVersion.c_str());
    if (outLastRc) *outLastRc = g_fgLastRc;
    return g_fgEnabledNow.load() ? 2 : (g_fgSwapchainActive.load() ? 1 : 0);
}

RDNA4_API void rdna4_shutdown(void) {
    std::lock_guard<std::mutex> lock(g_mutex);
    // IMPORTANT: Fabric fires CLIENT_STOPPING BEFORE Minecraft finishes rendering the
    // "Saving world..." progress screen and BEFORE VulkanGpuSurface.close() calls destroySwapchain()!
    // Therefore: ONLY disable FG interpolation here and let rdna4_fg_destroy_swapchain()
    // cleanly tear down g_fgContext + g_fgSwapchainContext + VkSwapchainKHR when VulkanGpuSurface closes!
    drainFgPresentsLocked();
    safeDeviceWaitIdle(g_fsrDevice);
    if (g_fsrContext && g_ffxDestroyContext) {
        g_ffxDestroyContext(&g_fsrContext, nullptr);
        g_fsrContext = nullptr;
    }
    destroyFsr4VkResources();
    g_antiLagDevice = VK_NULL_HANDLE;
    g_vkAntiLagUpdateAMD = nullptr;

    if (g_dxgiAdapter3) {
        g_dxgiAdapter3->Release();
        g_dxgiAdapter3 = nullptr;
    }
    if (g_adlCtx && g_adl2Destroy) {
        g_adl2Destroy(g_adlCtx);
        g_adlCtx = nullptr;
        g_adlAdapterIdx = -1;
    }
    if (g_standaloneDevice != VK_NULL_HANDLE && g_ownedProbeInstance != VK_NULL_HANDLE) {
        auto pfnDestroyDev = loadInstanceProc<PFN_vkDestroyDevice>(g_ownedProbeInstance, "vkDestroyDevice");
        if (pfnDestroyDev) pfnDestroyDev(g_standaloneDevice, nullptr);
        g_standaloneDevice = VK_NULL_HANDLE;
    }
    if (g_ownedProbeInstance != VK_NULL_HANDLE) {
        auto pfnDestroyInst = loadInstanceProc<PFN_vkDestroyInstance>(g_ownedProbeInstance, "vkDestroyInstance");
        if (pfnDestroyInst) pfnDestroyInst(g_ownedProbeInstance, nullptr);
        g_ownedProbeInstance = VK_NULL_HANDLE;
    }
    g_probeInstance = VK_NULL_HANDLE;
    g_timestampBits = 0;
    g_adlTriedInit = false;
    g_probePhysDev = VK_NULL_HANDLE;
}

} // extern "C"
