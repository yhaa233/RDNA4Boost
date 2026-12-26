package com.rdna4boost.backend;

import net.neoforged.fml.ModList;
import net.neoforged.fml.loading.LoadingModList;

public final class IrisStateBridge {
    private static final boolean IRIS_LOADED = detectIrisLoaded();

    private static boolean detectIrisLoaded() {
        ModList modList = ModList.get();
        if (modList != null) {
            return modList.isLoaded("iris");
        }
        LoadingModList loadingModList = LoadingModList.get();
        return loadingModList != null && loadingModList.getModFileById("iris") != null;
    }

    public static boolean isIrisLoaded() { return IRIS_LOADED; }

    public static boolean isShadersActive() {
        if (!IRIS_LOADED) return false;
        return IrisHelper.isShaderPackInUse();
    }

    private static final class IrisHelper {
        static boolean isShaderPackInUse() {
            try {
                return net.irisshaders.iris.api.v0.IrisApi.getInstance().isShaderPackInUse();
            } catch (Throwable ignored) {
                return false;
            }
        }
    }
}
