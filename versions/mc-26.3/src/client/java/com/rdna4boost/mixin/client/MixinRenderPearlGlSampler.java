package com.rdna4boost.mixin.client;

import com.mojang.renderpearl.backend.opengl.GlSampler;
import com.rdna4boost.backend.Fsr4DualPipeline;
import org.spongepowered.asm.mixin.Final;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

import java.util.OptionalDouble;

/**
 * Tracks mipmapped RenderPearl GlSamplers for live dynamic GL_TEXTURE_LOD_BIAS updates during FSR 4 upscaling.
 */
@Mixin(value = GlSampler.class, remap = false)
public final class MixinRenderPearlGlSampler {

    @Shadow @Final private OptionalDouble maxLod;

    @Inject(method = "<init>", at = @At("TAIL"))
    private void rdna4boost$trackSampler(CallbackInfo ci) {
        double max = this.maxLod != null ? this.maxLod.orElse(1000.0) : 1000.0;
        if (max > 0.25) {
            Fsr4DualPipeline.registerMipmappedGlSampler((GlSampler) (Object) this);
        }
    }

    @Inject(method = "close", at = @At("HEAD"))
    private void rdna4boost$untrackSampler(CallbackInfo ci) {
        Fsr4DualPipeline.unregisterGlSampler((GlSampler) (Object) this);
    }
}
