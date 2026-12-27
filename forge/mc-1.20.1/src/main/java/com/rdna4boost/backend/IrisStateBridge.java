package com.rdna4boost.backend;

import net.minecraftforge.fml.ModList;
import net.minecraftforge.fml.loading.LoadingModList;

/**
 * Runtime detection bridge for Oculus (modId="oculus", provides="iris") on Forge 1.20.1.
 * Keeps all net.irisshaders.iris.* references isolated inside OculusHelper so the mod
 * runs cleanly without Oculus installed.
 */
public final class IrisStateBridge {
    private static final boolean OCULUS_LOADED = detectOculusLoaded();

    private static boolean detectOculusLoaded() {
        ModList modList = ModList.get();
        if (modList != null) {
            return modList.isLoaded("oculus") || modList.isLoaded("iris");
        }
        LoadingModList loadingModList = LoadingModList.get();
        return loadingModList != null
            && (loadingModList.getModFileById("oculus") != null || loadingModList.getModFileById("iris") != null);
    }

    public static boolean isIrisLoaded() { return OCULUS_LOADED; }

    public static boolean isShadersActive() {
        if (!OCULUS_LOADED) return false;
        return OculusHelper.isShaderPackInUse();
    }

    private static final class OculusHelper {
        static boolean isShaderPackInUse() {
            try {
                return net.irisshaders.iris.api.v0.IrisApi.getInstance().isShaderPackInUse();
            } catch (Throwable ignored) {
                return false;
            }
        }
    }
}
