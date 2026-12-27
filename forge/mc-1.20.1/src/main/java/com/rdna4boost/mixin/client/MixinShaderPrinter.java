package com.rdna4boost.mixin.client;

import com.rdna4boost.shader.AmdRdna4ShaderOptimizer;
import net.irisshaders.iris.pipeline.transform.ShaderPrinter;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(value = ShaderPrinter.class, remap = false)
public abstract class MixinShaderPrinter {
    // Oculus resets its shader numbering before compiling each pipeline. A constructor
    // RETURN injection would erase the counters after compilation on Forge's Mixin 0.8.5.
    @Inject(method = "resetPrintState()V", at = @At("HEAD"))
    private static void rdna4boost$resetOptimizationCounters(CallbackInfo ci) {
        AmdRdna4ShaderOptimizer.resetCounters();
    }
}
