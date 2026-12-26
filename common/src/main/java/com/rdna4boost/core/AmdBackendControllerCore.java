package com.rdna4boost.core;

import com.rdna4boost.api.*;
import com.rdna4boost.config.Rdna4Config;
import com.rdna4boost.nativebridge.NativeAmdBridge;
import com.rdna4boost.profiler.IrisPassProfiler;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.util.Locale;

/**
 * Shared dual-backend state machine, dormancy/auto-suspend controller, Anti-Lag 2 frame marker
 * coordinator, and GPU/VRAM/FrameGen telemetry engine shared by ALL Minecraft versions (1.21.1 - 26.4).
 */
public final class AmdBackendControllerCore {
    private static final Logger LOGGER = LoggerFactory.getLogger("RDNA4Boost");

    private static volatile PlatformWindowAdapter windowAdapter;
    private static volatile BackendRuntimeAdapter runtimeAdapter;
    private static volatile WorldRenderAdapter worldAdapter;
    private static volatile PresentAdapter presentAdapter;
    private static volatile IrisBridgeAdapter irisAdapter;

    private static volatile boolean initialized = false;
    private static volatile boolean shuttingDown = false;
    private static volatile ActiveBackend activeBackend = ActiveBackend.UNKNOWN;
    private static volatile boolean backendReady = false;
    private static volatile boolean fsr4SdkLoaded = false;
    private static volatile boolean antiLag2Attached = false;
    private static volatile NativeAmdBridge.GpuSnapshot gpuSnapshot = null;
    private static volatile String activeDeviceNameFromMc = "Unknown";
    private static volatile boolean runningOnIntegratedGpuWarning = false;

    private static long antiLagFrame = 0L;
    private static boolean antiLagPending = false;
    private static boolean antiLagEnabled = false;
    private static int antiLagMaxFps = 0;

    private static volatile boolean shadersActive = false;
    private static volatile boolean pipelineActive = false;
    private static volatile DormancyReason dormancyReason = DormancyReason.NOT_IN_WORLD;
    private static boolean wasPipelineActive = false;

    private static volatile String fsr4StatusText = "Not Initialized";
    private static volatile String fgVersionText = "Not Loaded";
    private static volatile int fgState = 0; // 0=off/std, 1=FG swapchain ready, 2=FG interpolating 2x
    private static volatile int fgLastRc = 0;

    private static volatile int currentDisplayW = 1920;
    private static volatile int currentDisplayH = 1080;
    private static volatile int currentRenderW = 1920;
    private static volatile int currentRenderH = 1080;
    private static volatile float currentJitterX = 0f;
    private static volatile float currentJitterY = 0f;

    private static volatile long liveVramUsedMiB = 0;
    private static volatile long liveVramBudgetMiB = 0;
    private static volatile int liveGpuPowerWatts = -1;
    private static volatile int liveGpuUsagePct = -1;
    private static volatile int liveGpuTempC = -1;
    private static volatile int liveGpuClockMhz = -1;
    private static long lastVramPollNs = 0L;

    private static long lastPresentCount = 0L;
    private static long lastPresentPollNs = 0L;
    private static volatile double displayPresentFps = 0.0;

    public static void registerAdapters(
        PlatformWindowAdapter window,
        BackendRuntimeAdapter runtime,
        WorldRenderAdapter world,
        PresentAdapter present,
        IrisBridgeAdapter iris
    ) {
        windowAdapter = window;
        runtimeAdapter = runtime;
        worldAdapter = world;
        presentAdapter = present;
        irisAdapter = iris;
    }

    public static void markEarlyVulkanAttached(boolean ready, boolean sdkLoaded, boolean antiLagAttached,
                                               String fsrStatus, String fgVer, int fgSt, int fgRc) {
        activeBackend = ActiveBackend.VULKAN_DIRECT;
        backendReady = ready;
        fsr4SdkLoaded = sdkLoaded;
        antiLag2Attached = antiLagAttached;
        if (fsrStatus != null && !fsrStatus.isEmpty()) fsr4StatusText = fsrStatus;
        if (fgVer != null && !fgVer.isEmpty()) fgVersionText = fgVer;
        fgState = fgSt;
        fgLastRc = fgRc;
    }

