package com.rdna4boost.mixin.client;

import net.minecraftforge.fml.loading.LoadingModList;
import org.objectweb.asm.tree.ClassNode;
import org.spongepowered.asm.mixin.extensibility.IMixinConfigPlugin;
import org.spongepowered.asm.mixin.extensibility.IMixinInfo;

import java.util.List;
import java.util.Set;

/**
 * Early-stage Mixin configuration plugin for Minecraft 1.20.1 Forge.
 * Detects Oculus (modId="oculus", provides="iris") via LoadingModList without
 * loading any Oculus or Minecraft rendering classes.
 */
public final class Rdna4MixinPlugin implements IMixinConfigPlugin {
    private static final Set<String> OCULUS_MIXIN_CLASSES = Set.of(
        "com.rdna4boost.mixin.client.MixinIrisRenderTargets",
        "com.rdna4boost.mixin.client.MixinViewportUniforms",
        "com.rdna4boost.mixin.client.MixinIrisRenderingPipeline",
        "com.rdna4boost.mixin.client.MixinShaderPrinter",
        "com.rdna4boost.mixin.client.MixinCompositeRenderer",
        "com.rdna4boost.mixin.client.MixinFinalPassRenderer",
        "com.rdna4boost.mixin.client.MixinTransformPatcher"
    );

    private boolean oculusLoaded;

    @Override
    public void onLoad(String mixinPackage) {
        LoadingModList loadingModList = LoadingModList.get();
        this.oculusLoaded = loadingModList != null
            && (loadingModList.getModFileById("oculus") != null || loadingModList.getModFileById("iris") != null);
    }

    @Override public String getRefMapperConfig() { return null; }

    @Override
    public boolean shouldApplyMixin(String targetClassName, String mixinClassName) {
        if (OCULUS_MIXIN_CLASSES.contains(mixinClassName) || targetClassName.startsWith("net.irisshaders.iris.")) {
            return oculusLoaded;
        }
        return true;
    }

    @Override public void acceptTargets(Set<String> myTargets, Set<String> otherTargets) {}
    @Override public List<String> getMixins() { return null; }
    @Override public void preApply(String targetClassName, ClassNode targetClass, String mixinClassName, IMixinInfo mixinInfo) {}
    @Override public void postApply(String targetClassName, ClassNode targetClass, String mixinClassName, IMixinInfo mixinInfo) {}
}
