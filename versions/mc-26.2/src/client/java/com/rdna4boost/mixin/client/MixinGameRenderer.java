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
import net.minecraft.client.DeltaTracker;
import net.minecraft.client.renderer.GameRenderer;
import net.minecraft.client.renderer.LevelRenderer;
import net.minecraft.client.renderer.ProjectionMatrixBuffer;
import net.minecraft.client.renderer.state.level.CameraRenderState;
import org.joml.Matrix4fc;
import org.joml.Vector4f;
import org.spongepowered.asm.mixin.Final;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Mutable;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(GameRenderer.class)
public abstract class MixinGameRenderer {

    @Shadow @Final @Mutable private RenderTarget mainRenderTarget;
    @Shadow @Final private ProjectionMatrixBuffer levelProjectionMatrixBuffer;

    @Inject(method = "render", at = @At("HEAD"))
    private void rdna4boost$captureMainTarget(DeltaTracker deltaTracker, boolean renderLevel, CallbackInfo ci) {
        Fsr4GlVkPipeline.setLastNativeMainTarget(this.mainRenderTarget);
    }

    @WrapOperation(
        method = "renderLevel",
        at = @At(
            value = "INVOKE",
            target = "Lnet/minecraft/client/renderer/LevelRenderer;render(Lcom/mojang/blaze3d/resource/GraphicsResourceAllocator;Lnet/minecraft/client/DeltaTracker;ZLnet/minecraft/client/renderer/state/level/CameraRenderState;Lorg/joml/Matrix4fc;Lcom/mojang/blaze3d/buffers/GpuBufferSlice;Lorg/joml/Vector4f;Z)V"
        )
    )
    private void rdna4boost$wrapLevelRender(
        LevelRenderer levelRenderer,
        GraphicsResourceAllocator allocator,
        DeltaTracker deltaTracker,
        boolean renderBlockOutline,
        CameraRenderState cameraRenderState,
        Matrix4fc modelViewMatrix,
        GpuBufferSlice fogBuffer,
        Vector4f fogColor,
        boolean renderSky,
        Operation<Void> original
    ) {
        RenderTarget nativeMain = this.mainRenderTarget;
        RenderTarget lowRes = Fsr4GlVkPipeline.beginWorldRender(nativeMain, cameraRenderState);

        boolean swapped = false;
        if (lowRes != null) {
            this.mainRenderTarget = lowRes;
            swapped = true;
        }
        if (Fsr4GlVkPipeline.isUpscaleActiveThisFrame() && cameraRenderState != null && cameraRenderState.projectionMatrix != null) {
            RenderSystem.setProjectionMatrix(
                this.levelProjectionMatrixBuffer.getBuffer(cameraRenderState.projectionMatrix),
                ProjectionType.PERSPECTIVE
            );
        }

        try {
            original.call(
                levelRenderer, allocator, deltaTracker, renderBlockOutline, cameraRenderState,
                modelViewMatrix, fogBuffer, fogColor, renderSky
            );
        } finally {
            if (swapped) {
                this.mainRenderTarget = nativeMain;
            }
            Fsr4GlVkPipeline.endWorldRenderAndUpscale(nativeMain, cameraRenderState != null ? cameraRenderState.projectionMatrix : null);
        }
    }

    @Inject(method = "resize", at = @At("TAIL"))
    private void rdna4boost$onResize(int width, int height, CallbackInfo ci) {
        AmdBackendController.recalculateFsr4Resolution();
        Fsr4GlVkPipeline.requestReset();
    }
}