    public static void initializeIfNeeded() {
        if (initialized || shuttingDown) return;
        PlatformWindowAdapter win = windowAdapter;
        BackendRuntimeAdapter rt = runtimeAdapter;
        if (win == null || rt == null) return;

        ActiveBackend detected = rt.detectActiveBackend();
        if (detected == ActiveBackend.UNKNOWN) return;

        initialized = true;
        activeBackend = detected;
        Rdna4Config cfg = Rdna4Config.get();

        if (!NativeAmdBridge.ensureLoaded()) {
            fsr4StatusText = "Native Err: " + NativeAmdBridge.getLoadError();
            dormancyReason = DormancyReason.BACKEND_UNAVAILABLE;
            return;
        }

        if (cfg.boostRenderThread) {
            int boostFlags = NativeAmdBridge.boostRenderThread();
            LOGGER.info("[RDNA4Boost] Render thread MMCSS priority boost flags=0x{}", Integer.toHexString(boostFlags));
        }

        activeDeviceNameFromMc = rt.getDeviceNameFromMc();

        if (!NativeAmdBridge.isFfxRuntimeAvailable()) {
            fsr4StatusText = "FFX Runtime Missing";
            dormancyReason = DormancyReason.RUNTIME_MISSING;
            gpuSnapshot = NativeAmdBridge.probeAmdGpu();
            if (gpuSnapshot != null) {
                liveVramUsedMiB = gpuSnapshot.vramUsedMiB();
                liveVramBudgetMiB = gpuSnapshot.vramBudgetMiB();
            }
            LOGGER.warn("[RDNA4Boost] External FFX runtime missing. Extract rdna4boost-ffx-runtime-windows-x64.zip to {}",
                NativeAmdBridge.getRecommendedRuntimeInstallPath());
            return;
        }

        if (detected == ActiveBackend.VULKAN_DIRECT) {
            if (!fsr4SdkLoaded) {
                fsr4SdkLoaded = (NativeAmdBridge.loadFsr4Sdk() == 0);
            }
            gpuSnapshot = NativeAmdBridge.probeAmdGpu();
            if (gpuSnapshot != null) {
                liveVramUsedMiB = gpuSnapshot.vramUsedMiB();
                liveVramBudgetMiB = gpuSnapshot.vramBudgetMiB();
                checkIgpuWarning();
            }
            if (backendReady) {
                NativeAmdBridge.ensureBundledMvSpirvUploaded();
            }
        } else {
            // OPENGL_INTEROP (works on 1.21 - 26.1.2 AND 26.2 - 26.4 RenderPearl GlBackend!)
            long hwnd = win.getWin32Hwnd();
            String[] versions = new String[2];
            int initRc = NativeAmdBridge.glVkInit(hwnd, versions);
            backendReady = (initRc == 0) && NativeAmdBridge.isGlVkReady();
            fsr4SdkLoaded = backendReady;
            antiLag2Attached = NativeAmdBridge.isAntiLag2Ready();

            if (versions[0] != null && !versions[0].isEmpty()) fsr4StatusText = versions[0];
            if (versions[1] != null && !versions[1].isEmpty()) fgVersionText = versions[1];

            gpuSnapshot = NativeAmdBridge.probeAmdGpu();
            if (gpuSnapshot != null) {
                liveVramUsedMiB = gpuSnapshot.vramUsedMiB();
                liveVramBudgetMiB = gpuSnapshot.vramBudgetMiB();
                checkIgpuWarning();
            }

            if (backendReady) {
                NativeAmdBridge.setFsr4ProviderVersion(cfg.fsr4ModelVersion);
                NativeAmdBridge.ensureBundledMvSpirvUploaded();
                LOGGER.info("[RDNA4Boost] GL<->Vulkan Interop READY! HWND=0x{} | DepthMode={} | FSR=[{}] | FG=[{}] | AntiLag2={}",
                    Long.toHexString(hwnd), rt.getDepthMode(), fsr4StatusText, fgVersionText, antiLag2Attached);
            } else {
                fsr4StatusText = (initRc == -8) ? "GL/Vulkan GPU mismatch"
                    : (initRc == -5 ? "FFX Runtime Missing" : "GL-VK Init Failed (rc=" + initRc + ")");
                LOGGER.error("[RDNA4Boost] GL<->Vulkan Interop init failed rc={}", initRc);
            }
        }

        recalculateFsr4Resolution();
    }

