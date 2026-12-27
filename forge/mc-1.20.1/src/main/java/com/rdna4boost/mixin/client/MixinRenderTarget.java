package com.rdna4boost.mixin.client;

import com.mojang.blaze3d.pipeline.RenderTarget;
import com.mojang.blaze3d.platform.GlStateManager;
import com.rdna4boost.backend.Fsr4GlVkPipeline;
import net.minecraft.client.Minecraft;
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
    @Shadow public abstract void resize(int width, int height, boolean clearError);

    // Forge-injected stencil API on RenderTarget (not present in Mojang/SRG mappings)
    @Shadow(remap = false) public abstract boolean isStencilEnabled();
    @Shadow(remap = false) public abstract void enableStencil();

    /**
     * LevelRenderer clears auxiliary native-res targets (entityTarget, itemEntityTarget, etc.)
     * which sets glViewport to native display size, and then restores mainRenderTarget with bindWrite(false).
     * Force glViewport back to lowResWorldTarget's dimensions so entities, block entities, and Oculus GBuffers
     * never render at display viewport scale inside the scaled FSR FBO.
     */
    @Inject(method = "_bindWrite", at = @At("TAIL"))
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
        if (source == null) return;
        boolean sizeMatches = (this.width == source.width && this.height == source.height);
        boolean stencilMatches = (this.isStencilEnabled() == source.isStencilEnabled());
        if (sizeMatches && stencilMatches) return;

        RenderTarget self = (RenderTarget) (Object) this;
        if (source == Fsr4GlVkPipeline.getLowResWorldTarget()
            && self != Fsr4GlVkPipeline.getLastNativeMainTarget()
            && source.width > 0 && source.height > 0) {
            if (!sizeMatches) {
                this.resize(source.width, source.height, Minecraft.ON_OSX);
            }
            if (source.isStencilEnabled() && !this.isStencilEnabled()) {
                this.enableStencil();
            }
            if (this.isStencilEnabled() == source.isStencilEnabled()) {
                return;
            }
        }

        int copyW = Math.min(this.width, source.width);
        int copyH = Math.min(this.height, source.height);
        if (copyW > 0 && copyH > 0
            && this.frameBufferId > 0 && source.frameBufferId > 0
            && this.isStencilEnabled() == source.isStencilEnabled()) {
            int mask = GL11C.GL_DEPTH_BUFFER_BIT | (this.isStencilEnabled() ? GL11C.GL_STENCIL_BUFFER_BIT : 0);
            int prevRead = GL11C.glGetInteger(GL30C.GL_READ_FRAMEBUFFER_BINDING);
            int prevDraw = GL11C.glGetInteger(GL30C.GL_DRAW_FRAMEBUFFER_BINDING);
            GL30C.glBindFramebuffer(GL30C.GL_READ_FRAMEBUFFER, source.frameBufferId);
            GL30C.glBindFramebuffer(GL30C.GL_DRAW_FRAMEBUFFER, this.frameBufferId);
            if (GL30C.glCheckFramebufferStatus(GL30C.GL_READ_FRAMEBUFFER) == GL30C.GL_FRAMEBUFFER_COMPLETE
                && GL30C.glCheckFramebufferStatus(GL30C.GL_DRAW_FRAMEBUFFER) == GL30C.GL_FRAMEBUFFER_COMPLETE) {
                GL30C.glBlitFramebuffer(0, 0, copyW, copyH, 0, 0, copyW, copyH, mask, GL11C.GL_NEAREST);
            }
            GL30C.glBindFramebuffer(GL30C.GL_READ_FRAMEBUFFER, prevRead);
            GL30C.glBindFramebuffer(GL30C.GL_DRAW_FRAMEBUFFER, prevDraw);
        }
        ci.cancel();
    }
}
