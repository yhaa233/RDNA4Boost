package com.rdna4boost.mixin.client;

import com.rdna4boost.backend.Fsr4DualPipeline;
import net.irisshaders.iris.gl.uniform.UniformHolder;
import net.irisshaders.iris.gl.uniform.UniformUpdateFrequency;
import net.irisshaders.iris.uniforms.ViewportUniforms;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(value = ViewportUniforms.class, remap = false)
public final class MixinViewportUniforms {

    @Inject(method = "addViewportUniforms", at = @At("TAIL"))
    private static void rdna4boost$addFsrUniforms(UniformHolder uniforms, CallbackInfo ci) {
        uniforms.uniform1f(
            UniformUpdateFrequency.PER_FRAME,
            "rdna4FsrGradScale",
            Fsr4DualPipeline::getActiveShaderGradScale
        );
    }
}
