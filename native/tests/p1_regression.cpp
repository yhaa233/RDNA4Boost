#include "../src/rdna4_amd_core.cpp"
#include <cassert>

static uint32_t resets;
static VkResult ready = VK_NOT_READY;
static VKAPI_ATTR VkResult VKAPI_CALL poll(VkDevice, VkQueryPool, uint32_t first, uint32_t n,
        size_t, void* data, VkDeviceSize, VkQueryResultFlags flags) {
    assert(first == 0 && n == 2 && !(flags & VK_QUERY_RESULT_WAIT_BIT));
    auto ticks = static_cast<uint64_t*>(data);
    ticks[0] = (1ULL << 36) - 1000000;
    ticks[1] = 1000000;
    return ready;
}
static VKAPI_ATTR void VKAPI_CALL reset(VkDevice, VkQueryPool, uint32_t, uint32_t n) {
    assert(n == 2);
    ++resets;
}
static VKAPI_ATTR void VKAPI_CALL stamp(VkCommandBuffer, VkPipelineStageFlagBits, VkQueryPool, uint32_t) {}
static VKAPI_ATTR void VKAPI_CALL unsupported(VkPhysicalDevice, VkPhysicalDeviceFeatures2*) {}
static unsigned markers;
static VKAPI_ATTR void VKAPI_CALL checkMarker(VkDevice, const VkAntiLagDataAMD* data) {
    const auto& marker = *data->pPresentationInfo;
    assert(marker.frameIndex == markers / 2 + 1);
    assert(marker.stage == ((markers & 1) ? VK_ANTI_LAG_STAGE_PRESENT_AMD : VK_ANTI_LAG_STAGE_INPUT_AMD));
    assert(data->mode == (markers < 2 ? VK_ANTI_LAG_MODE_ON_AMD : VK_ANTI_LAG_MODE_OFF_AMD));
    assert(data->maxFPS == (markers < 2 ? 144 : 0));
    ++markers;
}

int main(int argc, char** argv) {
    assert(argc == 2);
    rdna4::AntiLagFrame lag;
    lag.mark(checkMarker, nullptr, true, false, 1, 144, false);
    lag.mark(checkMarker, nullptr, true, true, 1, 144, true);
    lag.mark(checkMarker, nullptr, true, false, 2, 144, true);
    lag.mark(checkMarker, nullptr, true, true, 2, 144, false);
    lag.mark(checkMarker, nullptr, true, true, 3, 144, false);
    assert(markers == 4);
    std::puts("[P1] paired frame markers, FG transition and FPS limit PASSED");
    rdna4::Features features;
    features.query(nullptr, unsupported, true, true);
    assert(!features.storage.pNext && !features.lag.antiLag && !features.matrix.cooperativeMatrix);
    rdna4::Adapter adapter;
    adapter.id.deviceLUIDValid = VK_TRUE;
    uint8_t other[VK_LUID_SIZE]{1};
    assert(!adapter.matches(other, adapter.id.deviceUUID));
    assert(adapter.matches(adapter.id.deviceLUID, nullptr));
    adapter.id.deviceLUIDValid = VK_FALSE;
    assert(!adapter.matches(other, nullptr) && adapter.matches(nullptr, adapter.id.deviceUUID));
    std::puts("[P1] unsupported features and mismatched adapter rejection PASSED");

    g_vk.GetQueryPoolResults = poll;
    g_vk.ResetQueryPool = reset;
    g_vk.CmdWriteTimestamp = stamp;
    g_timestampBits = 36;
    g_timestampPeriodNs = 1.5f;
    g_res.tsPool = reinterpret_cast<VkQueryPool>(1);
    g_res.tsHasData[0] = true;
    assert(beginGpuTimer(nullptr) == UINT32_MAX && resets == 0 && g_res.lastGpuMs == 0);
    for (unsigned i = 1; i < g_res.timerSlots; ++i) assert(beginGpuTimer(nullptr) == i);
    ready = VK_SUCCESS;
    assert(beginGpuTimer(nullptr) == 0 && resets == g_res.timerSlots && g_res.lastGpuMs == 3.0f);
    g_res.tsPool = nullptr;
    g_res.tsHasData[0] = false;
    std::puts("[P1] nonblocking timestamp ring, 36-bit wrap and timer period PASSED");

    Rdna4GpuInfo info{};
    assert(rdna4_probe_amd_gpu(&info) == 0);
    auto inst = g_probeInstance;
    auto gpu = g_probePhysDev;
    auto getQueues = loadInstanceProc<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(inst, "vkGetPhysicalDeviceQueueFamilyProperties");
    uint32_t n = 0;
    getQueues(gpu, &n, nullptr);
    std::vector<VkQueueFamilyProperties> families(n);
    getQueues(gpu, &n, families.data());
    uint32_t family = 0;
    while (family < n && !(families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT)) ++family;
    assert(family < n);
    assert(rdna4_bind_render_gpu(uint64_t(inst), uint64_t(gpu), n) < 0);
    assert(rdna4_bind_render_gpu(uint64_t(inst), uint64_t(gpu), family) == 0);
    assert(g_timestampBits == families[family].timestampValidBits && g_timestampPeriodNs > 0);
    assert(rdna4_fsr4_load_sdk(argv[1]) == 0);
    char version[256]{};
    assert(rdna4_fsr4_init_standalone_probe(version, sizeof(version)) == 0);
    assert(rdna4_fsr4_attach_device(uint64_t(gpu), uint64_t(g_standaloneDevice), version, sizeof(version)) == 0);
    if (info.hasAntiLag2) {
        assert(rdna4_antilag_attach(uint64_t(g_standaloneDevice)) == 0);
        for (uint32_t stage : {0u, 1u}) assert(rdna4_antilag_update(1, stage, 1, 0) == 0);
        for (uint32_t stage : {0u, 1u}) assert(rdna4_antilag_update(0, stage, 2, 144) == 0);
        std::puts("[P1] AMD Anti-Lag INPUT/PRESENT on Vulkan device PASSED");
    }
    std::printf("[P1] %s, family %u, timestamp bits %u, period %.3f ns\n",
                info.deviceName, family, g_timestampBits, g_timestampPeriodNs);
    rdna4_shutdown();
    return 0;
}
