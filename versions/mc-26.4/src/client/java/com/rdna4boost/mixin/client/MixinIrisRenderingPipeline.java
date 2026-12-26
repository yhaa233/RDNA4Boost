package com.rdna4boost.mixin.client;

import com.rdna4boost.backend.Fsr4DualPipeline;
import com.rdna4boost.profiler.IrisPassProfiler;
import com.rdna4boost.shader.AmdRdna4ShaderOptimizer;
import net.irisshaders.iris.mixin.LevelRendererAccessor;
import net.irisshaders.iris.pipeline.IrisRenderingPipeline;
import net.irisshaders.iris.targets.RenderTargets;
import net.minecraft.client.Camera;
import net.minecraft.client.renderer.state.level.CameraRenderState;
import org.spongepowered.asm.mixin.Final;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(value = IrisRenderingPipeline.class, remap = false)
public final class MixinIrisRenderingPipeline {

    @Shadow @Final private RenderTargets renderTargets;

    @Inject(method = "<init>", at = @At("HEAD"))
    private static void rdna4boost$onPipelineReload(CallbackInfo ci) {
        AmdRdna4ShaderOptimizer.resetCounters();
    }

    @Inject(method = "beginLevelRendering", at = @At("HEAD"))
    private void rdna4boost$beginLevelHead(CallbackInfo ci) {
        IrisPassProfiler.beginPass("Iris:WorldTotal");
        IrisPassProfiler.beginPass("Iris:BeginLevel");
        IrisPassProfiler.beginGpuPass("GPU:GBuffers");
    }

    @Inject(method = "beginLevelRendering", at = @At("RETURN"))
    private void rdna4boost$beginLevelTail(CallbackInfo ci) {
        IrisPassProfiler.endPass("Iris:BeginLevel");
    }

    @Inject(method = "renderShadows", at = @At("HEAD"))
    private void rdna4boost$shadowsHead(LevelRendererAccessor levelRenderer, Camera camera, CameraRenderState cameraRenderState, CallbackInfo ci) {
        IrisPassProfiler.beginPass("Iris:ShadowPass");
        IrisPassProfiler.beginGpuPass("GPU:Shadow");
    }

    @Inject(method = "renderShadows", at = @At("RETURN"))
    private void rdna4boost$shadowsTail(LevelRendererAccessor levelRenderer, Camera camera, CameraRenderState cameraRenderState, CallbackInfo ci) {
        IrisPassProfiler.endGpuPass("GPU:Shadow");
        IrisPassProfiler.endPass("Iris:ShadowPass");
    }

    @Inject(method = "beginTranslucents", at = @At("HEAD"))
    private void rdna4boost$translucentsHead(CallbackInfo ci) {
        IrisPassProfiler.endGpuPass("GPU:GBuffers");
        IrisPassProfiler.beginPass("Iris:BeginTranslucents");
        IrisPassProfiler.beginGpuPass("GPU:Deferred");
    }

    @Inject(method = "beginTranslucents", at = @At("RETURN"))
    private void rdna4boost$translucentsTail(CallbackInfo ci) {
        IrisPassProfiler.endGpuPass("GPU:Deferred");
        IrisPassProfiler.endPass("Iris:BeginTranslucents");
    }

    @Inject(method = "finalizeLevelRendering", at = @At("HEAD"))
    private void rdna4boost$finalizeHead(CallbackInfo ci) {
        if (this.renderTargets != null) {
            Fsr4DualPipeline.setIrisNoHandDepthTexture(this.renderTargets.getDepthTextureNoHand());
        }
        IrisPassProfiler.beginPass("Iris:FinalizeLevel");
        IrisPassProfiler.beginGpuPass("GPU:Composite");
    }

    @Inject(method = "finalizeLevelRendering", at = @At("RETURN"))
    private void rdna4boost$finalizeTail(CallbackInfo ci) {
        IrisPassProfiler.endGpuPass("GPU:Composite");
        IrisPassProfiler.endPass("Iris:FinalizeLevel");
        IrisPassProfiler.endPass("Iris:WorldTotal");
    }
}
