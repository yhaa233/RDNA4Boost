package com.rdna4boost.mixin.client;

import com.mojang.renderpearl.backend.vulkan.VulkanQueue;
import com.rdna4boost.backend.AmdBackendController;
import com.rdna4boost.nativebridge.NativeAmdBridge;
import org.lwjgl.vulkan.VK12;
import org.lwjgl.vulkan.VkQueue;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Redirect;

@Mixin(value = VulkanQueue.class, remap = false)
public final class MixinVulkanQueue {

    @Redirect(
        method = "waitIdle",
        at = @At(value = "INVOKE", target = "Lorg/lwjgl/vulkan/VK12;vkQueueWaitIdle(Lorg/lwjgl/vulkan/VkQueue;)I")
    )
    private int rdna4boost$syncQueueWaitIdle(VkQueue queue) {
        if (NativeAmdBridge.isLoaded() && AmdBackendController.isFgSwapchainActive()) {
            return NativeAmdBridge.vkQueueWaitIdle(queue.address());
        }
        return VK12.vkQueueWaitIdle(queue);
    }
}
