package com.rdna4boost.mixin.client;

import com.mojang.blaze3d.pipeline.RenderTarget;
import com.mojang.blaze3d.platform.GlStateManager;
import com.rdna4boost.backend.Fsr4GlVkPipeline;
import org.lwjgl.opengl.GL11C;
import org.lwjgl.opengl.GL30C;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(RenderTarget.class)
public abstract class MixinRenderTarget {

    @Shadow public int width;
    @Shadow public int height;
    @Shadow public int viewWidth;
    @Shadow public int viewHeight;
    @Shadow public int frameBufferId;
    @Shadow public abstract void resize(int width, int height);

    @Inject(method = "bindWrite", at = @At("TAIL"))
    private void rdna4boost$enforceLowResViewport(boolean setViewport, CallbackInfo ci) {
        if (!setViewport && Fsr4GlVkPipeline.isUpscaleActiveThisFrame()) {
            RenderTarget self = (RenderTarget) (Object) this;
            if (self == Fsr4GlVkPipeline.getLowResWorldTarget()) {
                GlStateManager._viewport(0, 0, this.viewWidth, this.viewHeight);
            }
        }
    }

    @Inject(method = "copyDepthFrom", at = @At("HEAD"), cancellable = true)
    private void rdna4boost$safeCopyDepthFrom(RenderTarget source, CallbackInfo ci) {
        if (source == null || (this.width == source.width && this.height == source.height)) return;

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
            int prevRead = GL11C.glGetInteger(GL30C.GL_READ_FRAMEBUFFER_BINDING);
            int prevDraw = GL11C.glGetInteger(GL30C.GL_DRAW_FRAMEBUFFER_BINDING);
            GL30C.glBindFramebuffer(GL30C.GL_READ_FRAMEBUFFER, source.frameBufferId);
            GL30C.glBindFramebuffer(GL30C.GL_DRAW_FRAMEBUFFER, this.frameBufferId);
            GL30C.glBlitFramebuffer(0, 0, copyW, copyH, 0, 0, copyW, copyH, GL11C.GL_DEPTH_BUFFER_BIT, GL11C.GL_NEAREST);
            GL30C.glBindFramebuffer(GL30C.GL_READ_FRAMEBUFFER, prevRead);
            GL30C.glBindFramebuffer(GL30C.GL_DRAW_FRAMEBUFFER, prevDraw);
        }
        ci.cancel();
    }
}
