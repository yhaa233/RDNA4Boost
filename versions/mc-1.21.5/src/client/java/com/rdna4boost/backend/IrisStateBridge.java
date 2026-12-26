package com.rdna4boost.backend;

import net.fabricmc.loader.api.FabricLoader;

public final class IrisStateBridge {
    private static final boolean IRIS_LOADED = FabricLoader.getInstance().isModLoaded("iris");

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
