// Standalone test only. No Vulkan calls are forwarded to a live queue.
#include "../src/rdna4_amd_core.cpp"

static VkResult submitResult = VK_SUCCESS;
static VKAPI_ATTR VkResult VKAPI_CALL mockSubmit(VkQueue, uint32_t, const VkSubmitInfo2*, VkFence) {
    return submitResult;
}

int main() {
    g_vk.QueueSubmit2KHR = mockSubmit;
    for (VkResult rc : {VK_SUCCESS, VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_DEVICE_LOST}) {
        g_fgPreparedThisFrame.store(true);
        g_fgResetThisFrame.store(false);
        submitResult = rc;
        if (rdna4_vk_queue_submit2(1, 0, nullptr, 0) != rc) return 1;
        if (g_fgPreparedThisFrame.load() != (rc == VK_SUCCESS)) return 2;
        if (g_fgResetThisFrame.load() != (rc != VK_SUCCESS)) return 3;
    }
    g_fgPreparedThisFrame.store(true);
    g_fgResetThisFrame.store(false);
    rdna4_fg_cancel_prepared_frame();
    if (g_fgPreparedThisFrame.load() || !g_fgResetThisFrame.load()) return 4;
    std::puts("[P0] 26.3 submit result, cancellation and FG history reset PASSED");
    return 0;
}
