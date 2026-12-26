package com.rdna4boost.mixin.client;

import com.rdna4boost.backend.Rdna4GlTextureAccess;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Shadow;

/**
 * Exposes GL texture handle and closed state on package-private RenderPearl GlTexture in MC 26.4.
 */
@Mixin(targets = "com.mojang.renderpearl.backend.opengl.GlTexture", remap = false)
public abstract class MixinRenderPearlGlTexture implements Rdna4GlTextureAccess {

    @Shadow
    public abstract int glId();

    @Shadow
    public abstract boolean isClosed();

    @Override
    public int rdna4boost$glId() {
        return this.glId();
    }

    @Override
    public boolean rdna4boost$isClosed() {
        return this.isClosed();
    }
}
