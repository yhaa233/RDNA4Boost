package com.rdna4boost.mixin.client;

import com.rdna4boost.backend.Fsr4GlVkPipeline;
import com.rdna4boost.profiler.IrisPassProfiler;
import com.rdna4boost.shader.AmdRdna4ShaderOptimizer;
import net.irisshaders.iris.mixin.LevelRendererAccessor;
import net.irisshaders.iris.pipeline.IrisRenderingPipeline;
import net.irisshaders.iris.targets.DepthTexture;
import net.irisshaders.iris.targets.RenderTargets;
import net.minecraft.client.Camera;
import org.spongepowered.asm.mixin.Final;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(value = IrisRenderingPipeline.class, remap = false)
public final class MixinIrisRenderingPipeline {

    @Shadow @Final
    private RenderTargets renderTargets;

    @Inject(method = "<init>", at = @At("HEAD"))
    private static void rdna4boost$onPipelineReload(CallbackInfo ci) {
        AmdRdna4ShaderOptimizer.resetCounters();
    }

    @Inject(method = "beginLevelRendering", at = @At("HEAD"))
    private void rdna4boost$beginLevelHead(CallbackInfo ci) {
        IrisPassProfiler.beginGpuPass("GPU:WorldTotal");
        IrisPassProfiler.beginPass("CPU:WorldTotal");
    }

    @Inject(method = "renderShadows", at = @At("HEAD"), require = 0)
    private void rdna4boost$shadowsHead(LevelRendererAccessor levelRenderer, Camera camera, CallbackInfo ci) {
        IrisPassProfiler.beginGpuPass("GPU:ShadowPass");
    }

    @Inject(method = "renderShadows", at = @At("RETURN"), require = 0)
    private void rdna4boost$shadowsTail(LevelRendererAccessor levelRenderer, Camera camera, CallbackInfo ci) {
        IrisPassProfiler.endGpuPass("GPU:ShadowPass");
        IrisPassProfiler.beginGpuPass("GPU:Terrain+GBuf");
    }

    @Inject(method = "beginTranslucents", at = @At("HEAD"), require = 0)
    private void rdna4boost$translucentsHead(CallbackInfo ci) {
        IrisPassProfiler.endGpuPass("GPU:Terrain+GBuf");
        IrisPassProfiler.beginGpuPass("GPU:Translucent");
    }

    @Inject(method = "finalizeLevelRendering", at = @At("HEAD"))
    private void rdna4boost$finalizeHead(CallbackInfo ci) {
        IrisPassProfiler.endGpuPass("GPU:Translucent");
        if (this.renderTargets != null) {
            DepthTexture noHand = this.renderTargets.getDepthTextureNoHand();
            if (noHand != null) {
                Fsr4GlVkPipeline.setIrisNoHandDepthTexture(
                    noHand.getTextureId(),
                    this.renderTargets.getCurrentWidth(),
                    this.renderTargets.getCurrentHeight()
                );
            }
        }
    }

    @Inject(method = "finalizeLevelRendering", at = @At("RETURN"))
    private void rdna4boost$finalizeTail(CallbackInfo ci) {
        IrisPassProfiler.endGpuPass("GPU:WorldTotal");
        IrisPassProfiler.endPass("CPU:WorldTotal");
    }
}
