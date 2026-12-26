package com.rdna4boost.mixin.client;

import com.llamalad7.mixinextras.injector.wrapoperation.Operation;
import com.llamalad7.mixinextras.injector.wrapoperation.WrapOperation;
import com.mojang.blaze3d.pipeline.RenderTarget;
import com.rdna4boost.backend.AmdBackendController;
import com.rdna4boost.backend.Fsr4GlVkPipeline;
import com.rdna4boost.backend.Rdna4MainTargetAccessor;
import net.minecraft.client.Camera;
import net.minecraft.client.DeltaTracker;
import net.minecraft.client.Minecraft;
import net.minecraft.client.renderer.GameRenderer;
import net.minecraft.client.renderer.LevelRenderer;
import net.minecraft.client.renderer.LightTexture;
import org.joml.Matrix4f;
import org.spongepowered.asm.mixin.Final;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/**
 * Wraps LevelRenderer.renderLevel() inside GameRenderer.renderLevel() BEFORE RenderSystem.clear(GL_DEPTH_BUFFER_BIT)
 * and renderItemInHand(), so:
 *  1. Both Vanilla and Iris capture the exact same jittered projectionMatrix & low-res mainRenderTarget.
 *  2. FSR 4 receives the intact world depth buffer (not cleared to 1.0 by hand rendering).
 *  3. Unjittered projection and native mainRenderTarget + native glViewport are cleanly restored before hand & HUD.
 */
@Mixin(GameRenderer.class)
public abstract class MixinGameRenderer {

    @Shadow @Final private Minecraft minecraft;
    @Shadow public abstract float getDepthFar();
    @Shadow public abstract void resetProjectionMatrix(Matrix4f projectionMatrix);

    @WrapOperation(
        method = "renderLevel",
        at = @At(
            value = "INVOKE",
            target = "Lnet/minecraft/client/renderer/LevelRenderer;renderLevel(Lnet/minecraft/client/DeltaTracker;ZLnet/minecraft/client/Camera;Lnet/minecraft/client/renderer/GameRenderer;Lnet/minecraft/client/renderer/LightTexture;Lorg/joml/Matrix4f;Lorg/joml/Matrix4f;)V"
        )
    )
    private void rdna4boost$wrapLevelRender(
        LevelRenderer levelRenderer,
        DeltaTracker deltaTracker,
        boolean renderBlockOutline,
        Camera camera,
        GameRenderer gameRenderer,
        LightTexture lightTexture,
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
            this.resetProjectionMatrix(projectionMatrix);
        }

        try {
            original.call(
                levelRenderer, deltaTracker, renderBlockOutline, camera,
                gameRenderer, lightTexture, frustumMatrix, projectionMatrix
            );
        } finally {
            if (swapped && this.minecraft instanceof Rdna4MainTargetAccessor accessor) {
                accessor.rdna4boost$setMainRenderTarget(nativeMain);
            }
            Fsr4GlVkPipeline.endWorldRenderAndUpscale(nativeMain, projectionMatrix);
            this.resetProjectionMatrix(projectionMatrix);
        }
    }

    @Inject(method = "resize", at = @At("TAIL"))
    private void rdna4boost$onResize(int width, int height, CallbackInfo ci) {
        AmdBackendController.recalculateFsr4Resolution();
        Fsr4GlVkPipeline.requestReset();
    }
}