    private static void checkIgpuWarning() {
        if (gpuSnapshot != null && gpuSnapshot.foundAmdDiscrete() &&
            activeDeviceNameFromMc != null && activeDeviceNameFromMc.contains("Radeon(TM) Graphics")) {
            runningOnIntegratedGpuWarning = true;
            LOGGER.warn("[RDNA4Boost] Minecraft is running on Integrated GPU '{}' instead of discrete '{}'!",
                activeDeviceNameFromMc, gpuSnapshot.deviceName());
        }
    }

    public static void onFrameBegin() {
        if (shuttingDown) return;
        initializeIfNeeded();
        long frameIdx = IrisPassProfiler.onFrameBegin();

        PlatformWindowAdapter win = windowAdapter;
        IrisBridgeAdapter iris = irisAdapter;
        WorldRenderAdapter world = worldAdapter;
        Rdna4Config cfg = Rdna4Config.get();

        boolean inWorld = (win != null && win.isInWorld());
        boolean activeShader = inWorld && iris != null && iris.isShadersActive();
        shadersActive = activeShader;

        if (activeBackend == ActiveBackend.OPENGL_INTEROP && backendReady && !NativeAmdBridge.isGlVkReady()) {
            backendReady = false;
            antiLag2Attached = false;
            antiLagPending = false;
            fsr4StatusText = "Vulkan device unavailable";
        }

        boolean wantAnyAccel = (cfg.fsr4Mode != Rdna4Config.Fsr4QualityMode.OFF) || cfg.frameGenEnabled;
        DormancyReason reason;
        if (!NativeAmdBridge.isFfxRuntimeAvailable()) {
            reason = DormancyReason.RUNTIME_MISSING;
        } else if (!backendReady) {
            reason = DormancyReason.BACKEND_UNAVAILABLE;
        } else if (!inWorld) {
            reason = DormancyReason.NOT_IN_WORLD;
        } else if (!wantAnyAccel) {
            reason = DormancyReason.FEATURES_OFF;
        } else if (cfg.onlyWhenShadersActive && !activeShader) {
            reason = DormancyReason.NO_SHADERS;
        } else {
            reason = DormancyReason.ACTIVE;
        }
        dormancyReason = reason;
        boolean shouldRunPipeline = (reason == DormancyReason.ACTIVE);
        pipelineActive = shouldRunPipeline;

        if (wasPipelineActive && !shouldRunPipeline) {
            if (activeBackend == ActiveBackend.OPENGL_INTEROP && antiLag2Attached) {
                startAntiLagFrame(false, 0);
            }
            if (world != null) world.suspendIdle();
            IrisPassProfiler.resetPassStats();
            fgState = (activeBackend == ActiveBackend.VULKAN_DIRECT && NativeAmdBridge.fgIsSwapchainActive()) ? 1 : 0;
            displayPresentFps = 0.0;
            lastPresentCount = 0L;
            lastPresentPollNs = 0L;
            currentJitterX = 0f;
            currentJitterY = 0f;
            recalculateFsr4Resolution();
            LOGGER.info("[RDNA4Boost] Entering standby ({}) -> suspended FSR/FG workloads", reason.enLabel);
        } else if (!wasPipelineActive && shouldRunPipeline) {
            if (world != null) world.requestReset();
            LOGGER.info("[RDNA4Boost] Pipeline ACTIVE (backend={}, fsr={}, fg={})",
                activeBackend, cfg.fsr4Mode.displayName, cfg.frameGenEnabled);
        }
        wasPipelineActive = shouldRunPipeline;

        if (!shouldRunPipeline) {
            long now = System.nanoTime();
            if (now - lastVramPollNs > 500_000_000L) {
                lastVramPollNs = now;
                pollVramAndPower();
            }
            return;
        }

        // GL-VK Interop sends Anti-Lag INPUT marker here when active (VK Direct sends from MixinMinecraftInput)
        if (activeBackend == ActiveBackend.OPENGL_INTEROP && antiLag2Attached) {
            startAntiLagFrame(cfg.antiLag2Enabled, cfg.antiLag2MaxFps);
        }

        if (cfg.fsr4Mode != Rdna4Config.Fsr4QualityMode.OFF) {
            recalculateFsr4Resolution();
            float[] jitter = NativeAmdBridge.getFsr4JitterOffset((int) (frameIdx & 0x7FFFFFFFL), currentRenderW, currentDisplayW);
            currentJitterX = jitter[0];
            currentJitterY = jitter[1];
        } else {
            currentJitterX = 0f;
            currentJitterY = 0f;
        }

        long now = System.nanoTime();
        if (now - lastVramPollNs > 500_000_000L) {
            lastVramPollNs = now;
            pollVramAndPower();

            NativeAmdBridge.FgStatus fgs = NativeAmdBridge.fgGetStatus();
            fgState = fgs.state();
            if (fgs.version() != null && !fgs.version().isEmpty()) {
                fgVersionText = fgs.version();
            }
            fgLastRc = fgs.lastRc();

            String liveFsrProv = NativeAmdBridge.getFsr4ActiveProvider();
            if (liveFsrProv != null && !liveFsrProv.isEmpty()) {
                fsr4StatusText = liveFsrProv;
            }

            long curPresents = NativeAmdBridge.fgGetPresentCount();
            if (curPresents < lastPresentCount || curPresents == 0 || fgState == 0) {
                displayPresentFps = 0.0;
            } else if (lastPresentPollNs != 0L) {
                double dtSec = (now - lastPresentPollNs) / 1_000_000_000.0;
                if (dtSec > 0.05) {
                    double instFps = (curPresents - lastPresentCount) / dtSec;
                    displayPresentFps = displayPresentFps <= 0.1 ? instFps : (displayPresentFps * 0.5 + instFps * 0.5);
                }
            }
            lastPresentCount = curPresents;
            lastPresentPollNs = now;
        }
    }

