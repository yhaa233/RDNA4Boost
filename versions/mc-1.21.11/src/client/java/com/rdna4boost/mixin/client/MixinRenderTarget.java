package com.rdna4boost.mixin.client;

import com.mojang.blaze3d.pipeline.RenderTarget;
import com.mojang.blaze3d.systems.RenderSystem;
import com.mojang.blaze3d.textures.GpuTexture;
import com.rdna4boost.backend.Fsr4GlVkPipeline;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/**
 * Keeps third-party auxiliary RenderTargets safe when FSR renders the world at scaled resolution.
 */
@Mixin(RenderTarget.class)
public abstract class MixinRenderTarget {

    @Shadow public int width;
    @Shadow public int height;
    @Shadow protected GpuTexture depthTexture;
    @Shadow public abstract void resize(int width, int height);

    @Inject(method = "copyDepthFrom", at = @At("HEAD"), cancellable = true)
    private void rdna4boost$safeCopyDepthFrom(RenderTarget source, CallbackInfo ci) {
        if (source == null || this.depthTexture == null || source.getDepthTexture() == null) return;
        if (this.width == source.width && this.height == source.height) return;

        RenderTarget self = (RenderTarget) (Object) this;
        if (source == Fsr4GlVkPipeline.getLowResWorldTarget()
            && self != Fsr4GlVkPipeline.getLastNativeMainTarget()
            && source.width > 0 && source.height > 0) {
            this.resize(source.width, source.height);
            return;
        }

        int copyW = Math.min(this.width, source.width);
        int copyH = Math.min(this.height, source.height);
        if (copyW > 0 && copyH > 0) {
            RenderSystem.getDevice().createCommandEncoder().copyTextureToTexture(
                source.getDepthTexture(), this.depthTexture, 0, 0, 0, 0, 0, copyW, copyH
            );
        }
        ci.cancel();
    }
}
