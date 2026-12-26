package com.rdna4boost.mixin.client;

import com.mojang.renderpearl.backend.vulkan.VulkanPhysicalDevice;
import com.rdna4boost.Rdna4BoostClient;
import com.rdna4boost.backend.AmdBackendController;
import it.unimi.dsi.fastutil.ints.Int2IntMap;
import it.unimi.dsi.fastutil.ints.Int2IntOpenHashMap;
import it.unimi.dsi.fastutil.ints.IntIntPair;
import org.lwjgl.system.MemoryStack;
import org.lwjgl.vulkan.VK10;
import org.lwjgl.vulkan.VkPhysicalDevice;
import org.lwjgl.vulkan.VkPhysicalDeviceProperties;
import org.lwjgl.vulkan.VkQueueFamilyProperties;
import org.spongepowered.asm.mixin.Final;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfoReturnable;

import java.nio.IntBuffer;

@Mixin(value = VulkanPhysicalDevice.class, remap = false)
public final class MixinVulkanPhysicalDevice {

    @Shadow @Final private VkPhysicalDevice vkPhysicalDevice;
    @Shadow @Final private IntIntPair graphicsQueueFamilyAndIndex;
    @Shadow @Final private IntIntPair computeQueueFamilyAndIndex;

    @Inject(method = "queueFamilyCreateInfoMap", at = @At("RETURN"), cancellable = true)
    private void rdna4boost$reserveDedicatedFgPresentQueue(CallbackInfoReturnable<Int2IntMap> cir) {
        Int2IntMap orig = cir.getReturnValue();
        if (orig == null || this.vkPhysicalDevice == null) return;

        try (MemoryStack stack = MemoryStack.stackPush()) {
            long gpu = this.vkPhysicalDevice.address();
            AmdBackendController.reserveFgQueues(gpu, -1, -1, -1);
            var info = VkPhysicalDeviceProperties.calloc(stack);
            VK10.vkGetPhysicalDeviceProperties(this.vkPhysicalDevice, info);
            if (info.vendorID() != 0x1002) return;
            IntBuffer countBuf = stack.ints(0);
            VK10.vkGetPhysicalDeviceQueueFamilyProperties(this.vkPhysicalDevice, countBuf, null);
            int familyCount = countBuf.get(0);
            if (familyCount <= 0) return;

            VkQueueFamilyProperties.Buffer props = VkQueueFamilyProperties.calloc(familyCount, stack);
            VK10.vkGetPhysicalDeviceQueueFamilyProperties(this.vkPhysicalDevice, countBuf, props);

            int candidateFam = -1;
            if (this.computeQueueFamilyAndIndex != null) {
                int cf = this.computeQueueFamilyAndIndex.firstInt();
                if (cf >= 0 && cf < familyCount && props.get(cf).queueCount() >= orig.getOrDefault(cf, 0) + 1) {
                    candidateFam = cf;
                }
            }
            if (candidateFam < 0 && this.graphicsQueueFamilyAndIndex != null) {
                int gf = this.graphicsQueueFamilyAndIndex.firstInt();
                if (gf >= 0 && gf < familyCount && props.get(gf).queueCount() >= orig.getOrDefault(gf, 0) + 1) {
                    candidateFam = gf;
                }
            }

            if (candidateFam >= 0) {
                Int2IntOpenHashMap augmented = new Int2IntOpenHashMap(orig);
                int prevCount = augmented.getOrDefault(candidateFam, 0);
                int maxCount = props.get(candidateFam).queueCount();
                if (maxCount >= prevCount + 2) {
                    augmented.put(candidateFam, prevCount + 2);
                    AmdBackendController.reserveFgQueues(gpu, candidateFam, prevCount, prevCount + 1);
                } else {
                    augmented.put(candidateFam, prevCount + 1);
                    AmdBackendController.reserveFgQueues(gpu, candidateFam, -1, prevCount);
                }
                cir.setReturnValue(augmented);
            }
        } catch (Throwable t) {
            Rdna4BoostClient.LOGGER.warn("[RDNA4Boost] Could not reserve dedicated FG present queue: {}", t.getMessage());
        }
    }
}