    public static void onInput() {
        if (shuttingDown || !antiLag2Attached || activeBackend != ActiveBackend.VULKAN_DIRECT) return;
        Rdna4Config cfg = Rdna4Config.get();
        startAntiLagFrame(cfg.antiLag2Enabled, cfg.antiLag2MaxFps);
    }

    private static void startAntiLagFrame(boolean enabled, int maxFps) {
        antiLagEnabled = enabled;
        antiLagMaxFps = enabled ? Math.max(0, maxFps) : 0;
        antiLagPending = NativeAmdBridge.updateAntiLag2(enabled, false, ++antiLagFrame, antiLagMaxFps) == 0;
        if (!antiLagPending) antiLag2Attached = false;
    }

    public static void beforePresent() {
        if (!antiLagPending) return;
        antiLagPending = false;
        if (NativeAmdBridge.updateAntiLag2(antiLagEnabled, true, antiLagFrame, antiLagMaxFps) != 0) {
            antiLag2Attached = false;
        }
    }

    public static void onFrameEnd() {
        IrisPassProfiler.onFrameEnd();
    }

    public static void recalculateFsr4Resolution() {
        PlatformWindowAdapter win = windowAdapter;
        if (win == null) return;
        int w = Math.max(64, win.getFramebufferWidth());
        int h = Math.max(64, win.getFramebufferHeight());
        Rdna4Config cfg = Rdna4Config.get();

        currentDisplayW = w;
        currentDisplayH = h;
        if (!pipelineActive || cfg.fsr4Mode == Rdna4Config.Fsr4QualityMode.OFF) {
            currentRenderW = w;
            currentRenderH = h;
        } else {
            int[] res = NativeAmdBridge.getFsr4RenderResolution(w, h, cfg.fsr4Mode.sdkMode);
            currentRenderW = res[0];
            currentRenderH = res[1];
        }
    }

