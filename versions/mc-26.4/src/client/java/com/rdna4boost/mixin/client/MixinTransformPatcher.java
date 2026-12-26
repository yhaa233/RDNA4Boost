package com.rdna4boost.mixin.client;

import com.rdna4boost.shader.AmdRdna4ShaderOptimizer;
import it.unimi.dsi.fastutil.objects.Object2ObjectMap;
import net.irisshaders.iris.gl.blending.AlphaTest;
import net.irisshaders.iris.gl.state.ShaderAttributeInputs;
import net.irisshaders.iris.gl.texture.TextureType;
import net.irisshaders.iris.helpers.Tri;
import net.irisshaders.iris.pipeline.GraphicsBackend;
import net.irisshaders.iris.pipeline.transform.PatchShaderType;
import net.irisshaders.iris.pipeline.transform.TransformPatcher;
import net.irisshaders.iris.shaderpack.texture.TextureStage;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.ModifyVariable;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfoReturnable;

import java.util.EnumMap;
import java.util.Map;
import java.util.Set;

@Mixin(value = TransformPatcher.class, remap = false)
public final class MixinTransformPatcher {

    @Inject(method = "patchSodium", at = @At("RETURN"), cancellable = true)
    private static void rdna4boost$optimizeSodiumGbuffer(
        String name, String vertex, String geometry, String tessControl, String tessEval, String fragment,
        AlphaTest alpha, Object2ObjectMap<Tri<String, TextureType, TextureStage>, String> textureMap,
        Set<String> textureOverrides, boolean hasChunkOffset, CallbackInfoReturnable<Map<PatchShaderType, String>> cir
    ) {
        Map<PatchShaderType, String> orig = cir.getReturnValue();
        if (orig == null || orig.isEmpty()) return;
        Map<PatchShaderType, String> mutable = new EnumMap<>(PatchShaderType.class);
        mutable.putAll(orig);
        if (GraphicsBackend.isOpenGL()) {
            String[] lowered = AmdRdna4ShaderOptimizer.tryEliminateTerrainGeometryShader(
                name, mutable.get(PatchShaderType.VERTEX), mutable.get(PatchShaderType.GEOMETRY), mutable.get(PatchShaderType.FRAGMENT));
            if (lowered != null) {
                mutable.remove(PatchShaderType.GEOMETRY);
                mutable.put(PatchShaderType.FRAGMENT, lowered[1]);
            }
        }
        AmdRdna4ShaderOptimizer.optimizeGbufferMipLod(name, mutable);
        cir.setReturnValue(mutable);
    }

    @Inject(method = "patchVanilla", at = @At("RETURN"), cancellable = true)
    private static void rdna4boost$optimizeVanillaGbuffer(
        String name, String vertex, String geometry, String tessControl, String tessEval, String fragment,
        AlphaTest alpha, boolean isLines, boolean hasChunkOffset, boolean isGlint, ShaderAttributeInputs inputs,
        Object2ObjectMap<Tri<String, TextureType, TextureStage>, String> textureMap,
        Set<String> textureOverrides, CallbackInfoReturnable<Map<PatchShaderType, String>> cir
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
        String name, String vertex, String geometry, String fragment, TextureStage stage,
        Object2ObjectMap<Tri<String, TextureType, TextureStage>, String> textureMap,
        Set<String> textureOverrides, CallbackInfoReturnable<Map<PatchShaderType, String>> cir
    ) {
        Map<PatchShaderType, String> orig = cir.getReturnValue();
        if (orig == null || orig.isEmpty()) return;
        Map<PatchShaderType, String> mutable = new EnumMap<>(PatchShaderType.class);
        mutable.putAll(orig);
        AmdRdna4ShaderOptimizer.optimizeShaderMap(name, mutable, GraphicsBackend.isOpenGL());
        cir.setReturnValue(mutable);
    }

    @Inject(method = "patchCompute", at = @At("RETURN"), cancellable = true)
    private static void rdna4boost$optimizeCompute(
        String name, String compute, TextureStage stage,
        Object2ObjectMap<Tri<String, TextureType, TextureStage>, String> textureMap,
        Set<String> textureOverrides, CallbackInfoReturnable<String> cir
    ) {
        String orig = cir.getReturnValue();
        if (orig == null || orig.isEmpty()) return;
        String opt = AmdRdna4ShaderOptimizer.optimizeSingleSource(name + ":COMPUTE", orig, GraphicsBackend.isOpenGL());
        if (!opt.equals(orig)) cir.setReturnValue(opt);
    }
}
