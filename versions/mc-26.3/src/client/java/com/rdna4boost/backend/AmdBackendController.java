package com.rdna4boost.backend;

import com.mojang.blaze3d.systems.RenderSystem;
import com.mojang.renderpearl.api.device.GpuDevice;
import com.mojang.renderpearl.backend.api.GpuDeviceBackend;
import com.mojang.renderpearl.backend.vulkan.VulkanDevice;
import com.mojang.renderpearl.frontend.FrontendGpuDevice;
import com.rdna4boost.Rdna4BoostClient;
import com.rdna4boost.api.*;
import com.rdna4boost.config.Rdna4Config;
import com.rdna4boost.core.AmdBackendControllerCore;
import com.rdna4boost.nativebridge.NativeAmdBridge;
import com.rdna4boost.profiler.IrisPassProfiler;
import net.minecraft.client.Minecraft;
import net.minecraft.client.PreferredGraphicsApi;
import org.lwjgl.PointerBuffer;
import org.lwjgl.opengl.GL15C;
import org.lwjgl.opengl.GL33C;
import org.lwjgl.sdl.SDLProperties;
import org.lwjgl.sdl.SDLVideo;
import org.lwjgl.system.MemoryStack;
import org.lwjgl.vulkan.VK10;
import org.lwjgl.vulkan.VkDevice;
import org.lwjgl.vulkan.VkPhysicalDevice;

import java.lang.reflect.Field;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;

/**
 * MC 26.3 dual-backend controller bridging RenderPearl (VulkanDevice & GlDevice) + SDL3
 * to the shared AmdBackendControllerCore.
 */
public final class AmdBackendController {

    private record ReservedQueues(int family, int asyncIdx, int presentIdx) {}
    private static final Map<Long, ReservedQueues> reservedQueues = new ConcurrentHashMap<>();

    private static volatile boolean earlyVulkanAttached = false;
    private static volatile boolean renderGpuBound = false;
    private static volatile VulkanDevice attachedVulkanDevice = null;

    public static void registerVersionAdapters() {
        PlatformWindowAdapter windowAdapter = new PlatformWindowAdapter() {
            @Override
            public long getWin32Hwnd() {
                Minecraft mc = Minecraft.getInstance();
                if (mc == null || mc.getWindow() == null) return 0L;
                long sdlWin = mc.getWindow().handle();
                if (sdlWin == 0L) return 0L;
                try {
                    int props = SDLVideo.SDL_GetWindowProperties(sdlWin);
                    if (props != 0) {
                        return SDLProperties.SDL_GetPointerProperty(props, SDLVideo.SDL_PROP_WINDOW_WIN32_HWND_POINTER, 0L);
                    }
                } catch (Throwable t) {
                    Rdna4BoostClient.LOGGER.warn("[RDNA4Boost] Failed querying SDL3 Win32 HWND: {}", t.getMessage());
                }
                return 0L;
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
                GpuDevice dev = RenderSystem.tryGetDevice();
                if (dev == null) return ActiveBackend.UNKNOWN;
                GpuDeviceBackend backend = unwrapBackend(dev);
                if (backend instanceof VulkanDevice vkDev) {
                    ensureVulkanAttachedEarly(vkDev);
                    return ActiveBackend.VULKAN_DIRECT;
                }
                // RenderPearl OpenGL backend -> wire async GL_TIMESTAMP hooks for IrisPassProfiler
                IrisPassProfiler.configure(null, new GpuTimerHooks() {
                    @Override public void genQueries(int[] q) { GL15C.glGenQueries(q); }
                    @Override public void queryTimestamp(int id) { GL33C.glQueryCounter(id, GL33C.GL_TIMESTAMP); }
                    @Override public boolean isResultAvailable(int id) { return GL15C.glGetQueryObjecti(id, GL15C.GL_QUERY_RESULT_AVAILABLE) != 0; }
                    @Override public long getQueryResultUi64(int id) { return GL33C.glGetQueryObjectui64(id, GL15C.GL_QUERY_RESULT); }
                });
                return ActiveBackend.OPENGL_INTEROP;
            }

            @Override
            public String getDeviceNameFromMc() {
                GpuDevice dev = RenderSystem.tryGetDevice();
                return (dev != null && dev.getDeviceInfo() != null) ? dev.getDeviceInfo().name() : "Unknown";
            }

            @Override
            public DepthMode getDepthMode() {
                // Verified via javap: RenderPearl 26.3 uses Reversed-Z [1..0] in BOTH Vulkan and OpenGL (glClipControl ZERO_TO_ONE, clear=0.0)
                return DepthMode.REVERSED_Z;
            }

            @Override
            public boolean supportsBackendSelection() { return true; }

            @Override
            public BackendPreference getPreferredBackend() {
                Minecraft mc = Minecraft.getInstance();
                if (mc == null || mc.options == null) return BackendPreference.DEFAULT;
                PreferredGraphicsApi api = mc.options.preferredGraphicsBackend().get();
                if (api == PreferredGraphicsApi.VULKAN) return BackendPreference.VULKAN;
                if (api == PreferredGraphicsApi.OPENGL) return BackendPreference.OPENGL;
                return BackendPreference.DEFAULT;
            }

            @Override
            public boolean setPreferredBackend(BackendPreference preference) {
                Minecraft mc = Minecraft.getInstance();
                if (mc == null || mc.options == null || preference == null) return false;
                PreferredGraphicsApi target = switch (preference) {
                    case VULKAN -> PreferredGraphicsApi.VULKAN;
                    case OPENGL -> PreferredGraphicsApi.OPENGL;
                    case DEFAULT -> PreferredGraphicsApi.DEFAULT;
                };
                mc.options.preferredGraphicsBackend().set(target);
                mc.options.save();
                return true;
            }
        };

        WorldRenderAdapter worldAdapter = new WorldRenderAdapter() {
            @Override public void requestReset() { Fsr4DualPipeline.requestReset(); }
            @Override public void suspendIdle() { Fsr4DualPipeline.suspendIdle(); }
            @Override public void shutdown() { Fsr4DualPipeline.shutdown(); }
            @Override public boolean isLastFrameRanFsr4() { return Fsr4DualPipeline.isLastFrameRanFsr4(); }
            @Override public int getLastDispatchRc() { return Fsr4DualPipeline.getLastDispatchRc(); }
        };

        PresentAdapter presentAdapter = new PresentAdapter() {
            @Override public boolean tryPresentViaVulkanFg() { return Fsr4DualPipeline.tryPresentViaVulkanFg(); }
            @Override public void setPresenterVisible(boolean visible) { NativeAmdBridge.setPresenterVisible(visible); }
        };

        IrisBridgeAdapter irisAdapter = IrisStateBridge::isShadersActive;

        AmdBackendControllerCore.registerAdapters(windowAdapter, runtimeAdapter, worldAdapter, presentAdapter, irisAdapter);
    }