    public static void onFsr4ConfigChanged() {
        recalculateFsr4Resolution();
        WorldRenderAdapter world = worldAdapter;
        if (world != null) world.requestReset();

        Rdna4Config cfg = Rdna4Config.get();
        if (backendReady && fsr4SdkLoaded) {
            NativeAmdBridge.setFsr4ProviderVersion(cfg.fsr4ModelVersion);
            if (cfg.fsr4Mode == Rdna4Config.Fsr4QualityMode.OFF && !cfg.frameGenEnabled) {
                if (world != null) world.suspendIdle();
                fgState = (activeBackend == ActiveBackend.VULKAN_DIRECT && NativeAmdBridge.fgIsSwapchainActive()) ? 1 : 0;
                displayPresentFps = 0.0;
            } else if (cfg.fsr4Mode == Rdna4Config.Fsr4QualityMode.OFF) {
                NativeAmdBridge.destroyFsr4Context();
            }
            if (!cfg.frameGenEnabled) {
                if (presentAdapter != null) presentAdapter.setPresenterVisible(false);
                fgState = (activeBackend == ActiveBackend.VULKAN_DIRECT && NativeAmdBridge.fgIsSwapchainActive()) ? 1 : 0;
                displayPresentFps = 0.0;
            }
        }
    }

    public static boolean supportsBackendSelection() {
        return runtimeAdapter != null && runtimeAdapter.supportsBackendSelection();
    }

    public static BackendPreference getPreferredBackend() {
        return runtimeAdapter != null ? runtimeAdapter.getPreferredBackend() : BackendPreference.OPENGL;
    }

    public static boolean setPreferredBackend(BackendPreference pref) {
        return runtimeAdapter != null && pref != null && runtimeAdapter.setPreferredBackend(pref);
    }

    public static DepthMode getDepthMode() {
        return runtimeAdapter != null ? runtimeAdapter.getDepthMode() : DepthMode.GL_NEG1_TO_1;
    }

    public static void shutdown() {
        shuttingDown = true;
        pipelineActive = false;
        if (worldAdapter != null) worldAdapter.shutdown();
        NativeAmdBridge.shutdown();
    }

    private static void pollVramAndPower() {
        if (!NativeAmdBridge.isLoaded()) return;
        long[] vram = NativeAmdBridge.queryVramMiB();
        if (vram != null) {
            liveVramUsedMiB = vram[0];
            liveVramBudgetMiB = vram[1];
        }
        int[] tel = NativeAmdBridge.queryGpuTelemetry();
        if (tel != null && tel.length >= 4) {
            liveGpuPowerWatts = tel[0];
            liveGpuUsagePct = tel[1];
            liveGpuTempC = tel[2];
            liveGpuClockMhz = tel[3];
        }
    }

    // ---- Getters ----
    public static boolean isShuttingDown() { return shuttingDown; }
    public static ActiveBackend getActiveBackend() { return activeBackend; }
    public static boolean isBackendReady() { return backendReady; }
    public static boolean isFsr4SdkLoaded() { return fsr4SdkLoaded; }
    public static boolean isAntiLag2Attached() { return antiLag2Attached; }
    public static NativeAmdBridge.GpuSnapshot getGpuSnapshot() { return gpuSnapshot; }
    public static String getActiveDeviceNameFromMc() { return activeDeviceNameFromMc; }
    public static boolean isRunningOnIntegratedGpuWarning() { return runningOnIntegratedGpuWarning; }
    public static boolean isShadersActive() { return shadersActive; }
    public static boolean isPipelineActive() { return pipelineActive; }
    public static DormancyReason getDormancyReason() { return dormancyReason; }
    public static String getFsr4StatusText() { return fsr4StatusText; }
    public static String getFgVersionText() { return fgVersionText; }
    public static int getFgState() { return fgState; }
    public static int getFgLastRc() { return fgLastRc; }
    public static boolean isFgActive() { return fgState == 2; }
    public static boolean isFgSwapchainActive() { return fgState >= 1 || NativeAmdBridge.fgIsSwapchainActive(); }
    public static int getCurrentDisplayW() { return currentDisplayW; }
    public static int getCurrentDisplayH() { return currentDisplayH; }
    public static int getCurrentRenderW() { return currentRenderW; }
    public static int getCurrentRenderH() { return currentRenderH; }
    public static float getCurrentJitterX() { return currentJitterX; }
    public static float getCurrentJitterY() { return currentJitterY; }
    public static long getLiveVramUsedMiB() { return liveVramUsedMiB; }
    public static long getLiveVramBudgetMiB() { return liveVramBudgetMiB; }
    public static int getLiveGpuPowerWatts() { return liveGpuPowerWatts; }
    public static int getLiveGpuUsagePct() { return liveGpuUsagePct; }
    public static int getLiveGpuTempC() { return liveGpuTempC; }
    public static int getLiveGpuClockMhz() { return liveGpuClockMhz; }
    public static double getDisplayPresentFps() { return displayPresentFps; }

