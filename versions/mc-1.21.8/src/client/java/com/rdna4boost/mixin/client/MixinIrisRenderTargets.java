package com.rdna4boost.mixin.client;

import com.mojang.blaze3d.textures.GpuTexture;
import net.irisshaders.iris.gl.texture.DepthBufferFormat;
import net.irisshaders.iris.shaderpack.properties.PackDirectives;
import net.irisshaders.iris.targets.RenderTargets;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfoReturnable;

/**
 * Prevents Iris RenderTargets from keeping stale currentDepthTexture when switching FSR 4
 * modes live (since newly created TextureTargets all start with iris$depthBufferVersion == 0).
 */
@Mixin(value = RenderTargets.class, remap = false)
public final class MixinIrisRenderTargets {

    @Shadow private GpuTexture currentDepthTexture;
    @Shadow private int cachedDepthBufferVersion;
    @Shadow private boolean fullClearRequired;

    @Inject(method = "resizeIfNeeded", at = @At("HEAD"))
    private void rdna4boost$detectDepthTextureIdentityChange(
        int newDepthBufferVersion,
        GpuTexture newDepthTexture,
        int newWidth,
        int newHeight,
        DepthBufferFormat newDepthFormat,
        PackDirectives packDirectives,
        CallbackInfoReturnable<Boolean> cir
    ) {
        if (newDepthTexture != null && newDepthTexture != this.currentDepthTexture) {
            this.cachedDepthBufferVersion = newDepthBufferVersion - 1;
            this.fullClearRequired = true;
        }
    }
}
