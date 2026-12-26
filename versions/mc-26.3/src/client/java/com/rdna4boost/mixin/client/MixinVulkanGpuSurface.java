package com.rdna4boost.mixin.client;

import com.mojang.renderpearl.backend.vulkan.VulkanDevice;
import com.mojang.renderpearl.backend.vulkan.VulkanGpuSurface;
import com.rdna4boost.backend.AmdBackendController;
import com.rdna4boost.nativebridge.NativeAmdBridge;
import org.lwjgl.system.MemoryUtil;
import org.lwjgl.vulkan.KHRSwapchain;
import org.lwjgl.vulkan.VkAllocationCallbacks;
import org.lwjgl.vulkan.VkDevice;
import org.lwjgl.vulkan.VkPresentInfoKHR;
import org.lwjgl.vulkan.VkQueue;
import org.lwjgl.vulkan.VkSwapchainCreateInfoKHR;
import org.spongepowered.asm.mixin.Final;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Redirect;

import java.nio.IntBuffer;
import java.nio.LongBuffer;

@Mixin(value = VulkanGpuSurface.class, remap = false)
public final class MixinVulkanGpuSurface {

    @Shadow @Final private VulkanDevice device;

    @Redirect(
        method = "configure",
        at = @At(
            value = "INVOKE",
            target = "Lorg/lwjgl/vulkan/KHRSwapchain;vkCreateSwapchainKHR(Lorg/lwjgl/vulkan/VkDevice;Lorg/lwjgl/vulkan/VkSwapchainCreateInfoKHR;Lorg/lwjgl/vulkan/VkAllocationCallbacks;Ljava/nio/LongBuffer;)I"
        )
    )
    private int rdna4boost$createSwapchain(
        VkDevice vkDevice, VkSwapchainCreateInfoKHR createInfo, VkAllocationCallbacks allocator, LongBuffer pSwapchain
    ) {
        AmdBackendController.ensureVulkanAttachedEarly(this.device);
        if (AmdBackendController.canUseNativeSwapchain(this.device)) {
            long[] outSc = new long[1];
            int rc = NativeAmdBridge.fgCreateSwapchain(vkDevice.address(), createInfo.address(), outSc);
            if (rc == 0 && pSwapchain != null) {
                pSwapchain.put(pSwapchain.position(), outSc[0]);
            }
            return rc;
        }
        return KHRSwapchain.vkCreateSwapchainKHR(vkDevice, createInfo, allocator, pSwapchain);
    }

    @Redirect(
        method = "destroySwapchain",
        at = @At(
            value = "INVOKE",
            target = "Lorg/lwjgl/vulkan/KHRSwapchain;vkDestroySwapchainKHR(Lorg/lwjgl/vulkan/VkDevice;JLorg/lwjgl/vulkan/VkAllocationCallbacks;)V"
        )
    )
    private void rdna4boost$destroySwapchain(VkDevice vkDevice, long swapchain, VkAllocationCallbacks allocator) {
        if (AmdBackendController.canUseNativeSwapchain(this.device)) {
            NativeAmdBridge.fgDestroySwapchain(vkDevice.address(), swapchain);
            return;
        }
        KHRSwapchain.vkDestroySwapchainKHR(vkDevice, swapchain, allocator);
    }

    @Redirect(
        method = "configure",
        at = @At(
            value = "INVOKE",
            target = "Lorg/lwjgl/vulkan/KHRSwapchain;vkGetSwapchainImagesKHR(Lorg/lwjgl/vulkan/VkDevice;JLjava/nio/IntBuffer;Ljava/nio/LongBuffer;)I"
        )
    )
    private int rdna4boost$getSwapchainImages(
        VkDevice vkDevice, long swapchain, IntBuffer pSwapchainImageCount, LongBuffer pSwapchainImages
    ) {
        if (AmdBackendController.canUseNativeSwapchain(this.device)) {
            return NativeAmdBridge.fgGetSwapchainImages(
                vkDevice.address(), swapchain,
                MemoryUtil.memAddress(pSwapchainImageCount),
                pSwapchainImages == null ? 0L : MemoryUtil.memAddress(pSwapchainImages)
            );
        }
        return KHRSwapchain.vkGetSwapchainImagesKHR(vkDevice, swapchain, pSwapchainImageCount, pSwapchainImages);
    }

    @Redirect(
        method = "acquireNextTexture",
        at = @At(
            value = "INVOKE",
            target = "Lorg/lwjgl/vulkan/KHRSwapchain;vkAcquireNextImageKHR(Lorg/lwjgl/vulkan/VkDevice;JJJJLjava/nio/IntBuffer;)I"
        )
    )
    private int rdna4boost$acquireNextImage(
        VkDevice vkDevice, long swapchain, long timeout, long semaphore, long fence, IntBuffer pImageIndex
    ) {
        if (AmdBackendController.canUseNativeSwapchain(this.device)) {
            return NativeAmdBridge.fgAcquireNextImage(
                vkDevice.address(), swapchain, timeout, semaphore, fence, MemoryUtil.memAddress(pImageIndex)
            );
        }
        return KHRSwapchain.vkAcquireNextImageKHR(vkDevice, swapchain, timeout, semaphore, fence, pImageIndex);
    }

    @Redirect(
        method = "present",
        at = @At(
            value = "INVOKE",
            target = "Lorg/lwjgl/vulkan/KHRSwapchain;vkQueuePresentKHR(Lorg/lwjgl/vulkan/VkQueue;Lorg/lwjgl/vulkan/VkPresentInfoKHR;)I"
        )
    )
    private int rdna4boost$queuePresent(VkQueue queue, VkPresentInfoKHR presentInfo) {
        AmdBackendController.beforePresent();
        if (AmdBackendController.canUseNativeSwapchain(this.device)) {
            return NativeAmdBridge.fgQueuePresent(queue.address(), presentInfo.address());
        }
        return KHRSwapchain.vkQueuePresentKHR(queue, presentInfo);
    }
}
