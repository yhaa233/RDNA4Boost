package com.rdna4boost.mixin.client;

import com.mojang.renderpearl.api.commands.RenderPass;
import com.mojang.renderpearl.api.commands.RenderPassDescriptor;
import com.mojang.renderpearl.api.textures.GpuTexture;
import com.mojang.renderpearl.api.textures.GpuTextureView;
import com.mojang.renderpearl.frontend.FrontendCommandEncoder;
import com.rdna4boost.backend.Fsr4DualPipeline;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.ModifyVariable;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(value = FrontendCommandEncoder.class, remap = false)
public abstract class MixinFrontendCommandEncoder {

    @Shadow
    public abstract void copyTextureToTexture(
        GpuTexture source, GpuTexture destination, int mipLevel,
        int intoX, int intoY, int sourceX, int sourceY, int width, int height
    );

    @Inject(method = "copyTextureToTexture", at = @At("HEAD"), cancellable = true)
    private void rdna4boost$clampCopyBounds(
        GpuTexture source, GpuTexture destination, int mipLevel,
        int intoX, int intoY, int sourceX, int sourceY, int width, int height,
        CallbackInfo ci
    ) {
        if (source == null || destination == null) return;
        if (source.isClosed() || destination.isClosed()) {
            ci.cancel();
            return;
        }
        if (!Fsr4DualPipeline.isUpscaleActiveThisFrame()) return;

        int maxSrcW = Math.max(0, source.getWidth(mipLevel) - sourceX);
        int maxSrcH = Math.max(0, source.getHeight(mipLevel) - sourceY);
        int maxDstW = Math.max(0, destination.getWidth(mipLevel) - intoX);
        int maxDstH = Math.max(0, destination.getHeight(mipLevel) - intoY);

        int clampedW = Math.min(width, Math.min(maxSrcW, maxDstW));
        int clampedH = Math.min(height, Math.min(maxSrcH, maxDstH));

        if (clampedW != width || clampedH != height) {
            ci.cancel();
            if (clampedW > 0 && clampedH > 0) {
                this.copyTextureToTexture(source, destination, mipLevel, intoX, intoY, sourceX, sourceY, clampedW, clampedH);
            }
        }
    }

    @ModifyVariable(
        method = "createRenderPass(Lcom/mojang/renderpearl/api/commands/RenderPassDescriptor;)Lcom/mojang/renderpearl/api/commands/RenderPass;",
        at = @At("HEAD"),
        argsOnly = true
    )
    private RenderPassDescriptor rdna4boost$clampRenderPassDescriptor(RenderPassDescriptor descriptor) {
        if (!Fsr4DualPipeline.isUpscaleActiveThisFrame() || descriptor == null || descriptor.renderArea() == null) {
            return descriptor;
        }

        int minW = Integer.MAX_VALUE;
        int minH = Integer.MAX_VALUE;
        if (descriptor.attachments() != null) {
            for (RenderPassDescriptor.Attachment att : descriptor.attachments()) {
                if (att != null && att.textureView() != null) {
                    GpuTextureView tv = att.textureView();
                    minW = Math.min(minW, tv.getWidth(0));
                    minH = Math.min(minH, tv.getHeight(0));
                }
            }
        }
        if (minW == Integer.MAX_VALUE || minH == Integer.MAX_VALUE || minW <= 0 || minH <= 0) return descriptor;

        RenderPass.RenderArea ra = descriptor.renderArea();
        int x = Math.max(0, Math.min(ra.x(), minW - 1));
        int y = Math.max(0, Math.min(ra.y(), minH - 1));
        int w = Math.max(1, Math.min(ra.width(), minW - x));
        int h = Math.max(1, Math.min(ra.height(), minH - y));
        if (x != ra.x() || y != ra.y() || w != ra.width() || h != ra.height()) {
            return new RenderPassDescriptor(descriptor.label(), descriptor.layout(),
                descriptor.attachments(), new RenderPass.RenderArea(x, y, w, h));
        }
        return descriptor;
    }
}
