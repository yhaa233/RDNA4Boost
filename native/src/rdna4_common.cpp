#include "rdna4_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rdna4 {

std::mutex g_mutex;
std::atomic<ActiveBackendKind> g_activeBackend{ ActiveBackendKind::None };

HMODULE g_vkDll = nullptr;
PFN_vkGetInstanceProcAddr g_vkGetInstanceProcAddr = nullptr;
PFN_vkGetDeviceProcAddr g_vkGetDeviceProcAddr = nullptr;

VkInstance g_probeInstance = VK_NULL_HANDLE;
VkInstance g_ownedProbeInstance = VK_NULL_HANDLE;
VkPhysicalDevice g_probePhysDev = VK_NULL_HANDLE;
uint32_t g_amdDeviceId = 0;
Adapter g_adapter;
float g_timestampPeriodNs = 0.0f;
uint32_t g_timestampBits = 0;
bool g_probeHasMemBudget = false;
PFN_vkGetPhysicalDeviceMemoryProperties2 g_vkGetPhysDevMemProps2 = nullptr;
PFN_vkGetPhysicalDeviceMemoryProperties g_vkGetPhysDevMemProps = nullptr;

HMODULE g_ffxLoaderDll = nullptr;
PfnFfxCreateContext  g_ffxCreateContext = nullptr;
PfnFfxDestroyContext g_ffxDestroyContext = nullptr;
PfnFfxConfigure      g_ffxConfigure = nullptr;
PfnFfxQuery          g_ffxQuery = nullptr;
PfnFfxDispatch       g_ffxDispatch = nullptr;

std::vector<FfxProviderEntry> g_upscaleProviders;
uint64_t g_desiredUpscaleVersionId = 0;
std::string g_activeFsrVersion = "Not Loaded";
std::string g_activeFgVersion = "Not Loaded";
std::vector<uint32_t> g_mvSpirv;

