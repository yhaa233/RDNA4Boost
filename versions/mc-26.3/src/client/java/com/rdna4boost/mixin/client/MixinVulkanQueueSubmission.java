package com.rdna4boost.mixin.client;

import com.rdna4boost.backend.AmdBackendController;
import com.rdna4boost.nativebridge.NativeAmdBridge;
import org.lwjgl.vulkan.KHRSynchronization2;
import org.lwjgl.vulkan.VkQueue;
import org.lwjgl.vulkan.VkSubmitInfo2;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Redirect;

@Mixin(targets = "com.mojang.renderpearl.backend.vulkan.VulkanQueue$Submission", remap = false)
public final class MixinVulkanQueueSubmission {

    @Redirect(
        method = "close",
        at = @At(
            value = "INVOKE",
            target = "Lorg/lwjgl/vulkan/KHRSynchronization2;vkQueueSubmit2KHR(Lorg/lwjgl/vulkan/VkQueue;Lorg/lwjgl/vulkan/VkSubmitInfo2$Buffer;J)I"
        )
    )
    private int rdna4boost$syncQueueSubmit2(VkQueue queue, VkSubmitInfo2.Buffer submits, long fence) {
        if (NativeAmdBridge.isLoaded() && AmdBackendController.isFgSwapchainActive()) {
            return NativeAmdBridge.vkQueueSubmit2(
                queue.address(),
                submits != null ? submits.remaining() : 0,
                submits != null ? submits.address() : 0L,
                fence
            );
        }
        return KHRSynchronization2.vkQueueSubmit2KHR(queue, submits, fence);
    }
}
