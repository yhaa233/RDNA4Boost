#include "rdna4_internal.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace rdna4::vkdirect {

namespace {

// Anti-Lag 2 attached to Minecraft's VkDevice
VkDevice g_antiLagDevice = VK_NULL_HANDLE;
PFN_vkAntiLagUpdateAMD g_vkAntiLagUpdateAMD = nullptr;
AntiLagFrame g_antiLagFrame;

// Attached Vulkan handles for FSR 4 + FG
VkPhysicalDevice g_fsrPhysDev = VK_NULL_HANDLE;
VkDevice g_fsrDevice = VK_NULL_HANDLE;
VkDevice g_standaloneDevice = VK_NULL_HANDLE;

// FSR 4.1.2 Upscaler context
ffxContext g_fsrContext = nullptr;
uint32_t g_ctxRenderW = 0, g_ctxRenderH = 0, g_ctxUpscaleW = 0, g_ctxUpscaleH = 0, g_ctxFlags = 0;
uint64_t g_ctxVersionId = 0;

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

VkQueue  g_fgBoundGameQueue    = VK_NULL_HANDLE;
VkQueue  g_fgBoundComputeQueue = VK_NULL_HANDLE;
VkQueue  g_fgBoundPresentQueue = VK_NULL_HANDLE;

// Leaf per-queue mutexes: NEVER held while calling into FFX API or acquiring g_mutex.
std::mutex g_gfxQueueMutex;
std::mutex g_computeQueueMutex;
std::mutex g_presentQueueMutex;

ffxContext g_fgSwapchainContext = nullptr;
ffxContext g_fgContext = nullptr;
VkSwapchainKHR g_fgSwapchain = VK_NULL_HANDLE;
VkSwapchainKHR g_lastFgSwapchainHandle = VK_NULL_HANDLE;
uint32_t g_fgSwapchainW = 0, g_fgSwapchainH = 0;
uint32_t g_fgDisplayW = 0, g_fgDisplayH = 0;
uint32_t g_fgFlags = 0;
VkFormat g_fgBackBufferVkFmt = VK_FORMAT_B8G8R8A8_UNORM;
uint32_t g_fgMaxRenderW = 0, g_fgMaxRenderH = 0;
ffxQueryDescSwapchainReplacementFunctionsVK g_fgFuncs{};
std::atomic<bool> g_fgSwapchainActive{false};
std::atomic<bool> g_fgPreparedThisFrame{false};
std::atomic<bool> g_fgEnabledNow{false};
std::atomic<bool> g_fgResetThisFrame{true};
uint64_t g_fgFrameId = 0;
int32_t  g_fgLastRc = -1;

struct VkDevFuncs {
    PFN_vkDeviceWaitIdle             DeviceWaitIdle = nullptr;
    PFN_vkQueueSubmit                QueueSubmit = nullptr;
    PFN_vkQueueSubmit2KHR            QueueSubmit2KHR = nullptr;
    PFN_vkQueueWaitIdle              QueueWaitIdle = nullptr;
    PFN_vkCreateImage                CreateImage = nullptr;
    PFN_vkDestroyImage               DestroyImage = nullptr;
    PFN_vkGetImageMemoryRequirements GetImageMemoryRequirements = nullptr;
    PFN_vkAllocateMemory             AllocateMemory = nullptr;
    PFN_vkFreeMemory                 FreeMemory = nullptr;
    PFN_vkBindImageMemory            BindImageMemory = nullptr;
    PFN_vkCreateImageView            CreateImageView = nullptr;
    PFN_vkDestroyImageView           DestroyImageView = nullptr;
    PFN_vkCreateSampler              CreateSampler = nullptr;
    PFN_vkDestroySampler             DestroySampler = nullptr;
    PFN_vkCreateShaderModule         CreateShaderModule = nullptr;
    PFN_vkDestroyShaderModule        DestroyShaderModule = nullptr;
    PFN_vkCreateDescriptorSetLayout  CreateDescriptorSetLayout = nullptr;
    PFN_vkDestroyDescriptorSetLayout DestroyDescriptorSetLayout = nullptr;
    PFN_vkCreatePipelineLayout       CreatePipelineLayout = nullptr;
    PFN_vkDestroyPipelineLayout      DestroyPipelineLayout = nullptr;
    PFN_vkCreateComputePipelines     CreateComputePipelines = nullptr;
    PFN_vkDestroyPipeline            DestroyPipeline = nullptr;
    PFN_vkCreateDescriptorPool       CreateDescriptorPool = nullptr;
    PFN_vkDestroyDescriptorPool      DestroyDescriptorPool = nullptr;
    PFN_vkAllocateDescriptorSets     AllocateDescriptorSets = nullptr;
    PFN_vkUpdateDescriptorSets       UpdateDescriptorSets = nullptr;
    PFN_vkCreateQueryPool            CreateQueryPool = nullptr;
    PFN_vkDestroyQueryPool           DestroyQueryPool = nullptr;
    PFN_vkGetQueryPoolResults        GetQueryPoolResults = nullptr;
    PFN_vkCmdPipelineBarrier         CmdPipelineBarrier = nullptr;
    PFN_vkCmdBindPipeline            CmdBindPipeline = nullptr;
    PFN_vkCmdBindDescriptorSets      CmdBindDescriptorSets = nullptr;
    PFN_vkCmdPushConstants           CmdPushConstants = nullptr;
    PFN_vkCmdDispatch                CmdDispatch = nullptr;
    PFN_vkCmdCopyImage               CmdCopyImage = nullptr;
    PFN_vkCmdBlitImage               CmdBlitImage = nullptr;
    PFN_vkResetQueryPool             ResetQueryPool = nullptr;
    PFN_vkCmdWriteTimestamp          CmdWriteTimestamp = nullptr;
    PFN_vkCreateSwapchainKHR         CreateSwapchainKHR = nullptr;
    PFN_vkDestroySwapchainKHR        DestroySwapchainKHR = nullptr;
    PFN_vkGetSwapchainImagesKHR      GetSwapchainImagesKHR = nullptr;
    PFN_vkAcquireNextImageKHR        AcquireNextImageKHR = nullptr;
    PFN_vkQueuePresentKHR            QueuePresentKHR = nullptr;
    bool loaded = false;
} g_vk;

struct Fsr4VkResources {
    uint32_t renderW = 0;
    uint32_t renderH = 0;
    uint32_t upscaleW = 0;
    uint32_t upscaleH = 0;
    uint32_t hudlessW = 0;
    uint32_t hudlessH = 0;