    public static void reserveFgQueues(long physical, int family, int asyncIdx, int presentIdx) {
        if (family < 0) reservedQueues.remove(physical);
        else reservedQueues.put(physical, new ReservedQueues(family, asyncIdx, presentIdx));
    }

    public static synchronized void ensureVulkanAttachedEarly(VulkanDevice vkDev) {
        if (vkDev == null || AmdBackendControllerCore.isShuttingDown()) return;
        if (!NativeAmdBridge.ensureLoaded()) return;

        boolean sdkLoaded = NativeAmdBridge.loadFsr4Sdk() == 0;
        if (!earlyVulkanAttached || attachedVulkanDevice != vkDev) {
            attachedVulkanDevice = vkDev;
            attachToNativeVulkanDevice(vkDev, sdkLoaded);
            earlyVulkanAttached = true;
        }
    }

    private static void attachToNativeVulkanDevice(VulkanDevice vkDev, boolean sdkLoaded) {
        try {
            renderGpuBound = false;
            VkDevice lwjglDevice = vkDev.vkDevice();
            VkPhysicalDevice lwjglPhysDev = lwjglDevice.getPhysicalDevice();
            long vkDevAddr = lwjglDevice.address();
            long vkPhysAddr = lwjglPhysDev.address();

            var gq = vkDev.graphicsQueue();
            if (gq == null || !NativeAmdBridge.bindRenderGpu(lwjglPhysDev.getInstance().address(), vkPhysAddr, gq.queueFamilyIndex())) {
                AmdBackendControllerCore.markEarlyVulkanAttached(false, sdkLoaded, false, "AMD Vulkan device unavailable", "Not Loaded", 0, -1);
                return;
            }
            var cq = vkDev.computeQueue();
            var tq = vkDev.transferQueue();
            NativeAmdBridge.fgSetQueues(
                gq.vkQueue() != null ? gq.vkQueue().address() : 0L, gq.queueFamilyIndex(),
                cq != null && cq.vkQueue() != null ? cq.vkQueue().address() : 0L, cq != null ? cq.queueFamilyIndex() : 0,
                tq != null && tq.vkQueue() != null ? tq.vkQueue().address() : 0L, tq != null ? tq.queueFamilyIndex() : 0
            );

            ReservedQueues queues = reservedQueues.get(vkPhysAddr);
            if (queues != null && queues.asyncIdx() >= 0) {
                try (MemoryStack stack = MemoryStack.stackPush()) {
                    PointerBuffer pQ = stack.mallocPointer(1);
                    VK10.vkGetDeviceQueue(lwjglDevice, queues.family(), queues.asyncIdx(), pQ);
                    long fgCompHandle = pQ.get(0);
                    if (fgCompHandle != 0L) NativeAmdBridge.fgSetAsyncComputeQueue(fgCompHandle, queues.family());
                }
            }
            if (queues != null && queues.presentIdx() >= 0) {
                try (MemoryStack stack = MemoryStack.stackPush()) {
                    PointerBuffer pQ = stack.mallocPointer(1);
                    VK10.vkGetDeviceQueue(lwjglDevice, queues.family(), queues.presentIdx(), pQ);
                    long fgPresHandle = pQ.get(0);
                    if (fgPresHandle != 0L) NativeAmdBridge.fgSetPresentQueue(fgPresHandle, queues.family());
                }
            }

            int alRc = lwjglDevice.getCapabilities().VK_AMD_anti_lag ? NativeAmdBridge.attachAntiLag2(vkDevAddr) : -2;
            boolean antiLagOk = (alRc == 0);

            if (sdkLoaded) {
                var attachment = NativeAmdBridge.attachFsr4Device(vkPhysAddr, vkDevAddr);
                if (attachment.rc() != 0) {
                    AmdBackendControllerCore.markEarlyVulkanAttached(false, true, antiLagOk,
                        "Vulkan attach failed (rc=" + attachment.rc() + ")", "Not Loaded", 0, attachment.rc());
                    return;
                }
                renderGpuBound = true;
                NativeAmdBridge.setFsr4ProviderVersion(Rdna4Config.get().fsr4ModelVersion);
                NativeAmdBridge.ensureBundledMvSpirvUploaded();
                String status = (attachment.version() != null && !attachment.version().isEmpty()) ? attachment.version() : "Attached";
                NativeAmdBridge.FgStatus fgs = NativeAmdBridge.fgGetStatus();
                AmdBackendControllerCore.markEarlyVulkanAttached(true, true, antiLagOk, status, fgs.version(), fgs.state(), fgs.lastRc());
                Rdna4BoostClient.LOGGER.info("[RDNA4Boost] FidelityFX attached to MC 26.3 VkDevice: Upscaler=[{}] FrameGen=[{}] AntiLag2={}",
                    status, fgs.version(), antiLagOk);
            } else {
                AmdBackendControllerCore.markEarlyVulkanAttached(false, false, antiLagOk, "FFX Runtime Missing", "Not Loaded", 0, -3);
            }
        } catch (Throwable t) {
            Rdna4BoostClient.LOGGER.error("[RDNA4Boost] Error attaching to MC VulkanDevice", t);
        }
    }

