package com.rdna4boost.mixin.client;

import com.rdna4boost.backend.Fsr4DualPipeline;
import com.rdna4boost.backend.Rdna4GlSamplerAccess;
import org.spongepowered.asm.mixin.Final;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

import java.util.OptionalDouble;

/**
 * Tracks mipmapped package-private RenderPearl GlSamplers for live dynamic GL_TEXTURE_LOD_BIAS updates in MC 26.4.
 */
@Mixin(targets = "com.mojang.renderpearl.backend.opengl.GlSampler", remap = false)
public abstract class MixinRenderPearlGlSampler implements Rdna4GlSamplerAccess {

    @Shadow @Final private OptionalDouble maxLod;

    @Shadow
    public abstract int getId();

    @Shadow
    public abstract boolean isClosed();

    @Override
    public int rdna4boost$getId() {
        return this.getId();
    }

    @Override
    public boolean rdna4boost$isClosed() {
        return this.isClosed();
    }

    @Inject(method = "<init>", at = @At("TAIL"))
    private void rdna4boost$trackSampler(CallbackInfo ci) {
        double max = this.maxLod != null ? this.maxLod.orElse(1000.0) : 1000.0;
        if (max > 0.25) {
            Fsr4DualPipeline.registerMipmappedGlSampler(this);
        }
    }

    @Inject(method = "close", at = @At("HEAD"))
    private void rdna4boost$untrackSampler(CallbackInfo ci) {
        Fsr4DualPipeline.unregisterGlSampler(this);
    }
}
