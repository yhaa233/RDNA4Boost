package com.rdna4boost.mixin.client;

import com.llamalad7.mixinextras.injector.wrapoperation.Operation;
import com.llamalad7.mixinextras.injector.wrapoperation.WrapOperation;
import com.mojang.blaze3d.pipeline.RenderTarget;
import com.mojang.blaze3d.vertex.PoseStack;
import com.rdna4boost.backend.AmdBackendController;
import com.rdna4boost.backend.Fsr4GlVkPipeline;
import com.rdna4boost.backend.Rdna4MainTargetAccessor;
import net.minecraft.client.Camera;
import net.minecraft.client.Minecraft;
import net.minecraft.client.renderer.GameRenderer;
import net.minecraft.client.renderer.LevelRenderer;
import net.minecraft.client.renderer.LightTexture;
import net.minecraft.client.renderer.culling.Frustum;
import net.minecraftforge.client.event.RenderLevelStageEvent;
import org.joml.Matrix4f;
import org.spongepowered.asm.mixin.Final;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.Unique;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/**
 * Integrates FSR 4 + FrameGen across both LevelRenderer.renderLevel() AND Forge 1.20.1's
 * RenderLevelStageEvent.Stage.AFTER_LEVEL inside GameRenderer.renderLevel():
 *  1. Captures a defensive copy of the actual world view-rotation matrix (poseStack.last().pose())
 *     and unjittered projection matrix BEFORE LevelRenderer.renderLevel(), swaps mainRenderTarget
 *     to lowResWorldTarget, and applies Halton jitter to projectionMatrix.
 *  2. Keeps lowResWorldTarget (with intact low-res world depth + matching Forge stencil + jittered
 *     projection + low-res viewport) active through ForgeHooksClient.dispatchRenderStage(AFTER_LEVEL)
 *     so third-party 3D world overlays depth-test accurately against world geometry without wall bleed
 *     or jitter swim.
 *  3. Immediately after AFTER_LEVEL completes (and strictly BEFORE RenderSystem.clear(256) and
 *     renderItemInHand()), restores native mainRenderTarget, runs FSR 4 upscale + FG prepare, restores
 *     unjittered projection matrix, and restores native FBO/viewport for native-res hand & HUD.
 *  4. Guarantees full state restoration on exceptions or early returns without swallowing exceptions.
 */
@Mixin(GameRenderer.class)
public abstract class MixinGameRenderer {

    @Shadow @Final private Minecraft minecraft;
    @Shadow public abstract float getDepthFar();
    @Shadow public abstract void resetProjectionMatrix(Matrix4f projectionMatrix);

    @Unique private RenderTarget rdna4boost$nativeMain;
    @Unique private RenderTarget rdna4boost$lowResTarget;
    @Unique private Matrix4f rdna4boost$activeProjMat;
    @Unique private boolean rdna4boost$swappedMainTarget;
    @Unique private boolean rdna4boost$worldFrameOpen;

