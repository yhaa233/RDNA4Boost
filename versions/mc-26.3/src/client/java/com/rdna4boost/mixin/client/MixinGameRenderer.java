package com.rdna4boost.mixin.client;

import com.mojang.blaze3d.pipeline.RenderTarget;
import com.rdna4boost.backend.AmdBackendController;
import com.rdna4boost.backend.Fsr4DualPipeline;
import net.minecraft.client.renderer.GameRenderer;
import net.minecraft.client.renderer.state.GameRenderState;
import net.minecraft.client.renderer.state.OptionsRenderState;
import net.minecraft.client.renderer.state.level.CameraRenderState;
import net.minecraft.client.renderer.state.level.PlayerRenderState;
import org.spongepowered.asm.mixin.Final;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Mutable;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.Unique;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(GameRenderer.class)
public final class MixinGameRenderer {

    @Shadow @Final @Mutable private RenderTarget mainRenderTarget;
    @Shadow @Final private GameRenderState gameRenderState;

    @Unique private RenderTarget rdna4boost$savedMainTarget = null;

    @Inject(method = "render", at = @At("HEAD"))
    private void rdna4boost$onFrameBegin(CallbackInfo ci) {
        Fsr4DualPipeline.setLastNativeMainTarget(this.mainRenderTarget);
        AmdBackendController.onFrameBegin();
    }

    @Inject(method = "renderLevel", at = @At("HEAD"))
    private void rdna4boost$onRenderLevelBegin(CallbackInfo ci) {
        CameraRenderState camState = (gameRenderState != null && gameRenderState.levelRenderState != null)
            ? gameRenderState.levelRenderState.cameraRenderState : null;
        RenderTarget lowRes = Fsr4DualPipeline.beginWorldRender(this.mainRenderTarget, camState);
        if (lowRes != null) {
            this.rdna4boost$savedMainTarget = this.mainRenderTarget;
            this.mainRenderTarget = lowRes;
        }
    }

    @Inject(method = "render3dHud", at = @At("HEAD"))
    private void rdna4boost$beforeRender3dHud(
        CameraRenderState cameraRenderState, PlayerRenderState playerRenderState,
        OptionsRenderState optionsRenderState, boolean renderHand, CallbackInfo ci
    ) {
        rdna4boost$finishWorldAndRunFsr4();
    }

    @Inject(method = "renderLevel", at = @At("RETURN"))
    private void rdna4boost$onRenderLevelEnd(CallbackInfo ci) {
        rdna4boost$finishWorldAndRunFsr4();
    }

    @Unique
    private void rdna4boost$finishWorldAndRunFsr4() {
        RenderTarget nativeMain = null;
        if (this.rdna4boost$savedMainTarget != null) {
            nativeMain = this.rdna4boost$savedMainTarget;
            this.mainRenderTarget = nativeMain;
            this.rdna4boost$savedMainTarget = null;
        } else if (Fsr4DualPipeline.isActiveThisFrame()) {
            nativeMain = this.mainRenderTarget;
        }

        if (nativeMain != null) {
            CameraRenderState camState = (gameRenderState != null && gameRenderState.levelRenderState != null)
                ? gameRenderState.levelRenderState.cameraRenderState : null;
            Fsr4DualPipeline.endWorldRenderAndUpscale(nativeMain, camState);
        }
    }

    @Inject(method = "render", at = @At("RETURN"))
    private void rdna4boost$onFrameEnd(CallbackInfo ci) {
        if (this.rdna4boost$savedMainTarget != null) {
            this.mainRenderTarget = this.rdna4boost$savedMainTarget;
            this.rdna4boost$savedMainTarget = null;
        }
        AmdBackendController.onFrameEnd();
    }

    @Inject(method = "resize", at = @At("TAIL"))
    private void rdna4boost$onResize(int width, int height, CallbackInfo ci) {
        AmdBackendController.recalculateFsr4Resolution();
        Fsr4DualPipeline.requestReset();
    }
}
