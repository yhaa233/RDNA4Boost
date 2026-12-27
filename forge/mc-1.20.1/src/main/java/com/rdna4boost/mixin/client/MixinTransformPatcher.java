package com.rdna4boost.mixin.client;

import com.llamalad7.mixinextras.injector.wrapoperation.Operation;
import com.llamalad7.mixinextras.injector.wrapoperation.WrapOperation;
import com.rdna4boost.shader.AmdRdna4ShaderOptimizer;
import it.unimi.dsi.fastutil.objects.Object2ObjectMap;
import net.irisshaders.iris.gl.blending.AlphaTest;
import net.irisshaders.iris.gl.state.ShaderAttributeInputs;
import net.irisshaders.iris.gl.texture.TextureType;
import net.irisshaders.iris.helpers.Tri;
import net.irisshaders.iris.pipeline.transform.PatchShaderType;
import net.irisshaders.iris.pipeline.transform.TransformPatcher;
import net.irisshaders.iris.pipeline.transform.parameter.Parameters;
import net.irisshaders.iris.shaderpack.texture.TextureStage;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfoReturnable;

import java.util.EnumMap;
import java.util.Map;

/**
 * Maps AMD RDNA 4 GLSL optimizations onto Oculus 1.8.0's TransformPatcher.
 * Note: Oculus 1.8.0's patchSodium() accepts 9 parameters (including ShaderAttributeInputs),
 * matching Embeddium 0.3.31's SodiumTerrainPipeline shader patching path.
 */
@Mixin(value = TransformPatcher.class, remap = false)
public final class MixinTransformPatcher {

    @WrapOperation(
        method = { "patchSodium", "patchVanilla" },
        at = @At(
            value = "INVOKE",
            target = "Lnet/irisshaders/iris/pipeline/transform/TransformPatcher;transform(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Lnet/irisshaders/iris/pipeline/transform/parameter/Parameters;)Ljava/util/Map;"
        )
    )
    private static Map<PatchShaderType, String> rdna4boost$eliminateTerrainGs(
        String name,
        String vertex,
        String geometry,
        String tessControl,
        String tessEval,
        String fragment,
        Parameters parameters,
        Operation<Map<PatchShaderType, String>> original
    ) {
        String[] rewritten = AmdRdna4ShaderOptimizer.tryEliminateTerrainGeometryShader(name, vertex, geometry, fragment);
        if (rewritten != null) {
            geometry = rewritten[0];
            fragment = rewritten[1];
        }
        return original.call(name, vertex, geometry, tessControl, tessEval, fragment, parameters);
    }

    @Inject(method = "patchSodium", at = @At("RETURN"), cancellable = true)
    private static void rdna4boost$optimizeSodiumGbuffer(
        String name,
        String vertex,
        String geometry,
        String tessControl,
        String tessEval,
        String fragment,
        AlphaTest alpha,
        ShaderAttributeInputs inputs,
        Object2ObjectMap<Tri<String, TextureType, TextureStage>, String> textureMap,
        CallbackInfoReturnable<Map<PatchShaderType, String>> cir
    ) {
        Map<PatchShaderType, String> orig = cir.getReturnValue();
        if (orig == null || orig.isEmpty()) return;
        Map<PatchShaderType, String> mutable = new EnumMap<>(PatchShaderType.class);
        mutable.putAll(orig);
        AmdRdna4ShaderOptimizer.optimizeGbufferMipLod(name, mutable);
        cir.setReturnValue(mutable);
    }

    @Inject(method = "patchVanilla", at = @At("RETURN"), cancellable = true)
    private static void rdna4boost$optimizeVanillaGbuffer(
        String name,
        String vertex,
        String geometry,
        String tessControl,
        String tessEval,
        String fragment,
        AlphaTest alpha,
        boolean isLines,
        boolean hasChunkOffset,
        ShaderAttributeInputs inputs,
        Object2ObjectMap<Tri<String, TextureType, TextureStage>, String> textureMap,
        CallbackInfoReturnable<Map<PatchShaderType, String>> cir
    ) {
        Map<PatchShaderType, String> orig = cir.getReturnValue();
        if (orig == null || orig.isEmpty()) return;
        Map<PatchShaderType, String> mutable = new EnumMap<>(PatchShaderType.class);
        mutable.putAll(orig);
        AmdRdna4ShaderOptimizer.optimizeGbufferMipLod(name, mutable);
        cir.setReturnValue(mutable);
    }

    @Inject(method = "patchComposite", at = @At("RETURN"), cancellable = true)
    private static void rdna4boost$optimizeComposite(
        String name,
        String vertex,
        String geometry,
        String fragment,
        TextureStage stage,
        Object2ObjectMap<Tri<String, TextureType, TextureStage>, String> textureMap,
        CallbackInfoReturnable<Map<PatchShaderType, String>> cir
    ) {
        Map<PatchShaderType, String> orig = cir.getReturnValue();
        if (orig == null || orig.isEmpty()) return;
        Map<PatchShaderType, String> mutable = new EnumMap<>(PatchShaderType.class);
        mutable.putAll(orig);
        AmdRdna4ShaderOptimizer.optimizeShaderMap(name, mutable, true);
        cir.setReturnValue(mutable);
    }

    @Inject(method = "patchCompute", at = @At("RETURN"), cancellable = true)
    private static void rdna4boost$optimizeCompute(
        String name,
        String compute,
        TextureStage stage,
        Object2ObjectMap<Tri<String, TextureType, TextureStage>, String> textureMap,
        CallbackInfoReturnable<String> cir
    ) {
        String orig = cir.getReturnValue();
        if (orig == null || orig.isEmpty()) return;
        String opt = AmdRdna4ShaderOptimizer.optimizeSingleSource(name + ":COMPUTE", orig, true);
        if (!opt.equals(orig)) {
            cir.setReturnValue(opt);
        }
    }
}
