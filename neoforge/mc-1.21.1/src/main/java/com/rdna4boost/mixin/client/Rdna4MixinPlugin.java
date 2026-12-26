package com.rdna4boost.mixin.client;

import net.neoforged.fml.loading.LoadingModList;
import org.objectweb.asm.tree.ClassNode;
import org.spongepowered.asm.mixin.extensibility.IMixinConfigPlugin;
import org.spongepowered.asm.mixin.extensibility.IMixinInfo;

import java.util.List;
import java.util.Set;

/**
 * Early-stage Mixin configuration plugin for NeoForge 1.21.1.
 * Uses LoadingModList (which is initialized prior to Mixin config registration)
 * without loading any Iris or Minecraft client rendering classes.
 */
public final class Rdna4MixinPlugin implements IMixinConfigPlugin {
    private boolean irisLoaded;

    @Override
    public void onLoad(String mixinPackage) {
        LoadingModList loadingModList = LoadingModList.get();
        this.irisLoaded = loadingModList != null && loadingModList.getModFileById("iris") != null;
    }

    @Override public String getRefMapperConfig() { return null; }

    @Override
    public boolean shouldApplyMixin(String targetClassName, String mixinClassName) {
        if (targetClassName.startsWith("net.irisshaders.iris.")) {
            return irisLoaded;
        }
        return true;
    }

    @Override public void acceptTargets(Set<String> myTargets, Set<String> otherTargets) {}
    @Override public List<String> getMixins() { return null; }
    @Override public void preApply(String targetClassName, ClassNode targetClass, String mixinClassName, IMixinInfo mixinInfo) {}
    @Override public void postApply(String targetClassName, ClassNode targetClass, String mixinClassName, IMixinInfo mixinInfo) {}
}
