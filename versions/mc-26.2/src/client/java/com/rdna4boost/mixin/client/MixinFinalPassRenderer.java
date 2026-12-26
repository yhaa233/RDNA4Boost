package com.rdna4boost.mixin.client;

import com.rdna4boost.profiler.IrisPassProfiler;
import net.irisshaders.iris.pipeline.FinalPassRenderer;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(value = FinalPassRenderer.class, remap = false)
public final class MixinFinalPassRenderer {

    @Inject(method = "renderFinalPass", at = @At("HEAD"))
    private void rdna4boost$finalHead(CallbackInfo ci) {
        IrisPassProfiler.beginGpuPass("GPU:FINAL");
    }

    @Inject(method = "renderFinalPass", at = @At("RETURN"))
    private void rdna4boost$finalTail(CallbackInfo ci) {
        IrisPassProfiler.endGpuPass("GPU:FINAL");
    }
}
