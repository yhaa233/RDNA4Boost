package com.rdna4boost.mixin.client;

import com.mojang.blaze3d.opengl.GlSampler;
import com.mojang.blaze3d.textures.AddressMode;
import com.mojang.blaze3d.textures.FilterMode;
import com.rdna4boost.backend.Fsr4GlVkPipeline;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

import java.util.OptionalDouble;

/**
 * Tracks mipmapped OpenGL GlSamplers so Fsr4GlVkPipeline can dynamically apply negative
 * GL_TEXTURE_LOD_BIAS during upscaled world rendering and reset to 0.0 for GUI/HUD.
 */
@Mixin(GlSampler.class)
public final class MixinGlSampler {

    @Inject(method = "<init>", at = @At("RETURN"))
    private void rdna4boost$onInit(
        AddressMode u, AddressMode v, FilterMode minFilter, FilterMode magFilter,
        int maxAnisotropy, OptionalDouble maxLod, CallbackInfo ci
    ) {
        boolean isMipmapped = maxLod == null || maxLod.isEmpty() || maxLod.getAsDouble() > 0.0;
        if (isMipmapped) {
            Fsr4GlVkPipeline.registerMipmappedSampler((GlSampler) (Object) this);
        }
    }

    @Inject(method = "close", at = @At("HEAD"))
    private void rdna4boost$onClose(CallbackInfo ci) {
        Fsr4GlVkPipeline.unregisterSampler((GlSampler) (Object) this);
    }
}
