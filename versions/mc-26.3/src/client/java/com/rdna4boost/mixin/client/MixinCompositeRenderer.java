package com.rdna4boost.mixin.client;

import com.rdna4boost.profiler.IrisPassProfiler;
import net.irisshaders.iris.pipeline.CompositePass;
import net.irisshaders.iris.pipeline.CompositeRenderer;
import org.spongepowered.asm.mixin.Final;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(value = CompositeRenderer.class, remap = false)
public final class MixinCompositeRenderer {

    @Shadow @Final private CompositePass compositePass;

    @Inject(method = "renderAll", at = @At("HEAD"))
    private void rdna4boost$compositeHead(CallbackInfo ci) {
        IrisPassProfiler.beginPass("Iris:" + compositePass.name());
    }

    @Inject(method = "renderAll", at = @At("RETURN"))
    private void rdna4boost$compositeTail(CallbackInfo ci) {
        IrisPassProfiler.endPass("Iris:" + compositePass.name());
    }
}