    @WrapOperation(
        method = "renderLevel",
        at = @At(
            value = "INVOKE",
            target = "Lnet/minecraft/client/renderer/LevelRenderer;renderLevel(Lcom/mojang/blaze3d/vertex/PoseStack;FJZLnet/minecraft/client/Camera;Lnet/minecraft/client/renderer/GameRenderer;Lnet/minecraft/client/renderer/LightTexture;Lorg/joml/Matrix4f;)V"
        )
    )
    private void rdna4boost$wrapLevelRender(
        LevelRenderer levelRenderer,
        PoseStack poseStack,
        float partialTick,
        long finishNanoTime,
        boolean renderBlockOutline,
        Camera camera,
        GameRenderer gameRenderer,
        LightTexture lightTexture,
        Matrix4f projectionMatrix,
        Operation<Void> original
    ) {
        rdna4boost$resetFrameTracking();

        RenderTarget nativeMain = this.minecraft.getMainRenderTarget();
        // Defensive copy of the world view-rotation matrix (roll/pitch/yaw only, no camera translation)
        Matrix4f viewRotCopy = (poseStack != null) ? new Matrix4f(poseStack.last().pose()) : new Matrix4f();
        RenderTarget lowRes = Fsr4GlVkPipeline.beginWorldRender(
            nativeMain, camera, viewRotCopy, projectionMatrix, this.getDepthFar()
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

        if (swapped || Fsr4GlVkPipeline.isActiveThisFrame()) {
            this.rdna4boost$nativeMain = nativeMain;
            this.rdna4boost$lowResTarget = lowRes;
            this.rdna4boost$activeProjMat = projectionMatrix;
            this.rdna4boost$swappedMainTarget = swapped;
            this.rdna4boost$worldFrameOpen = true;
        }

        try {
            original.call(
                levelRenderer, poseStack, partialTick, finishNanoTime,
                renderBlockOutline, camera, gameRenderer, lightTexture, projectionMatrix
            );
        } catch (Throwable t) {
            rdna4boost$abortWorldFrame();
            throw t;
        }
    }

    @WrapOperation(
        method = "renderLevel",
        at = @At(
            value = "INVOKE",
            target = "Lnet/minecraftforge/client/ForgeHooksClient;dispatchRenderStage(Lnet/minecraftforge/client/event/RenderLevelStageEvent$Stage;Lnet/minecraft/client/renderer/LevelRenderer;Lcom/mojang/blaze3d/vertex/PoseStack;Lorg/joml/Matrix4f;ILnet/minecraft/client/Camera;Lnet/minecraft/client/renderer/culling/Frustum;)V",
            remap = false
        )
    )
    private void rdna4boost$wrapAfterLevelStage(
        RenderLevelStageEvent.Stage stage,
        LevelRenderer levelRenderer,
        PoseStack poseStack,
        Matrix4f projectionMatrix,
        int renderTick,
        Camera camera,
        Frustum frustum,
        Operation<Void> original
    ) {
        if (!this.rdna4boost$worldFrameOpen) {
            original.call(stage, levelRenderer, poseStack, projectionMatrix, renderTick, camera, frustum);
            return;
        }

        if (this.rdna4boost$swappedMainTarget && this.rdna4boost$lowResTarget != null) {
            // Ensure AFTER_LEVEL mods render into lowResWorldTarget with matching low-res viewport & world depth
            this.rdna4boost$lowResTarget.bindWrite(true);
        }

        try {
            original.call(stage, levelRenderer, poseStack, projectionMatrix, renderTick, camera, frustum);
        } finally {
            rdna4boost$finishWorldFrame(projectionMatrix != null ? projectionMatrix : this.rdna4boost$activeProjMat);
        }
    }

    @Inject(method = "renderLevel", at = @At("RETURN"))
    private void rdna4boost$ensureFrameClosedOnReturn(float partialTick, long finishNanoTime, PoseStack poseStack, CallbackInfo ci) {
        if (this.rdna4boost$worldFrameOpen) {
            rdna4boost$finishWorldFrame(this.rdna4boost$activeProjMat);
        }
    }

    @Unique
    private void rdna4boost$finishWorldFrame(Matrix4f projMat) {
        if (!this.rdna4boost$worldFrameOpen) return;
        RenderTarget nativeMain = this.rdna4boost$nativeMain;
        boolean swapped = this.rdna4boost$swappedMainTarget;
        rdna4boost$resetFrameTracking();

        try {
            if (swapped && nativeMain != null && this.minecraft instanceof Rdna4MainTargetAccessor accessor) {
                accessor.rdna4boost$setMainRenderTarget(nativeMain);
            }
            Fsr4GlVkPipeline.endWorldRenderAndUpscale(nativeMain, projMat);
        } finally {
            if (projMat != null) {
                this.resetProjectionMatrix(projMat);
            }
            if (nativeMain != null) {
                nativeMain.bindWrite(true);
            }
        }
    }

    @Unique
    private void rdna4boost$abortWorldFrame() {
        if (!this.rdna4boost$worldFrameOpen) return;
        RenderTarget nativeMain = this.rdna4boost$nativeMain;
        Matrix4f projMat = this.rdna4boost$activeProjMat;
        boolean swapped = this.rdna4boost$swappedMainTarget;
        rdna4boost$resetFrameTracking();

        if (swapped && nativeMain != null && this.minecraft instanceof Rdna4MainTargetAccessor accessor) {
            accessor.rdna4boost$setMainRenderTarget(nativeMain);
        }
        Fsr4GlVkPipeline.abortWorldRender(nativeMain, projMat);
        if (projMat != null) {
            this.resetProjectionMatrix(projMat);
        }
    }

    @Unique
    private void rdna4boost$resetFrameTracking() {
        this.rdna4boost$worldFrameOpen = false;
        this.rdna4boost$swappedMainTarget = false;
        this.rdna4boost$nativeMain = null;
        this.rdna4boost$lowResTarget = null;
        this.rdna4boost$activeProjMat = null;
    }

    @Inject(method = "resize", at = @At("TAIL"))
    private void rdna4boost$onResize(int width, int height, CallbackInfo ci) {
        AmdBackendController.recalculateFsr4Resolution();
        Fsr4GlVkPipeline.requestReset();
    }
}
