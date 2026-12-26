package com.rdna4boost.mixin.client;

import com.llamalad7.mixinextras.injector.wrapoperation.Operation;
import com.llamalad7.mixinextras.injector.wrapoperation.WrapOperation;
import com.mojang.blaze3d.ProjectionType;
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
import org.joml.Matrix4f;
import org.spongepowered.asm.mixin.Final;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(GameRenderer.class)
public abstract class MixinGameRenderer {

    @Shadow @Final private Minecraft minecraft;
    @Shadow public abstract float getDepthFar();

    @WrapOperation(
        method = "renderLevel",
        at = @At(
            value = "INVOKE",
            target = "Lnet/minecraft/client/renderer/LevelRenderer;renderLevel(Lcom/mojang/blaze3d/resource/GraphicsResourceAllocator;Lnet/minecraft/client/DeltaTracker;ZLnet/minecraft/client/Camera;Lnet/minecraft/client/renderer/GameRenderer;Lorg/joml/Matrix4f;Lorg/joml/Matrix4f;)V"
        )
    )
    private void rdna4boost$wrapLevelRender(
        LevelRenderer levelRenderer,
        GraphicsResourceAllocator allocator,
        DeltaTracker deltaTracker,
        boolean renderBlockOutline,
        Camera camera,
        GameRenderer gameRenderer,
        Matrix4f frustumMatrix,
        Matrix4f projectionMatrix,
        Operation<Void> original
    ) {
        RenderTarget nativeMain = this.minecraft.getMainRenderTarget();
        RenderTarget lowRes = Fsr4GlVkPipeline.beginWorldRender(
            nativeMain, camera, frustumMatrix, projectionMatrix, this.getDepthFar()
        );

        boolean swapped = false;
        if (lowRes != null && this.minecraft instanceof Rdna4MainTargetAccessor accessor) {
            accessor.rdna4boost$setMainRenderTarget(lowRes);
            lowRes.bindWrite(true);
            swapped = true;
        }
        if (Fsr4GlVkPipeline.isUpscaleActiveThisFrame()) {
            RenderSystem.setProjectionMatrix(projectionMatrix, ProjectionType.PERSPECTIVE);
        }

        try {
            original.call(
                levelRenderer, allocator, deltaTracker, renderBlockOutline, camera,
                gameRenderer, frustumMatrix, projectionMatrix
            );
        } finally {
            if (swapped && this.minecraft instanceof Rdna4MainTargetAccessor accessor) {
                accessor.rdna4boost$setMainRenderTarget(nativeMain);
            }
            Fsr4GlVkPipeline.endWorldRenderAndUpscale(nativeMain, projectionMatrix);
            RenderSystem.setProjectionMatrix(projectionMatrix, ProjectionType.PERSPECTIVE);
        }
    }

    @Inject(method = "resize", at = @At("TAIL"))
    private void rdna4boost$onResize(int width, int height, CallbackInfo ci) {
        AmdBackendController.recalculateFsr4Resolution();
        Fsr4GlVkPipeline.requestReset();
    }
}