    private static GpuDeviceBackend unwrapBackend(GpuDevice gpuDevice) {
        if (gpuDevice instanceof FrontendGpuDevice frontend) {
            try {
                Field f = FrontendGpuDevice.class.getDeclaredField("backend");
                f.setAccessible(true);
                return (GpuDeviceBackend) f.get(frontend);
            } catch (Throwable t) {
                Rdna4BoostClient.LOGGER.warn("[RDNA4Boost] Could not unwrap FrontendGpuDevice.backend: {}", t.getMessage());
            }
        }
        return null;
    }

    public static VulkanDevice getVulkanDevice() { return renderGpuBound ? attachedVulkanDevice : null; }
    public static boolean canUseNativeSwapchain(VulkanDevice device) {
        return renderGpuBound && attachedVulkanDevice == device && NativeAmdBridge.isLoaded();
    }

    // Convenience delegates to shared core
    public static void initializeIfNeeded() { AmdBackendControllerCore.initializeIfNeeded(); }
    public static void onFrameBegin() { AmdBackendControllerCore.onFrameBegin(); }
    public static void onInput() { AmdBackendControllerCore.onInput(); }
    public static void beforePresent() { AmdBackendControllerCore.beforePresent(); }
    public static void onFrameEnd() { AmdBackendControllerCore.onFrameEnd(); }
    public static void recalculateFsr4Resolution() { AmdBackendControllerCore.recalculateFsr4Resolution(); }
    public static void onFsr4ConfigChanged() { AmdBackendControllerCore.onFsr4ConfigChanged(); }
    public static void shutdown() { AmdBackendControllerCore.shutdown(); }
    public static ActiveBackend getActiveBackend() { return AmdBackendControllerCore.getActiveBackend(); }
    public static boolean isFgSwapchainActive() { return AmdBackendControllerCore.isFgSwapchainActive(); }
}
