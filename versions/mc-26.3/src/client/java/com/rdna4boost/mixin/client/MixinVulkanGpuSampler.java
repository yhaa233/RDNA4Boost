package com.rdna4boost.mixin.client;

import com.mojang.renderpearl.api.textures.AddressMode;
import com.mojang.renderpearl.api.textures.FilterMode;
import com.mojang.renderpearl.backend.vulkan.VulkanDevice;
import com.mojang.renderpearl.backend.vulkan.VulkanGpuSampler;
import com.rdna4boost.backend.Fsr4DualPipeline;
import it.unimi.dsi.fastutil.ints.Int2LongOpenHashMap;
import org.lwjgl.system.MemoryStack;
import org.lwjgl.vulkan.VK10;
import org.lwjgl.vulkan.VK12;
import org.lwjgl.vulkan.VkSamplerCreateInfo;
import org.spongepowered.asm.mixin.Final;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.Unique;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfoReturnable;

import java.nio.LongBuffer;
import java.util.OptionalDouble;

@Mixin(value = VulkanGpuSampler.class, remap = false)
public final class MixinVulkanGpuSampler {

    @Shadow @Final private VulkanDevice device;
    @Shadow @Final private AddressMode addressModeU;
    @Shadow @Final private AddressMode addressModeV;
    @Shadow @Final private FilterMode minFilter;
    @Shadow @Final private FilterMode magFilter;
    @Shadow @Final private int maxAnisotropy;
    @Shadow @Final private OptionalDouble maxLod;

    @Unique private Int2LongOpenHashMap rdna4boost$biasedSamplers = null;

    @Inject(method = "vkSampler", at = @At("HEAD"), cancellable = true)
    private void rdna4boost$selectDynamicBiasedSampler(CallbackInfoReturnable<Long> cir) {
        if (!Fsr4DualPipeline.isUpscaleActiveThisFrame()) return;
        double effectiveMaxLod = this.maxLod != null ? this.maxLod.orElse(1000.0) : 1000.0;
        if (effectiveMaxLod <= 0.25) return;

        float bias = Fsr4DualPipeline.getActiveMipLodBias();
        if (bias >= -0.01f) return;

        int bucket = Math.round(bias * 100.0f);
        if (this.rdna4boost$biasedSamplers == null) {
            this.rdna4boost$biasedSamplers = new Int2LongOpenHashMap();
            this.rdna4boost$biasedSamplers.defaultReturnValue(0L);
        }

        long handle = this.rdna4boost$biasedSamplers.get(bucket);
        if (handle == 0L) {
            handle = rdna4boost$createBiasedSampler(bucket / 100.0f, effectiveMaxLod);
            if (handle != 0L) this.rdna4boost$biasedSamplers.put(bucket, handle);
        }
        if (handle != 0L) cir.setReturnValue(handle);
    }

    @Inject(method = "destroy", at = @At("TAIL"))
    private void rdna4boost$destroyBiasedSamplers(CallbackInfo ci) {
        if (this.rdna4boost$biasedSamplers != null && this.device != null && this.device.vkDevice() != null) {
            var vkDev = this.device.vkDevice();
            this.rdna4boost$biasedSamplers.values().forEach(h -> {
                if (h != 0L) VK12.vkDestroySampler(vkDev, h, null);
            });
            this.rdna4boost$biasedSamplers.clear();
        }
    }

    @Unique
    private long rdna4boost$createBiasedSampler(float mipLodBias, double effectiveMaxLod) {
        if (this.device == null || this.device.vkDevice() == null) return 0L;
        try (MemoryStack stack = MemoryStack.stackPush()) {
            VkSamplerCreateInfo ci = VkSamplerCreateInfo.calloc(stack)
                .sType$Default()
                .magFilter(this.magFilter == FilterMode.LINEAR ? VK10.VK_FILTER_LINEAR : VK10.VK_FILTER_NEAREST)
                .minFilter(this.minFilter == FilterMode.LINEAR ? VK10.VK_FILTER_LINEAR : VK10.VK_FILTER_NEAREST)
                .mipmapMode(effectiveMaxLod > 0.25 ? VK10.VK_SAMPLER_MIPMAP_MODE_LINEAR : VK10.VK_SAMPLER_MIPMAP_MODE_NEAREST)
                .addressModeU(this.addressModeU == AddressMode.CLAMP_TO_EDGE ? VK10.VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK10.VK_SAMPLER_ADDRESS_MODE_REPEAT)
                .addressModeV(this.addressModeV == AddressMode.CLAMP_TO_EDGE ? VK10.VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK10.VK_SAMPLER_ADDRESS_MODE_REPEAT)
                .mipLodBias(mipLodBias)
                .maxLod(Math.max(0.25f, (float) effectiveMaxLod))
                .anisotropyEnable(this.maxAnisotropy > 1)
                .maxAnisotropy((float) this.maxAnisotropy);

            LongBuffer pSampler = stack.callocLong(1);
            int rc = VK12.vkCreateSampler(this.device.vkDevice(), ci, null, pSampler);
            return rc == VK10.VK_SUCCESS ? pSampler.get(0) : 0L;
        } catch (Throwable ignored) {
            return 0L;
        }
    }
}
