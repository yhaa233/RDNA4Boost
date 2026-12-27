package com.rdna4boost.mixin.client;

import com.rdna4boost.profiler.IrisPassProfiler;
import net.irisshaders.iris.pipeline.CompositeRenderer;
import net.irisshaders.iris.shaderpack.texture.TextureStage;
import org.spongepowered.asm.mixin.Final;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.Unique;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/**
 * Oculus 1.8.0 CompositeRenderer exposes TextureStage textureStage (BEGIN, PREPARE, DEFERRED,
 * COMPOSITE_AND_FINAL) instead of Iris 1.8.14's CompositePass enum and does not invoke
 * GLDebug.pushGroup/popGroup in renderAll(). Profile each composite stage cleanly via GPU timestamps.
 */
@Mixin(value = CompositeRenderer.class, remap = false)
public final class MixinCompositeRenderer {

    @Shadow @Final
    private TextureStage textureStage;

    @Unique
    private String rdna4boost$stagePassName() {
        if (this.textureStage == null) return "GPU:COMPOSITE";
        return (this.textureStage == TextureStage.COMPOSITE_AND_FINAL)
            ? "GPU:COMPOSITE"
            : ("GPU:" + this.textureStage.name());
    }

    @Inject(method = "renderAll", at = @At("HEAD"))
    private void rdna4boost$compositeHead(CallbackInfo ci) {
        IrisPassProfiler.beginGpuPass(rdna4boost$stagePassName());
    }

    @Inject(method = "renderAll", at = @At("RETURN"))
    private void rdna4boost$compositeTail(CallbackInfo ci) {
        IrisPassProfiler.endGpuPass(rdna4boost$stagePassName());
    }
}
