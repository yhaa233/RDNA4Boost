package com.rdna4boost.backend;

import com.rdna4boost.Rdna4BoostClient;
import com.rdna4boost.api.*;
import com.rdna4boost.core.AmdBackendControllerCore;
import com.rdna4boost.nativebridge.NativeAmdBridge;
import net.minecraft.client.Minecraft;
import org.lwjgl.glfw.GLFWNativeWin32;
import org.lwjgl.opengl.GL11C;

public final class AmdBackendController {

    public static void registerVersionAdapters() {
        PlatformWindowAdapter windowAdapter = new PlatformWindowAdapter() {
            @Override
            public long getWin32Hwnd() {
                Minecraft mc = Minecraft.getInstance();
                if (mc == null || mc.getWindow() == null || mc.getWindow().getWindow() == 0L) return 0L;
                try {
                    return GLFWNativeWin32.glfwGetWin32Window(mc.getWindow().getWindow());
                } catch (Throwable t) {
                    Rdna4BoostClient.LOGGER.warn("[RDNA4Boost] Could not get GLFW Win32 HWND: {}", t.getMessage());
                    return 0L;
                }
            }

            @Override
            public int getFramebufferWidth() {
                Minecraft mc = Minecraft.getInstance();
                return (mc != null && mc.getWindow() != null) ? mc.getWindow().getWidth() : 1920;
            }

            @Override
            public int getFramebufferHeight() {
                Minecraft mc = Minecraft.getInstance();
                return (mc != null && mc.getWindow() != null) ? mc.getWindow().getHeight() : 1080;
            }

            @Override
            public boolean isVsyncEnabled() {
                Minecraft mc = Minecraft.getInstance();
                return mc != null && mc.options != null && Boolean.TRUE.equals(mc.options.enableVsync().get());
            }

            @Override
            public boolean isInWorld() {
                Minecraft mc = Minecraft.getInstance();
                return mc != null && mc.level != null;
            }
        };

        BackendRuntimeAdapter runtimeAdapter = new BackendRuntimeAdapter() {
            @Override
            public ActiveBackend detectActiveBackend() {
                Minecraft mc = Minecraft.getInstance();
                if (mc == null || mc.getWindow() == null || mc.getWindow().getWindow() == 0L) return ActiveBackend.UNKNOWN;
                return ActiveBackend.OPENGL_INTEROP;
            }

            @Override
            public String getDeviceNameFromMc() {
                try {
                    String r = GL11C.glGetString(GL11C.GL_RENDERER);
                    if (r != null) return r;
                } catch (Throwable ignored) {}
                return "OpenGL";
            }

            @Override public DepthMode getDepthMode() { return DepthMode.GL_NEG1_TO_1; }
            @Override public boolean supportsBackendSelection() { return false; }
            @Override public BackendPreference getPreferredBackend() { return BackendPreference.OPENGL; }
            @Override public boolean setPreferredBackend(BackendPreference preference) { return false; }
        };

        WorldRenderAdapter worldAdapter = new WorldRenderAdapter() {
            @Override public void requestReset() { Fsr4GlVkPipeline.requestReset(); }
            @Override public void suspendIdle() { Fsr4GlVkPipeline.suspendIdle(); }
            @Override public void shutdown() { Fsr4GlVkPipeline.shutdown(); }
            @Override public boolean isLastFrameRanFsr4() { return Fsr4GlVkPipeline.isLastFrameRanFsr4(); }
            @Override public int getLastDispatchRc() { return Fsr4GlVkPipeline.getLastDispatchRc(); }
        };

        PresentAdapter presentAdapter = new PresentAdapter() {
            @Override public boolean tryPresentViaVulkanFg() { return Fsr4GlVkPipeline.tryPresentViaVulkanFg(); }
            @Override public void setPresenterVisible(boolean visible) { NativeAmdBridge.setPresenterVisible(visible); }
        };

        AmdBackendControllerCore.registerAdapters(windowAdapter, runtimeAdapter, worldAdapter, presentAdapter, IrisStateBridge::isShadersActive);
    }

    public static void initializeIfNeeded() { AmdBackendControllerCore.initializeIfNeeded(); }
    public static void onFrameBegin() { AmdBackendControllerCore.onFrameBegin(); }
    public static void beforePresent() { AmdBackendControllerCore.beforePresent(); }
    public static void onFrameEnd() { AmdBackendControllerCore.onFrameEnd(); }
    public static void recalculateFsr4Resolution() { AmdBackendControllerCore.recalculateFsr4Resolution(); }
    public static void onFsr4ConfigChanged() { AmdBackendControllerCore.onFsr4ConfigChanged(); }
    public static void shutdown() { AmdBackendControllerCore.shutdown(); }
}