namespace {

// DXGI Adapter3 for exact Windows WDDM process VRAM telemetry
HMODULE g_dxgiDll = nullptr;
IDXGIAdapter3* g_dxgiAdapter3 = nullptr;

// AMD ADL2 Board Power / GPU Usage / Edge Temp / GFX Clock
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

// Windows render thread boost
HMODULE g_avrtDll = nullptr;
HMODULE g_winmmDll = nullptr;
bool g_timerBoosted = false;

void ensureDxgiAdapterLocked() {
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

bool queryDxgiVramMiBLocked(uint64_t* outUsedMiB, uint64_t* outBudgetMiB) {
    ensureDxgiAdapterLocked();
    if (!g_dxgiAdapter3) return false;
    DXGI_QUERY_VIDEO_MEMORY_INFO info{};
    if (FAILED(g_dxgiAdapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info))) return false;
    *outUsedMiB = info.CurrentUsage / (1024ULL * 1024ULL);
    *outBudgetMiB = info.Budget / (1024ULL * 1024ULL);
    return true;
}

bool ensureAdl2Locked() {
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

bool queryAdl2TelemetryLocked(int32_t* outPowerW, int32_t* outUsagePct, int32_t* outEdgeTempC, int32_t* outClockMhz) {
    if (!ensureAdl2Locked()) return false;
    AdlPmLogDataOutput out{};
    out.size = sizeof(out);
    if (g_adl2QueryPm(g_adlCtx, g_adlAdapterIdx, &out) != 0) return false;
    if (outPowerW)    *outPowerW    = out.sensors[73].supported ? out.sensors[73].value : -1;
    if (outUsagePct)  *outUsagePct  = out.sensors[19].supported ? out.sensors[19].value : -1;
    if (outEdgeTempC) *outEdgeTempC = out.sensors[8].supported  ? out.sensors[8].value  : -1;
    if (outClockMhz)  *outClockMhz  = out.sensors[1].supported  ? out.sensors[1].value  : -1;
    return true;
}

} // anonymous namespace

bool ensureVulkanLoader() {
    if (g_vkDll && g_vkGetInstanceProcAddr && g_vkGetDeviceProcAddr) return true;
    g_vkDll = LoadLibraryW(L"vulkan-1.dll");
    if (!g_vkDll) return false;
    g_vkGetInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(
        GetProcAddress(g_vkDll, "vkGetInstanceProcAddr"));
    g_vkGetDeviceProcAddr = reinterpret_cast<PFN_vkGetDeviceProcAddr>(
        GetProcAddress(g_vkDll, "vkGetDeviceProcAddr"));
    return g_vkGetInstanceProcAddr != nullptr && g_vkGetDeviceProcAddr != nullptr;
}

void resetTelemetryAdaptersLocked() {
    if (g_dxgiAdapter3) {
        g_dxgiAdapter3->Release();
        g_dxgiAdapter3 = nullptr;
    }
    if (g_adlCtx && g_adl2Destroy) {
        g_adl2Destroy(g_adlCtx);
        g_adlCtx = nullptr;
    }
    g_adlTriedInit = false;
    g_adlAdapterIdx = -1;
}

bool ensureProbeInstance() {
    if (g_probeInstance != VK_NULL_HANDLE && g_probePhysDev != VK_NULL_HANDLE) return true;
    if (!ensureVulkanLoader()) return false;

    auto pfnCreateInstance = loadInstanceProc<PFN_vkCreateInstance>(VK_NULL_HANDLE, "vkCreateInstance");
    if (!pfnCreateInstance) return false;

    VkApplicationInfo appInfo{};
    appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pApplicationName = "RDNA4Boost";
    appInfo.applicationVersion = VK_MAKE_VERSION(0, 5, 0);
    appInfo.pEngineName = "RDNA4BoostNative";
    appInfo.engineVersion = VK_MAKE_VERSION(0, 5, 0);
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

uint32_t findDeviceLocalMemoryType(VkPhysicalDevice physDev, PFN_vkGetPhysicalDeviceMemoryProperties getMemProps, uint32_t typeBits) {
    if (!physDev || !getMemProps) return UINT32_MAX;
    VkPhysicalDeviceMemoryProperties memProps{};
    getMemProps(physDev, &memProps);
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

int32_t loadFfxSdkLocked(const char* nativeDirUtf8) {
    if (g_ffxLoaderDll && g_ffxCreateContext) return 0;
    if (!nativeDirUtf8 || !nativeDirUtf8[0]) return -1;

    int wlen = MultiByteToWideChar(CP_UTF8, 0, nativeDirUtf8, -1, nullptr, 0);
    if (wlen <= 0) return -2;
    std::wstring wdir(static_cast<size_t>(wlen - 1), L'\0');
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
        g_ffxCreateContext = nullptr;
        g_ffxDestroyContext = nullptr;
        g_ffxConfigure = nullptr;
        g_ffxQuery = nullptr;
        g_ffxDispatch = nullptr;
        g_activeFsrVersion = "Invalid FFX Loader";
        return -4;
    }

    g_activeFsrVersion = "FFX Loader Ready";
    return 0;
}

void ffxDebugCallback(uint32_t type, const wchar_t* message) {
    if (!message) return;
    const char* tag = (type == FFX_API_MESSAGE_TYPE_ERROR) ? "ERROR" : "WARN";
    std::fprintf(stderr, "[RDNA4Boost][FFX-%s] %ls\n", tag, message);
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

    std::vector<uint64_t> ids(static_cast<size_t>(count));
    std::vector<const char*> names(static_cast<size_t>(count));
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

static ffxContext* getActiveFsrContextPtr() {
    auto kind = g_activeBackend.load();
    if (kind == ActiveBackendKind::VkDirect) return vkdirect::activeFsrContextPtr();
    if (kind == ActiveBackendKind::GlVkInterop) return glvk::activeFsrContextPtr();
    return nullptr;
}

} // namespace rdna4

extern "C" {

using namespace rdna4;

RDNA4_API int32_t rdna4_bind_render_gpu(uint64_t instance, uint64_t physical, uint32_t graphicsFamily) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!instance || !physical || !ensureVulkanLoader()) return -1;
    auto inst = reinterpret_cast<VkInstance>(static_cast<uintptr_t>(instance));
    auto gpu = reinterpret_cast<VkPhysicalDevice>(static_cast<uintptr_t>(physical));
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
        resetTelemetryAdaptersLocked();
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
    Features features;
    features.query(g_probePhysDev, getFeatures, outInfo->hasAntiLag2 != 0, outInfo->hasCooperativeMatrix != 0);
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
    if (queryDxgiVramMiBLocked(&dxUsed, &dxBud)) {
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
    return queryDxgiVramMiBLocked(outUsedMiB, outBudgetMiB) ? 0 : -2;
}

RDNA4_API int32_t rdna4_query_gpu_telemetry(int32_t* outPowerWatts, int32_t* outGpuUsagePct,
                                            int32_t* outEdgeTempC, int32_t* outGfxClockMhz) {
    std::lock_guard<std::mutex> lock(g_mutex);
    return queryAdl2TelemetryLocked(outPowerWatts, outGpuUsagePct, outEdgeTempC, outGfxClockMhz) ? 0 : -1;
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

RDNA4_API int32_t rdna4_fsr4_load_sdk(const char* nativeDirUtf8) {
    std::lock_guard<std::mutex> lock(g_mutex);
    return loadFfxSdkLocked(nativeDirUtf8);
}

RDNA4_API int32_t rdna4_fsr4_set_mv_spirv(const void* spirvBytes, uint32_t byteLength) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!spirvBytes || byteLength == 0 || (byteLength % 4) != 0) return -1;
    g_mvSpirv.resize(byteLength / 4);
    std::memcpy(g_mvSpirv.data(), spirvBytes, byteLength);
    vkdirect::onMvSpirvUpdatedLocked();
    glvk::onMvSpirvUpdatedLocked();
    return 0;
}

RDNA4_API int32_t rdna4_glvk_set_mv_spirv(const void* spirvBytes, uint32_t byteLength) {
    return rdna4_fsr4_set_mv_spirv(spirvBytes, byteLength);
}

RDNA4_API int32_t rdna4_fsr4_get_render_resolution(uint32_t displayW, uint32_t displayH, uint32_t qualityMode,
                                                   uint32_t* outRenderW, uint32_t* outRenderH) {
    if (!outRenderW || !outRenderH || displayW == 0 || displayH == 0) return -1;

    // Custom Ultra Quality mode (1.25x, e.g. 2048x1152 -> 2560x1440)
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
        if (g_ffxQuery(getActiveFsrContextPtr(), &q.header) == FFX_API_RETURN_OK &&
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

RDNA4_API int32_t rdna4_fsr4_get_jitter_offset(int32_t frameIndex, uint32_t renderW, uint32_t displayW,
                                               float* outJitterX, float* outJitterY, int32_t* outPhaseCount) {
    if (!outJitterX || !outJitterY || renderW == 0 || displayW == 0) return -1;

    int32_t phaseCount = 8;
    if (g_ffxQuery) {
        ffxQueryDescUpscaleGetJitterPhaseCount qPhase{};
        qPhase.header.type = FFX_API_QUERY_DESC_TYPE_UPSCALE_GETJITTERPHASECOUNT;
        qPhase.renderWidth = renderW;
        qPhase.displayWidth = displayW;
        qPhase.pOutPhaseCount = &phaseCount;
        if (g_ffxQuery(getActiveFsrContextPtr(), &qPhase.header) == FFX_API_RETURN_OK && phaseCount > 0) {
            ffxQueryDescUpscaleGetJitterOffset qOff{};
            qOff.header.type = FFX_API_QUERY_DESC_TYPE_UPSCALE_GETJITTEROFFSET;
            qOff.index = frameIndex % phaseCount;
            qOff.phaseCount = phaseCount;
            qOff.pOutX = outJitterX;
            qOff.pOutY = outJitterY;
            if (g_ffxQuery(getActiveFsrContextPtr(), &qOff.header) == FFX_API_RETURN_OK) {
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

RDNA4_API int32_t rdna4_antilag_update(uint32_t enabled, uint32_t stageIsPresent, uint64_t frameIndex, uint32_t maxFps) {
    auto kind = g_activeBackend.load();
    if (kind == ActiveBackendKind::GlVkInterop) {
        return glvk::antiLagUpdate(enabled, stageIsPresent, frameIndex, maxFps);
    }
    return vkdirect::antiLagUpdate(enabled, stageIsPresent, frameIndex, maxFps);
}

RDNA4_API float rdna4_fsr4_get_last_gpu_ms(void) {
    auto kind = g_activeBackend.load();
    if (kind == ActiveBackendKind::GlVkInterop) return glvk::getLastGpuMs();
    return vkdirect::getLastGpuMs();
}

RDNA4_API void rdna4_fsr4_destroy_context(void) {
    std::lock_guard<std::mutex> lock(g_mutex);
    auto kind = g_activeBackend.load();
    if (kind == ActiveBackendKind::GlVkInterop) {
        glvk::destroyFsrContextLocked();
    } else {
        vkdirect::destroyFsrContextLocked();
    }
}

RDNA4_API uint64_t rdna4_fg_get_present_count(void) {
    auto kind = g_activeBackend.load();
    if (kind == ActiveBackendKind::GlVkInterop) return glvk::fgGetPresentCount();
    return vkdirect::fgGetPresentCount();
}

RDNA4_API int32_t rdna4_fg_is_swapchain_active(void) {
    auto kind = g_activeBackend.load();
    if (kind == ActiveBackendKind::GlVkInterop) return glvk::fgIsSwapchainActive();
    return vkdirect::fgIsSwapchainActive();
}

RDNA4_API int32_t rdna4_fg_get_status(char* outVersionBuf, uint32_t bufLen, int32_t* outLastRc) {
    std::lock_guard<std::mutex> lock(g_mutex);
    auto kind = g_activeBackend.load();
    if (kind == ActiveBackendKind::GlVkInterop) {
        return glvk::fgGetStatusLocked(outVersionBuf, bufLen, outLastRc);
    }
    return vkdirect::fgGetStatusLocked(outVersionBuf, bufLen, outLastRc);
}

RDNA4_API void rdna4_shutdown(void) {
    std::lock_guard<std::mutex> lock(g_mutex);
    vkdirect::shutdownLocked();
    glvk::shutdownLocked();
    g_activeBackend.store(ActiveBackendKind::None);

    resetTelemetryAdaptersLocked();

    if (g_ownedProbeInstance != VK_NULL_HANDLE) {
        auto pfnDestroyInst = loadInstanceProc<PFN_vkDestroyInstance>(g_ownedProbeInstance, "vkDestroyInstance");
        if (pfnDestroyInst) pfnDestroyInst(g_ownedProbeInstance, nullptr);
        g_ownedProbeInstance = VK_NULL_HANDLE;
    }
    g_probeInstance = VK_NULL_HANDLE;
    g_probePhysDev = VK_NULL_HANDLE;
    g_timestampBits = 0;
    g_timestampPeriodNs = 0.0f;
}

} // extern "C"