    public static String getAntiLag2StatusLabel() {
        Rdna4Config cfg = Rdna4Config.get();
        if (!cfg.antiLag2Enabled) return "OFF";
        if (!antiLag2Attached) return "N/A";
        if (activeBackend == ActiveBackend.OPENGL_INTEROP && !isFgSwapchainActive()) {
            return "FG-ONLY (GL)";
        }
        if (pipelineActive && isFgActive()) return "YIELD(FG)";
        return pipelineActive || activeBackend == ActiveBackend.VULKAN_DIRECT ? "ACTIVE" : "STANDBY";
    }

    public static String buildSummaryString() {
        NativeAmdBridge.GpuSnapshot g = gpuSnapshot;
        String pwrStr = liveGpuPowerWatts >= 0
            ? String.format(Locale.ROOT, " | Power %dW%s", liveGpuPowerWatts,
                (liveGpuUsagePct >= 0 && liveGpuTempC >= 0) ? String.format(Locale.ROOT, " (%d%% %dC)", liveGpuUsagePct, liveGpuTempC) : "")
            : "";
        String gpuLine = g != null
            ? String.format(Locale.ROOT, "%s | Driver %s | %d CUs Wave%d | VRAM %d/%d MiB%s",
                g.deviceName(), g.driverInfo(), g.computeUnitCount(), g.wavefrontSize(),
                liveVramUsedMiB, liveVramBudgetMiB > 0 ? liveVramBudgetMiB : g.vramTotalMiB(), pwrStr)
            : ("MC GPU: " + activeDeviceNameFromMc + pwrStr);
        String runtimeLine = NativeAmdBridge.isFfxRuntimeAvailable()
            ? ("External FFX Runtime: OK (" + NativeAmdBridge.getFfxRuntimeDir() + ")")
            : ("External FFX Runtime: MISSING! Extract rdna4boost-ffx-runtime-windows-x64.zip to " + NativeAmdBridge.getRecommendedRuntimeInstallPath());
        String fgDesc = !pipelineActive
            ? ("STANDBY (" + dormancyReason.enLabel + ") [" + fgVersionText + "]")
            : (fgState == 2
                ? String.format(Locale.ROOT, "ACTIVE 2x (%.1f FPS) [%s]", displayPresentFps, fgVersionText)
                : (fgState == 1 ? ("READY [" + fgVersionText + "]") : ("OFF (rc=" + fgLastRc + ") [" + fgVersionText + "]")));
        String prefStr = supportsBackendSelection()
            ? (" | Preferred: " + getPreferredBackend().displayName)
            : "";
        return String.format(Locale.ROOT,
            "GPU: %s\n%s\nShaders Active: %s | Auto-Suspend: %s | State: %s\nBackend: %s%s | DepthMode: %s | Anti-Lag 2: %s\nFSR 4: %s [%s %dx%d -> %dx%d] | FrameGen: %s",
            gpuLine, runtimeLine,
            shadersActive, Rdna4Config.get().onlyWhenShadersActive ? "ON" : "OFF",
            pipelineActive ? "ACTIVE" : ("STANDBY (" + dormancyReason.enLabel + ")"),
            activeBackend.label, prefStr, getDepthMode(), getAntiLag2StatusLabel(),
            fsr4StatusText, Rdna4Config.get().fsr4Mode.displayName,
            currentRenderW, currentRenderH, currentDisplayW, currentDisplayH,
            fgDesc);
    }
}
