package com.rdna4boost.mixin.client;

import com.llamalad7.mixinextras.injector.wrapoperation.Operation;
import com.llamalad7.mixinextras.injector.wrapoperation.WrapOperation;
import com.mojang.blaze3d.ProjectionType;
import com.mojang.blaze3d.buffers.GpuBufferSlice;
import com.mojang.blaze3d.pipeline.RenderTarget;
import com.mojang.blaze3d.resource.GraphicsResourceAllocator;
import com.mojang.blaze3d.systems.RenderSystem;
import com.rdna4boost.backend.AmdBackendController;
import com.rdna4boost.backend.Fsr4GlVkPipeline;
import com.rdna4boost.backend.Rdna4MainTargetAccessor;
import net.minecraft.client.Camera;
import net.minecraft.client.DeltaTracker;
import net.minecraft.client.Minecraft;
import net.minecraft.client.renderer.GameRenderer;
import net.minecraft.client.renderer.LevelRenderer;
import net.minecraft.client.renderer.PerspectiveProjectionMatrixBuffer;
import org.joml.Matrix4f;
import org.joml.Vector4f;
import org.spongepowered.asm.mixin.Final;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/**
 * Wraps LevelRenderer.renderLevel() inside GameRenderer.renderLevel() to:
 *  1. Swap Minecraft.mainRenderTarget -> low-res FSR world RenderTarget (when FSR Upscaling is active)
 *  2. Apply Halton sub-pixel jitter to projMat and update MC's projection UBO
 *  3. Apply dynamic GL_TEXTURE_LOD_BIAS to mipmapped world samplers
 *  4. After LevelRenderer.renderLevel() finishes (BEFORE vanilla hand & 2D GUI/HUD), restore native mainRenderTarget,
 *     reset sampler LOD bias to 0.0, and execute zero-copy GL<->Vulkan MV + FSR 4 + FG PrepareV2 & HUD-Less capture!
 */
@Mixin(GameRenderer.class)
public abstract class MixinGameRenderer {

    @Shadow @Final
    private Minecraft minecraft;

    @Shadow @Final
    private PerspectiveProjectionMatrixBuffer levelProjectionMatrixBuffer;

    @Shadow
    public abstract float getDepthFar();

    @WrapOperation(
        method = "renderLevel",
        at = @At(
            value = "INVOKE",
            target = "Lnet/minecraft/client/renderer/LevelRenderer;renderLevel(Lcom/mojang/blaze3d/resource/GraphicsResourceAllocator;Lnet/minecraft/client/DeltaTracker;ZLnet/minecraft/client/Camera;Lorg/joml/Matrix4f;Lorg/joml/Matrix4f;Lorg/joml/Matrix4f;Lcom/mojang/blaze3d/buffers/GpuBufferSlice;Lorg/joml/Vector4f;Z)V"
        )
    )
    private void rdna4boost$wrapLevelRender(
        LevelRenderer levelRenderer,
        GraphicsResourceAllocator allocator,
        DeltaTracker deltaTracker,
        boolean renderBlockOutline,
        Camera camera,
        Matrix4f viewRotation,
        Matrix4f projectionMatrix,
        Matrix4f cullingProjectionMatrix,
        GpuBufferSlice fogBuffer,
        Vector4f fogColor,
        boolean renderSky,
        Operation<Void> original
    ) {
        RenderTarget nativeMain = this.minecraft.getMainRenderTarget();
        RenderTarget lowRes = Fsr4GlVkPipeline.beginWorldRender(
            nativeMain, camera, viewRotation, projectionMatrix, this.getDepthFar()
        );

        boolean swapped = false;
        if (lowRes != null && this.minecraft instanceof Rdna4MainTargetAccessor accessor) {
            accessor.rdna4boost$setMainRenderTarget(lowRes);
            swapped = true;
        }
        if (Fsr4GlVkPipeline.isUpscaleActiveThisFrame()) {
            RenderSystem.setProjectionMatrix(
                this.levelProjectionMatrixBuffer.getBuffer(projectionMatrix),
                ProjectionType.PERSPECTIVE
            );
        }

        try {
            original.call(
                levelRenderer, allocator, deltaTracker, renderBlockOutline, camera,
                viewRotation, projectionMatrix, cullingProjectionMatrix,
                fogBuffer, fogColor, renderSky
            );
        } finally {
            if (swapped && this.minecraft instanceof Rdna4MainTargetAccessor accessor) {
                accessor.rdna4boost$setMainRenderTarget(nativeMain);
            }
            Fsr4GlVkPipeline.endWorldRenderAndUpscale(nativeMain, projectionMatrix);
        }
    }

    @Inject(method = "resize", at = @At("TAIL"))
    private void rdna4boost$onResize(int width, int height, CallbackInfo ci) {
        AmdBackendController.recalculateFsr4Resolution();
        Fsr4GlVkPipeline.requestReset();
    }
}
