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
import net.minecraft.client.DeltaTracker;
import net.minecraft.client.Minecraft;
import net.minecraft.client.renderer.GameRenderer;
import net.minecraft.client.renderer.LevelRenderer;
import net.minecraft.client.renderer.ProjectionMatrixBuffer;
import net.minecraft.client.renderer.chunk.ChunkSectionsToRender;
import net.minecraft.client.renderer.state.level.CameraRenderState;
import org.joml.Matrix4fc;
import org.joml.Vector4f;
import org.spongepowered.asm.mixin.Final;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(GameRenderer.class)
public abstract class MixinGameRenderer {

    @Shadow @Final private Minecraft minecraft;
    @Shadow @Final private ProjectionMatrixBuffer levelProjectionMatrixBuffer;

    @WrapOperation(
        method = "renderLevel",
        at = @At(
            value = "INVOKE",
            target = "Lnet/minecraft/client/renderer/LevelRenderer;renderLevel(Lcom/mojang/blaze3d/resource/GraphicsResourceAllocator;Lnet/minecraft/client/DeltaTracker;ZLnet/minecraft/client/renderer/state/level/CameraRenderState;Lorg/joml/Matrix4fc;Lcom/mojang/blaze3d/buffers/GpuBufferSlice;Lorg/joml/Vector4f;ZLnet/minecraft/client/renderer/chunk/ChunkSectionsToRender;)V"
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
        ChunkSectionsToRender chunkSectionsToRender,
        Operation<Void> original
    ) {
        RenderTarget nativeMain = this.minecraft.getMainRenderTarget();
        RenderTarget lowRes = Fsr4GlVkPipeline.beginWorldRender(nativeMain, cameraRenderState);

        boolean swapped = false;
        if (lowRes != null && this.minecraft instanceof Rdna4MainTargetAccessor accessor) {
            accessor.rdna4boost$setMainRenderTarget(lowRes);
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
                modelViewMatrix, fogBuffer, fogColor, renderSky, chunkSectionsToRender
            );
        } finally {
            if (swapped && this.minecraft instanceof Rdna4MainTargetAccessor accessor) {
                accessor.rdna4boost$setMainRenderTarget(nativeMain);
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