    VkImage mvImage = VK_NULL_HANDLE;
    VkDeviceMemory mvMem = VK_NULL_HANDLE;
    VkImageView mvView = VK_NULL_HANDLE;

    VkImage outImage = VK_NULL_HANDLE;
    VkDeviceMemory outMem = VK_NULL_HANDLE;
    VkImageView outView = VK_NULL_HANDLE;

    VkImage fgMvImage = VK_NULL_HANDLE;
    VkDeviceMemory fgMvMem = VK_NULL_HANDLE;
    VkImageView fgMvView = VK_NULL_HANDLE;

    VkImage fgDepthImage = VK_NULL_HANDLE;
    VkDeviceMemory fgDepthMem = VK_NULL_HANDLE;
    VkImageView fgDepthView = VK_NULL_HANDLE;

    static constexpr uint32_t kHudlessRing = 3;
    VkImage fgHudlessImage[kHudlessRing] = {};
    VkDeviceMemory fgHudlessMem[kHudlessRing] = {};
    VkImageView fgHudlessView[kHudlessRing] = {};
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
    uint32_t memType = findDeviceLocalMemoryType(g_probePhysDev, g_vkGetPhysDevMemProps, req.memoryTypeBits);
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

std::mutex& mutexForQueue(VkQueue) {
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

void destroyFsr4VkResourcesLocked() {
    if (!g_fsrDevice || !g_vk.loaded) return;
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

bool ensureFsr4VkResourcesLocked(uint32_t renderW, uint32_t renderH, uint32_t upscaleW, uint32_t upscaleH, uint32_t hudlessW, uint32_t hudlessH) {
    if (!g_fsrDevice || !g_vk.loaded) return false;
    VkFormat hudlessFmt = (g_fgBackBufferVkFmt == VK_FORMAT_B8G8R8A8_UNORM || g_fgBackBufferVkFmt == VK_FORMAT_R8G8B8A8_UNORM)
        ? g_fgBackBufferVkFmt : VK_FORMAT_R8G8B8A8_UNORM;
    if (g_res.mvImage && g_res.outImage && g_res.fgHudlessImage[0] && g_res.mvPipeline &&
        g_res.renderW == renderW && g_res.renderH == renderH &&
        g_res.upscaleW == upscaleW && g_res.upscaleH == upscaleH &&
        g_res.hudlessW == hudlessW && g_res.hudlessH == hudlessH &&
        g_res.fgHudlessFmt == hudlessFmt) {
        return true;
    }

    destroyFsr4VkResourcesLocked();

    auto allocationFailed = [&]() {
        destroyFsr4VkResourcesLocked();
        return false;
    };

    if (!createDeviceImage(g_fsrDevice, renderW, renderH, VK_FORMAT_R16G16_SFLOAT,
                           VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                           VK_IMAGE_ASPECT_COLOR_BIT, &g_res.mvImage, &g_res.mvMem, &g_res.mvView)) {
        return allocationFailed();
    }
    if (!createDeviceImage(g_fsrDevice, upscaleW, upscaleH, VK_FORMAT_R8G8B8A8_UNORM,
                           VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                           VK_IMAGE_ASPECT_COLOR_BIT, &g_res.outImage, &g_res.outMem, &g_res.outView)) {
        return allocationFailed();
    }
    if (!createDeviceImage(g_fsrDevice, renderW, renderH, VK_FORMAT_R16G16_SFLOAT,
                           VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                           VK_IMAGE_ASPECT_COLOR_BIT, &g_res.fgMvImage, &g_res.fgMvMem, &g_res.fgMvView)) {
        return allocationFailed();
    }
    if (!createDeviceImage(g_fsrDevice, renderW, renderH, VK_FORMAT_R32_SFLOAT,
                           VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                           VK_IMAGE_ASPECT_COLOR_BIT, &g_res.fgDepthImage, &g_res.fgDepthMem, &g_res.fgDepthView)) {
        return allocationFailed();
    }
    for (uint32_t i = 0; i < Fsr4VkResources::kHudlessRing; ++i) {
        if (!createDeviceImage(g_fsrDevice, hudlessW, hudlessH, hudlessFmt,
                               VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                               VK_IMAGE_ASPECT_COLOR_BIT, &g_res.fgHudlessImage[i], &g_res.fgHudlessMem[i], &g_res.fgHudlessView[i])) {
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
    if (g_vk.CreateSampler(g_fsrDevice, &sci, nullptr, &g_res.nearestSampler) != VK_SUCCESS) return allocationFailed();

    if (g_timestampBits && g_vk.CreateQueryPool && g_vk.GetQueryPoolResults && g_vk.ResetQueryPool && g_vk.CmdWriteTimestamp) {
        VkQueryPoolCreateInfo qpci{};
        qpci.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
        qpci.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qpci.queryCount = 2 * g_res.timerSlots;
        if (g_vk.CreateQueryPool(g_fsrDevice, &qpci, nullptr, &g_res.tsPool) != VK_SUCCESS) g_res.tsPool = VK_NULL_HANDLE;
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
        if (g_vk.CreateDescriptorSetLayout(g_fsrDevice, &dslci, nullptr, &g_res.descSetLayout) != VK_SUCCESS) return allocationFailed();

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
        if (g_vk.CreateShaderModule(g_fsrDevice, &smci, nullptr, &mod) != VK_SUCCESS) return allocationFailed();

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

        VkDescriptorPoolSize poolSizes[2]{};
        poolSizes[0] = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 };
        poolSizes[1] = { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 3 };
        VkDescriptorPoolCreateInfo dpci{};
        dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        dpci.maxSets = 1;
        dpci.poolSizeCount = 2;
        dpci.pPoolSizes = poolSizes;
        if (g_vk.CreateDescriptorPool(g_fsrDevice, &dpci, nullptr, &g_res.descPool) != VK_SUCCESS) return allocationFailed();

        VkDescriptorSetAllocateInfo dsai{};
        dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        dsai.descriptorPool = g_res.descPool;
        dsai.descriptorSetCount = 1;
        dsai.pSetLayouts = &g_res.descSetLayout;
        if (g_vk.AllocateDescriptorSets(g_fsrDevice, &dsai, &g_res.descSet) != VK_SUCCESS) return allocationFailed();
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

bool updateMvDescriptorsLocked(VkImage worldDepthImage, VkImage noHandDepthImage) {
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

bool ensureFgContextLocked(uint32_t displayW, uint32_t displayH, uint32_t maxRenderW, uint32_t maxRenderH,
                           VkFormat backBufFmt, uint32_t depthMode) {
    if (!g_ffxCreateContext || !g_fsrPhysDev || !g_fsrDevice) return false;
    uint32_t desiredFlags = FFX_FRAMEGENERATION_ENABLE_ASYNC_WORKLOAD_SUPPORT;
    if (depthMode == RDNA4_DEPTH_REVERSED_Z) desiredFlags |= FFX_FRAMEGENERATION_ENABLE_DEPTH_INVERTED;

    if (g_fgContext && g_fgDisplayW == displayW && g_fgDisplayH == displayH &&
        g_fgMaxRenderW >= maxRenderW && g_fgMaxRenderH >= maxRenderH &&
        g_fgBackBufferVkFmt == backBufFmt && g_fgFlags == desiredFlags) {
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
    g_fgBackBufferVkFmt = backBufFmt;
    g_fgFlags = desiredFlags;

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
    uint32_t timer = g_res.tsCursor;
    bool measure = g_res.tsPool != VK_NULL_HANDLE;
    if (measure) {
        g_res.tsCursor = (timer + 1) % g_res.timerSlots;
        if (g_res.tsHasData[timer]) {
            uint64_t ticks[2]{};
            if (g_vk.GetQueryPoolResults(g_fsrDevice, g_res.tsPool, timer * 2, 2, sizeof(ticks), ticks,
                                         sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
                recordTime(g_res.lastGpuMs, ticks, g_timestampBits, g_timestampPeriodNs);
                g_res.tsHasData[timer] = false;
            } else {
                measure = false;
            }
        }
        if (measure) {
            g_vk.ResetQueryPool(g_fsrDevice, g_res.tsPool, timer * 2, 2);
            g_vk.CmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, g_res.tsPool, timer * 2);
        }
    }
    return measure ? timer : UINT32_MAX;
}

} // anonymous namespace

ffxContext* activeFsrContextPtr() {
    return g_fsrContext ? &g_fsrContext : nullptr;
}

int32_t antiLagUpdate(uint32_t enabled, uint32_t stageIsPresent, uint64_t frameIndex, uint32_t maxFps) {
    if (!g_antiLagDevice || !g_vkAntiLagUpdateAMD) return -1;
    g_antiLagFrame.mark(g_vkAntiLagUpdateAMD, g_antiLagDevice, enabled != 0, stageIsPresent != 0,
                        frameIndex, maxFps, g_fgEnabledNow.load());
    return 0;
}

float getLastGpuMs() {
    return g_res.lastGpuMs;
}

void destroyFsrContextLocked() {
    drainFgPresentsLocked();
    safeDeviceWaitIdle(g_fsrDevice);
    if (g_fsrContext && g_ffxDestroyContext) {
        g_ffxDestroyContext(&g_fsrContext, nullptr);
        g_fsrContext = nullptr;
    }
    destroyFsr4VkResourcesLocked();
    g_ctxRenderW = g_ctxRenderH = g_ctxUpscaleW = g_ctxUpscaleH = g_ctxFlags = 0;
    g_ctxVersionId = 0;
    g_res.lastGpuMs = 0.0f;
}

uint64_t fgGetPresentCount() {
    if (g_fgSwapchainActive.load() && g_fgSwapchain != VK_NULL_HANDLE && g_fgFuncs.pOutGetLastPresentCountFFXAPI) {
        return g_fgFuncs.pOutGetLastPresentCountFFXAPI(g_fgSwapchain);
    }
    return 0;
}

int32_t fgIsSwapchainActive() {
    return g_fgSwapchainActive.load() ? 1 : 0;
}

int32_t fgGetStatusLocked(char* outVersionBuf, uint32_t bufLen, int32_t* outLastRc) {
    safeCopyStr(outVersionBuf, bufLen, g_activeFgVersion.c_str());
    if (outLastRc) *outLastRc = g_fgLastRc;
    return g_fgEnabledNow.load() ? 2 : (g_fgSwapchainActive.load() ? 1 : 0);
}

void onMvSpirvUpdatedLocked() {
    if (g_fsrDevice && g_res.mvPipeline) {
        destroyFsr4VkResourcesLocked();
    }
}

void shutdownLocked() {
    drainFgPresentsLocked();
    safeDeviceWaitIdle(g_fsrDevice);
    if (g_fsrContext && g_ffxDestroyContext) {
        g_ffxDestroyContext(&g_fsrContext, nullptr);
        g_fsrContext = nullptr;
    }
    destroyFsr4VkResourcesLocked();
    g_antiLagDevice = VK_NULL_HANDLE;
    g_vkAntiLagUpdateAMD = nullptr;

    if (g_standaloneDevice != VK_NULL_HANDLE && g_ownedProbeInstance != VK_NULL_HANDLE) {
        auto pfnDestroyDev = loadInstanceProc<PFN_vkDestroyDevice>(g_ownedProbeInstance, "vkDestroyDevice");
        if (pfnDestroyDev) pfnDestroyDev(g_standaloneDevice, nullptr);
        g_standaloneDevice = VK_NULL_HANDLE;
    }
    g_fsrPhysDev = VK_NULL_HANDLE;
    g_fsrDevice = VK_NULL_HANDLE;
}

} // namespace rdna4::vkdirect

extern "C" {

using namespace rdna4;
using namespace rdna4::vkdirect;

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

RDNA4_API int32_t rdna4_fsr4_attach_device(uint64_t vkPhysicalDeviceHandle, uint64_t vkDeviceHandle, char* outVersionBuf, uint32_t bufLen) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!ensureVulkanLoader() || !vkPhysicalDeviceHandle || !vkDeviceHandle) return -1;

    if (!g_amdDeviceId || g_probePhysDev != reinterpret_cast<VkPhysicalDevice>(static_cast<uintptr_t>(vkPhysicalDeviceHandle))) return -4;
    g_fsrPhysDev = g_probePhysDev;
    g_fsrDevice = reinterpret_cast<VkDevice>(static_cast<uintptr_t>(vkDeviceHandle));
    if (!loadVkDeviceFunctions(g_fsrDevice)) return -5;
    g_activeBackend.store(ActiveBackendKind::VkDirect);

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
        Features features;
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

    vkBackend.header.pNext = (g_desiredUpscaleVersionId != 0) ? &ovrDesc.header : &verDesc.header;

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

    bool resOk = ensureFsr4VkResourcesLocked(params->renderWidth, params->renderHeight,
                                             params->upscaleWidth, params->upscaleHeight,
                                             hudlessW, hudlessH);

    bool fsrReady = false;
    if (wantUpscale && resOk && g_ffxDispatch) {
        uint32_t desiredFlags = FFX_UPSCALE_ENABLE_AUTO_EXPOSURE | FFX_UPSCALE_ENABLE_NON_LINEAR_COLORSPACE;
        if (params->depthMode == RDNA4_DEPTH_REVERSED_Z) desiredFlags |= FFX_UPSCALE_ENABLE_DEPTH_INVERTED;

        fsrReady = g_fsrContext &&
                   g_ctxRenderW == params->renderWidth && g_ctxRenderH == params->renderHeight &&
                   g_ctxUpscaleW == params->upscaleWidth && g_ctxUpscaleH == params->upscaleHeight &&
                   g_ctxFlags == desiredFlags &&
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

            vkBackend.header.pNext = (g_desiredUpscaleVersionId != 0) ? &ovrDesc.header : &verDesc.header;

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

    if (resOk && g_res.mvPipeline && g_res.descSet && (fsrReady || wantFg) &&
        updateMvDescriptorsLocked(worldDepth, hasDistinctNoHand ? noHandDepth : VK_NULL_HANDLE)) {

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
        pc.hasNoHandDepth = hasDistinctNoHand ? 1.0f : 0.0f;
        pc.depthMode = params->depthMode;

        g_vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_res.mvPipeline);
        g_vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_res.pipeLayout, 0, 1, &g_res.descSet, 0, nullptr);
        g_vk.CmdPushConstants(cmd, g_res.pipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
        g_vk.CmdDispatch(cmd, (params->renderWidth + 7) / 8, (params->renderHeight + 7) / 8, 1);
        ranMv = true;

        if (hasDistinctNoHand) {
            VkImageMemoryBarrier restoreNoHand = makeBarrier(
                noHandDepth, VK_IMAGE_ASPECT_DEPTH_BIT,
                VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL);
            g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                    0, 0, nullptr, 0, nullptr, 1, &restoreNoHand);
        }
    }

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

    if (wantFg && ranMv && g_fgSwapchain != VK_NULL_HANDLE &&
        ensureFgContextLocked(hudlessW, hudlessH,
                              std::max(hudlessW, params->renderWidth),
                              std::max(hudlessH, params->renderHeight),
                              g_fgBackBufferVkFmt, params->depthMode)) {

        ++g_fgFrameId;
        VkImage curHudless = g_res.fgHudlessImage[g_fgFrameId % Fsr4VkResources::kHudlessRing];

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

        ffxDispatchDescFrameGenerationPrepareV2 fgPrep{};
        fgPrep.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE_V2;
        fgPrep.frameID = g_fgFrameId;
        fgPrep.flags = 0;
        fgPrep.commandList = reinterpret_cast<void*>(cmd);
        fgPrep.renderSize = { params->renderWidth, params->renderHeight };
        fgPrep.jitterOffset = { params->jitterX, -params->jitterY };
        fgPrep.motionVectorScale = { static_cast<float>(params->renderWidth), static_cast<float>(params->renderHeight) };
        fgPrep.frameTimeDelta = std::max(0.1f, params->frameTimeDeltaMs);
        fgPrep.reset = params->resetHistory != 0;
        fgPrep.cameraNear = std::max(0.01f, params->cameraNear);
        fgPrep.cameraFar = std::max(1.0f, params->cameraFar);
        fgPrep.cameraFovAngleVertical = std::max(0.1f, params->cameraFovVerticalRad);
        fgPrep.viewSpaceToMetersFactor = 1.0f;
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

RDNA4_API void rdna4_suspend_idle(void) {
    std::lock_guard<std::mutex> lock(g_mutex);
    drainFgPresentsLocked();
    if (g_fgSwapchainContext && g_ffxConfigure) {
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
    g_fgDisplayW = g_fgDisplayH = g_fgMaxRenderW = g_fgMaxRenderH = g_fgFlags = 0;
    if (g_fsrContext && g_ffxDestroyContext) {
        g_ffxDestroyContext(&g_fsrContext, nullptr);
        g_fsrContext = nullptr;
    }
    destroyFsr4VkResourcesLocked();
    g_ctxRenderW = g_ctxRenderH = g_ctxUpscaleW = g_ctxUpscaleH = g_ctxFlags = 0;
    g_ctxVersionId = 0;
    g_res.lastGpuMs = 0.0f;
}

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

    if (g_ffxCreateContext && g_ffxQuery && g_fsrPhysDev && g_graphicsQueue) {
        VkSwapchainCreateInfoKHR ci = *origCi;
        ci.imageUsage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                         VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        ci.oldSwapchain = VK_NULL_HANDLE;

        VkSwapchainKHR newSc = VK_NULL_HANDLE;

        ffxCreateContextDescFrameGenerationSwapChainVersionVK verDesc{};
        verDesc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_VERSION_VK;
        verDesc.version = FFX_FRAMEGENERATION_SWAPCHAIN_VK_VERSION;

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

    if (sc == g_lastFgSwapchainHandle) return;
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
    if (sc == g_lastFgSwapchainHandle) return VK_ERROR_OUT_OF_DATE_KHR;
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
    if (sc == g_lastFgSwapchainHandle) return VK_ERROR_OUT_OF_DATE_KHR;
    if (g_vk.AcquireNextImageKHR) {
        return static_cast<int32_t>(g_vk.AcquireNextImageKHR(dev, sc, timeout, sem, fnc, pImageIndex));
    }
    return VK_ERROR_EXTENSION_NOT_PRESENT;
}

RDNA4_API int32_t rdna4_fg_queue_present(uint64_t vkQueueHandle, const void* pPresentInfoVoid) {
    VkQueue q = reinterpret_cast<VkQueue>(static_cast<uintptr_t>(vkQueueHandle));
    const auto* pi = reinterpret_cast<const VkPresentInfoKHR*>(pPresentInfoVoid);

    if (g_fgSwapchainActive.load() && g_fgFuncs.pOutQueuePresentKHR) {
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

} // extern "C"
