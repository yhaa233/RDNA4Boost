package com.rdna4boost.nativebridge;

import com.rdna4boost.config.Rdna4Config;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.io.IOException;
import java.io.InputStream;
import java.nio.file.AtomicMoveNotSupportedException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.HexFormat;
import java.util.List;
import java.util.Locale;

/**
 * Unified Java 21 / Java 25 JNI bridge to rdna4boost_native.dll (Vulkan Direct + GL<->Vulkan Interop).
 *
 * External/standalone runtime distribution:
 * - Each version mod JAR embeds ONLY rdna4boost_native.dll (~600 KB) + mv_compute.spv (~6 KB).
 * - The 73 MB AMD FidelityFX SDK v2.4.0 DLLs are resolved from an external shared runtime directory:
 *     1. Rdna4Config.ffxRuntimeDir (if configured)
 *     2. -Drdna4boost.runtimeDir / env RDNA4BOOST_RUNTIME_DIR
 *     3. <gameDir>/rdna4boost_runtime/windows-x64 (or <gameDir>/rdna4boost_runtime)
 *     4. <userHome>/.rdna4boost/runtime/windows-x64 (shared across ALL MC versions & instances!)
 *     5. Fallback: embedded /natives/windows-x64/ inside the JAR (when built with -PbundleFfx=true)
 */
public final class NativeAmdBridge {
    private static final Logger LOGGER = LoggerFactory.getLogger("RDNA4Boost");

    public static final String NATIVE_DLL_NAME = "rdna4boost_native.dll";
    public static final String[] FFX_RUNTIME_DLLS = {
        "amd_fidelityfx_loader_vk.dll",
        "amd_fidelityfx_upscaler_vk.dll",
        "amd_fidelityfx_framegeneration_vk.dll"
    };

    public record GpuSnapshot(
        boolean foundAmdDiscrete,
        int vendorId,
        int deviceId,
        int apiVersion,
        int driverVersion,
        int shaderEngineCount,
        int computeUnitCount,
        int simdsPerComputeUnit,
        int wavefrontSize,
        int vgprsPerSimd,
        boolean hasAntiLag2,
        boolean hasCooperativeMatrix,
        boolean hasFloat16,
        boolean hasExternalMemoryWin32,
        boolean hasMemoryBudget,
        long vramTotalMiB,
        long vramUsedMiB,
        long vramBudgetMiB,
        String deviceName,
        String driverInfo,
        String fsr4ProviderVersion
    ) {
        public String apiVersionString() {
            int major = (apiVersion >>> 22) & 0x7F;
            int minor = (apiVersion >>> 12) & 0x3FF;
            int patch = apiVersion & 0xFFF;
            return major + "." + minor + "." + patch;
        }
    }

    public record FgStatus(int state, String version, int lastRc) {}
    public record DeviceAttachment(int rc, String version) {}

    private static volatile boolean loaded = false;
    private static volatile String loadError = null;
    private static volatile Path gameDir = Path.of(".");
    private static volatile String modVersion = "0.5.0";
    private static volatile Path extractedNativeDir = null;
    private static volatile Path resolvedFfxRuntimeDir = null;
    private static volatile boolean mvSpirvUploaded = false;
    private static volatile boolean mvSpirvOk = false;

    public static void configurePaths(Path mcGameDir, String versionString) {
        if (mcGameDir != null) gameDir = mcGameDir;
        if (versionString != null && !versionString.isBlank()) {
            modVersion = versionString.replaceAll("[^A-Za-z0-9._-]", "_");
        }
    }

    public static synchronized boolean ensureLoaded() {
        if (loaded) return true;
        if (loadError != null) return false;
        try {
            String os = System.getProperty("os.name", "").toLowerCase(Locale.ROOT);
            String arch = System.getProperty("os.arch", "").toLowerCase(Locale.ROOT);
            if (!os.contains("win") || !(arch.contains("64") && !arch.contains("aarch") && !arch.contains("arm"))) {
                loadError = "Unsupported OS/Arch (" + os + "/" + arch + "; requires Windows x64)";
                LOGGER.warn("[RDNA4Boost] {}", loadError);
                return false;
            }

            byte[] dllBytes = readResourceBytes("/natives/windows-x64/" + NATIVE_DLL_NAME);
            if (dllBytes == null || dllBytes.length < 4096) {
                loadError = "Missing bundled " + NATIVE_DLL_NAME;
                return false;
            }

            String sha8 = sha256Prefix(dllBytes, 8);
            Path dir = gameDir.resolve("rdna4boost_natives").resolve(modVersion + "-" + sha8);
            Files.createDirectories(dir);
            extractedNativeDir = dir;

            Path mainDll = dir.resolve(NATIVE_DLL_NAME);
            extractAtomicallyIfNeeded(dllBytes, mainDll);

            System.load(mainDll.toAbsolutePath().toString());
            loaded = true;
            LOGGER.info("[RDNA4Boost] Loaded unified JNI native engine from {}", mainDll.toAbsolutePath());

            resolveOrExtractFfxRuntime();
            return true;
        } catch (Throwable t) {
            loadError = t.getClass().getSimpleName() + ": " + t.getMessage();
            LOGGER.error("[RDNA4Boost] Failed to load native engine", t);
            return false;
        }
    }

    /**
     * Resolves the external standalone AMD FidelityFX SDK v2.4.0 runtime directory (or extracts embedded fallback).
     */
    public static synchronized Path resolveOrExtractFfxRuntime() {
        if (resolvedFfxRuntimeDir != null && hasAllFfxDlls(resolvedFfxRuntimeDir)) {
            return resolvedFfxRuntimeDir;
        }

        List<Path> candidates = new ArrayList<>();
        String cfgDir = Rdna4Config.get().ffxRuntimeDir;
        if (cfgDir != null && !cfgDir.isBlank()) {
            candidates.add(Path.of(cfgDir.trim()));
            candidates.add(Path.of(cfgDir.trim(), "windows-x64"));
        }
        String sysProp = System.getProperty("rdna4boost.runtimeDir");
        if (sysProp != null && !sysProp.isBlank()) {
            candidates.add(Path.of(sysProp.trim()));
            candidates.add(Path.of(sysProp.trim(), "windows-x64"));
        }
        String envDir = System.getenv("RDNA4BOOST_RUNTIME_DIR");
        if (envDir != null && !envDir.isBlank()) {
            candidates.add(Path.of(envDir.trim()));
            candidates.add(Path.of(envDir.trim(), "windows-x64"));
        }
        candidates.add(gameDir.resolve("rdna4boost_runtime").resolve("windows-x64"));
        candidates.add(gameDir.resolve("rdna4boost_runtime"));
        String userHome = System.getProperty("user.home", "");
        if (!userHome.isBlank()) {
            Path homeBase = Path.of(userHome, ".rdna4boost", "runtime");
            candidates.add(homeBase.resolve("windows-x64"));
            candidates.add(homeBase);
        }

        for (Path cand : candidates) {
            if (hasAllFfxDlls(cand)) {
                resolvedFfxRuntimeDir = cand.toAbsolutePath().normalize();
                LOGGER.info("[RDNA4Boost] Found external AMD FidelityFX runtime at {}", resolvedFfxRuntimeDir);
                return resolvedFfxRuntimeDir;
            }
        }

        // Optional fallback: if this JAR was built with -PbundleFfx=true, extract bundled FFX DLLs to shared/local dir
        if (NativeAmdBridge.class.getResource("/natives/windows-x64/" + FFX_RUNTIME_DLLS[0]) != null && extractedNativeDir != null) {
            try {
                for (String dll : FFX_RUNTIME_DLLS) {
                    byte[] bytes = readResourceBytes("/natives/windows-x64/" + dll);
                    if (bytes != null) {
                        extractAtomicallyIfNeeded(bytes, extractedNativeDir.resolve(dll));
                    }
                }
                if (hasAllFfxDlls(extractedNativeDir)) {
                    resolvedFfxRuntimeDir = extractedNativeDir.toAbsolutePath().normalize();
                    LOGGER.info("[RDNA4Boost] Extracted bundled AMD FidelityFX runtime to {}", resolvedFfxRuntimeDir);
                    return resolvedFfxRuntimeDir;
                }
            } catch (IOException e) {
                LOGGER.warn("[RDNA4Boost] Failed extracting bundled FFX runtime: {}", e.getMessage());
            }
        }

        LOGGER.warn("[RDNA4Boost] External AMD FidelityFX runtime DLLs not found! Extract rdna4boost-ffx-runtime-windows-x64.zip into {}",
            getRecommendedRuntimeInstallPath());
        return null;
    }

    public static Path getRecommendedRuntimeInstallPath() {
        String userHome = System.getProperty("user.home", "");
        if (!userHome.isBlank()) {
            return Path.of(userHome, ".rdna4boost", "runtime", "windows-x64").toAbsolutePath();
        }
        return gameDir.resolve("rdna4boost_runtime").resolve("windows-x64").toAbsolutePath();
    }

    public static boolean isFfxRuntimeAvailable() {
        return resolveOrExtractFfxRuntime() != null;
    }

    public static Path getFfxRuntimeDir() {
        return resolvedFfxRuntimeDir;
    }

    public static synchronized boolean ensureBundledMvSpirvUploaded() {
        if (!loaded) return false;
        if (mvSpirvUploaded) return mvSpirvOk;
        mvSpirvUploaded = true;
        try {
            byte[] bytes = readResourceBytes("/assets/rdna4boost/shaders/mv_compute.spv");
            if (bytes == null || bytes.length < 20) {
                LOGGER.error("[RDNA4Boost] Missing bundled /assets/rdna4boost/shaders/mv_compute.spv!");
                return false;
            }
            int rc = nativeSetMvSpirv(bytes);
            mvSpirvOk = (rc == 0);
            LOGGER.info("[RDNA4Boost] Uploaded parameterized MV compute SPIR-V ({} bytes, ok={})", bytes.length, mvSpirvOk);
            return mvSpirvOk;
        } catch (Throwable t) {
            LOGGER.error("[RDNA4Boost] Failed loading mv_compute.spv", t);
            return false;
        }
    }

    private static boolean hasAllFfxDlls(Path dir) {
        if (dir == null || !Files.isDirectory(dir)) return false;
        for (String dll : FFX_RUNTIME_DLLS) {
            Path f = dir.resolve(dll);
            try {
                if (!Files.isRegularFile(f) || Files.size(f) <= 1024) return false;
            } catch (IOException e) {
                return false;
            }
        }
        return true;
    }

    private static byte[] readResourceBytes(String path) throws IOException {
        try (InputStream in = NativeAmdBridge.class.getResourceAsStream(path)) {
            return in != null ? in.readAllBytes() : null;
        }
    }

    private static void extractAtomicallyIfNeeded(byte[] data, Path target) throws IOException {
        if (Files.isRegularFile(target) && Files.size(target) == data.length) {
            return;
        }
        Path tmp = Files.createTempFile(target.getParent(), target.getFileName().toString() + ".", ".tmp");
        try {
            Files.write(tmp, data);
            try {
                Files.move(tmp, target, StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
            } catch (AtomicMoveNotSupportedException e) {
                Files.move(tmp, target, StandardCopyOption.REPLACE_EXISTING);
            }
        } catch (IOException moveErr) {
            try { Files.deleteIfExists(tmp); } catch (IOException ignored) {}
            // Another simultaneous MC instance may have extracted the exact same versioned DLL
            if (!(Files.isRegularFile(target) && Files.size(target) == data.length)) {
                throw moveErr;
            }
        }
    }

    private static String sha256Prefix(byte[] bytes, int hexChars) {
        try {
            MessageDigest md = MessageDigest.getInstance("SHA-256");
            String hex = HexFormat.of().formatHex(md.digest(bytes));
            return hex.substring(0, Math.min(hexChars, hex.length()));
        } catch (Exception e) {
            return Integer.toHexString(bytes.length);
        }
    }

    public static boolean isLoaded() { return loaded; }
    public static String getLoadError() { return loadError; }
    public static Path getExtractedNativeDir() { return extractedNativeDir; }

    // ========================================================================
    // Common Hardware, Telemetry & FFX Queries
    // ========================================================================

    public static int boostRenderThread() {
        return loaded ? nativeBoostRenderThread() : 0;
    }

    public static boolean bindRenderGpu(long instance, long physical, int graphicsFamily) {
        return loaded && nativeBindRenderGpu(instance, physical, graphicsFamily) == 0;
    }

    public static GpuSnapshot probeAmdGpu() {
        if (!loaded) return null;
        long[] nums = new long[18];
        String[] strs = nativeProbeGpu(nums);
        if (strs == null || strs.length < 3) return null;
        return new GpuSnapshot(
            nums[0] != 0,
            (int) nums[1], (int) nums[2], (int) nums[3], (int) nums[4],
            (int) nums[5], (int) nums[6], (int) nums[7], (int) nums[8], (int) nums[9],
            nums[10] != 0, nums[11] != 0, nums[12] != 0, nums[13] != 0, nums[14] != 0,
            nums[15], nums[16], nums[17],
            strs[0] != null ? strs[0] : "Unknown",
            strs[1] != null ? strs[1] : "",
            strs[2] != null ? strs[2] : ""
        );
    }

    public static long[] queryVramMiB() {
        if (!loaded) return null;
        long[] pair = new long[2];
        return nativeQueryVramMiB(pair) ? pair : null;
    }

    public static int[] queryGpuTelemetry() {
        if (!loaded) return null;
        int[] quad = new int[]{ -1, -1, -1, -1 };
        return nativeQueryGpuTelemetry(quad) ? quad : null;
    }

    public static int loadFsr4Sdk() {
        if (!loaded) return -100;
        Path runtimeDir = resolveOrExtractFfxRuntime();
        if (runtimeDir == null) return -3;
        return nativeLoadFsr4Sdk(runtimeDir.toAbsolutePath().toString());
    }

    public static int setMvSpirv(byte[] spirv) {
        if (!loaded || spirv == null) return -1;
        int rc = nativeSetMvSpirv(spirv);
        if (rc == 0) {
            mvSpirvUploaded = true;
            mvSpirvOk = true;
        }
        return rc;
    }

    public static int updateAntiLag2(boolean enabled, boolean isPresent, long frameIdx, int maxFps) {
        return loaded ? nativeAntiLagUpdate(enabled, isPresent, frameIdx, maxFps) : -1;
    }

    public static int[] getFsr4RenderResolution(int displayW, int displayH, int qualityMode) {
        if (!loaded) return new int[]{ displayW, displayH };
        int[] res = nativeGetRenderRes(displayW, displayH, qualityMode);
        return (res != null && res.length >= 2) ? res : new int[]{ displayW, displayH };
    }

    public static float[] getFsr4JitterOffset(int frameIdx, int renderW, int displayW) {
        if (!loaded) return new float[]{ 0f, 0f, 8f };
        float[] res = nativeGetJitterOffset(frameIdx, renderW, displayW);
        return (res != null && res.length >= 3) ? res : new float[]{ 0f, 0f, 8f };
    }

    public static int setFsr4ProviderVersion(String version) {
        return loaded ? nativeSetProviderVersion(version != null ? version : "auto") : -1;
    }

    public static String getFsr4ActiveProvider() {
        return loaded ? nativeGetActiveProvider() : "";
    }

    public static float getFsr4LastGpuMs() {
        return loaded ? nativeGetLastGpuMs() : 0.0f;
    }

    public static void destroyFsr4Context() {
        if (loaded) nativeDestroyFsrContext();
    }

    public static long fgGetPresentCount() {
        return loaded ? nativeFgGetPresentCount() : 0L;
    }

    public static boolean fgIsSwapchainActive() {
        return loaded && nativeFgIsSwapchainActive();
    }

    public static FgStatus fgGetStatus() {
        if (!loaded) return new FgStatus(0, "Not Loaded", -1);
        String[] ver = new String[1];
        int[] rc = new int[1];
        int st = nativeFgGetStatus(ver, rc);
        return new FgStatus(st, ver[0] != null ? ver[0] : "", rc[0]);
    }

    public static void shutdown() {
        if (loaded) nativeShutdown();
    }

    // ========================================================================
    // Vulkan Direct Backend (MC 26.2 - 26.4 RenderPearl VulkanBackend)
    // ========================================================================

    public static int attachAntiLag2(long vkDeviceHandle) {
        return loaded ? nativeAttachAntiLag2(vkDeviceHandle) : -1;
    }

    public static void detachAntiLag2() {
        if (loaded) nativeDetachAntiLag2();
    }

    public static DeviceAttachment attachFsr4Device(long vkPhysDev, long vkDevice) {
        if (!loaded) return new DeviceAttachment(-100, "");
        String[] ver = new String[1];
        int rc = nativeAttachFsr4Device(vkPhysDev, vkDevice, ver);
        return new DeviceAttachment(rc, ver[0] != null ? ver[0] : "");
    }

    public static String initStandaloneFsr4Probe() {
        return loaded ? nativeInitStandaloneProbe() : "";
    }

    public static int executeFsr4Vulkan(
        long cmdBuf, long worldColorImg, long worldDepthImg, long dstMainImg, long noHandDepthImg,
        int renderW, int renderH, int upscaleW, int upscaleH,
        float jitterX, float jitterY, float prevJitNdcX, float prevJitNdcY, float curJitNdcX, float curJitNdcY,
        float sharpness, float deltaMs, float camNear, float camFar, float camFovRad,
        boolean enableSharpen, boolean resetHistory, int depthMode,
        boolean runUpscaler, boolean enableFg,
        float[] reprojMat16, float[] camPos3, float[] camUp3, float[] camRight3, float[] camFwd3
    ) {
        if (!loaded) return -1;
        return nativeExecuteFsr4Vk(
            cmdBuf, worldColorImg, worldDepthImg, dstMainImg, noHandDepthImg,
            renderW, renderH, upscaleW, upscaleH,
            jitterX, jitterY, prevJitNdcX, prevJitNdcY, curJitNdcX, curJitNdcY,
            sharpness, deltaMs, camNear, camFar, camFovRad,
            enableSharpen, resetHistory, depthMode,
            runUpscaler, enableFg,
            reprojMat16, camPos3, camUp3, camRight3, camFwd3
        );
    }

    public static void fgCancelPreparedFrame() {
        if (loaded) nativeFgCancelPreparedFrame();
    }

    public static void suspendIdleVk() {
        if (loaded) nativeSuspendIdleVk();
    }

    public static void fgSetQueues(long gfxQ, int gfxFam, long compQ, int compFam, long xferQ, int xferFam) {
        if (loaded) nativeFgSetQueues(gfxQ, gfxFam, compQ, compFam, xferQ, xferFam);
    }

    public static void fgSetPresentQueue(long presentQ, int presentFam) {
        if (loaded) nativeFgSetPresentQueue(presentQ, presentFam);
    }

    public static void fgSetAsyncComputeQueue(long asyncComputeQ, int asyncComputeFam) {
        if (loaded) nativeFgSetAsyncComputeQueue(asyncComputeQ, asyncComputeFam);
    }

    public static int vkQueueSubmit2(long vkQueueHandle, int submitCount, long pSubmitsAddr, long fenceHandle) {
        return loaded ? nativeVkQueueSubmit2(vkQueueHandle, submitCount, pSubmitsAddr, fenceHandle) : -3;
    }

    public static int vkQueueWaitIdle(long vkQueueHandle) {
        return loaded ? nativeVkQueueWaitIdle(vkQueueHandle) : -3;
    }

    public static int fgCreateSwapchain(long vkDeviceHandle, long pCreateInfoAddr, long[] outSwapchain) {
        return loaded ? nativeFgCreateSwapchain(vkDeviceHandle, pCreateInfoAddr, outSwapchain) : -3;
    }

    public static void fgDestroySwapchain(long vkDeviceHandle, long swapchainHandle) {
        if (loaded) nativeFgDestroySwapchain(vkDeviceHandle, swapchainHandle);
    }

    public static int fgGetSwapchainImages(long vkDeviceHandle, long swapchainHandle, long pImageCountAddr, long pImagesAddr) {
        return loaded ? nativeFgGetSwapchainImages(vkDeviceHandle, swapchainHandle, pImageCountAddr, pImagesAddr) : -7;
    }

    public static int fgAcquireNextImage(long vkDeviceHandle, long swapchainHandle, long timeout, long semaphore, long fence, long pImageIndexAddr) {
        return loaded ? nativeFgAcquireNextImage(vkDeviceHandle, swapchainHandle, timeout, semaphore, fence, pImageIndexAddr) : -7;
    }

    public static int fgQueuePresent(long vkQueueHandle, long pPresentInfoAddr) {
        return loaded ? nativeFgQueuePresent(vkQueueHandle, pPresentInfoAddr) : -7;
    }

    // ========================================================================
    // OpenGL <-> Vulkan Interop Backend (1.21 - 26.1.2 & 26.2 - 26.4 OpenGL)
    // ========================================================================

    public static int glVkInit(long mcHwnd, String[] outVersions) {
        if (!loaded) return -100;
        Path runtimeDir = resolveOrExtractFfxRuntime();
        if (runtimeDir == null) return -5;
        return nativeGlVkInit(runtimeDir.toAbsolutePath().toString(), mcHwnd, outVersions);
    }

    public static boolean isGlVkReady() {
        return loaded && nativeIsGlVkReady();
    }

    public static boolean isAntiLag2Ready() {
        return loaded && nativeIsAntiLag2Ready();
    }

    public static int executeWorld(
        int glWorldColor, int glWorldDepth, int glNoHandDepth, int glDstMainColor,
        int renderW, int renderH, int upscaleW, int upscaleH,
        float jitterX, float jitterY, float prevJitNdcX, float prevJitNdcY, float curJitNdcX, float curJitNdcY,
        float sharpness, float deltaMs, float camNear, float camFar, float camFovRad,
        boolean enableSharpen, boolean resetHistory, boolean runUpscaler, boolean enableFg, int depthMode,
        float[] reprojMat16, float[] camPos3, float[] camUp3, float[] camRight3, float[] camFwd3
    ) {
        if (!loaded) return -1;
        return nativeExecuteWorld(
            glWorldColor, glWorldDepth, glNoHandDepth, glDstMainColor,
            renderW, renderH, upscaleW, upscaleH,
            jitterX, jitterY, prevJitNdcX, prevJitNdcY, curJitNdcX, curJitNdcY,
            sharpness, deltaMs, camNear, camFar, camFovRad,
            enableSharpen, resetHistory, runUpscaler, enableFg, depthMode,
            reprojMat16, camPos3, camUp3, camRight3, camFwd3
        );
    }

    public static int present(int glFinalColorTex, int width, int height, boolean wantPresenter, boolean vsync) {
        return loaded ? nativePresent(glFinalColorTex, width, height, wantPresenter, vsync) : 0;
    }

    public static void setPresenterVisible(boolean visible) {
        if (loaded) nativeSetPresenterVisible(visible);
    }

    public static void suspendIdleGlVk() {
        if (loaded) nativeSuspendIdle();
    }

    // ---- JNI Native Declarations ----
    private static native int nativeBoostRenderThread();
    private static native int nativeBindRenderGpu(long instance, long physical, int graphicsFamily);
    private static native String[] nativeProbeGpu(long[] outNums);
    private static native boolean nativeQueryVramMiB(long[] outPair);
    private static native boolean nativeQueryGpuTelemetry(int[] outQuad);
    private static native int nativeLoadFsr4Sdk(String nativeDir);
    private static native int nativeSetMvSpirv(byte[] spirv);
    private static native int nativeAntiLagUpdate(boolean enabled, boolean isPresent, long frameIdx, int maxFps);
    private static native int[] nativeGetRenderRes(int displayW, int displayH, int qualityMode);
    private static native float[] nativeGetJitterOffset(int frameIdx, int renderW, int displayW);
    private static native int nativeSetProviderVersion(String version);
    private static native String nativeGetActiveProvider();
    private static native float nativeGetLastGpuMs();
    private static native void nativeDestroyFsrContext();
    private static native long nativeFgGetPresentCount();
    private static native boolean nativeFgIsSwapchainActive();
    private static native int nativeFgGetStatus(String[] outVer, int[] outLastRc);
    private static native void nativeShutdown();

    private static native int nativeAttachAntiLag2(long vkDeviceHandle);
    private static native void nativeDetachAntiLag2();
    private static native int nativeAttachFsr4Device(long vkPhysDev, long vkDevice, String[] outVer);
    private static native String nativeInitStandaloneProbe();
    private static native int nativeExecuteFsr4Vk(
        long cmdBuf, long worldColorImg, long worldDepthImg, long dstMainImg, long noHandDepthImg,
        int renderW, int renderH, int upscaleW, int upscaleH,
        float jitterX, float jitterY, float prevJitNdcX, float prevJitNdcY, float curJitNdcX, float curJitNdcY,
        float sharpness, float deltaMs, float camNear, float camFar, float camFovRad,
        boolean enableSharpen, boolean resetHistory, int depthMode,
        boolean runUpscaler, boolean enableFg,
        float[] reprojMat16, float[] camPos3, float[] camUp3, float[] camRight3, float[] camFwd3
    );
    private static native void nativeFgCancelPreparedFrame();
    private static native void nativeSuspendIdleVk();
    private static native void nativeFgSetQueues(long gfxQ, int gfxFam, long compQ, int compFam, long xferQ, int xferFam);
    private static native void nativeFgSetPresentQueue(long presentQ, int presentFam);
    private static native void nativeFgSetAsyncComputeQueue(long asyncComputeQ, int asyncComputeFam);
    private static native int nativeVkQueueSubmit2(long vkQueueHandle, int submitCount, long pSubmitsAddr, long fenceHandle);
    private static native int nativeVkQueueWaitIdle(long vkQueueHandle);
    private static native int nativeFgCreateSwapchain(long vkDeviceHandle, long pCreateInfoAddr, long[] outSwapchain);
    private static native void nativeFgDestroySwapchain(long vkDeviceHandle, long swapchainHandle);
    private static native int nativeFgGetSwapchainImages(long vkDeviceHandle, long swapchainHandle, long pImageCountAddr, long pImagesAddr);
    private static native int nativeFgAcquireNextImage(long vkDeviceHandle, long swapchainHandle, long timeout, long semaphore, long fence, long pImageIndexAddr);
    private static native int nativeFgQueuePresent(long vkQueueHandle, long pPresentInfoAddr);

    private static native int nativeGlVkInit(String nativeDir, long mcHwnd, String[] outVersions);
    private static native boolean nativeIsGlVkReady();
    private static native boolean nativeIsAntiLag2Ready();
    private static native int nativeExecuteWorld(
        int glWorldColor, int glWorldDepth, int glNoHandDepth, int glDstMainColor,
        int renderW, int renderH, int upscaleW, int upscaleH,
        float jitterX, float jitterY, float prevJitNdcX, float prevJitNdcY, float curJitNdcX, float curJitNdcY,
        float sharpness, float deltaMs, float camNear, float camFar, float camFovRad,
        boolean enableSharpen, boolean resetHistory, boolean runUpscaler, boolean enableFg, int depthMode,
        float[] reprojMat16, float[] camPos3, float[] camUp3, float[] camRight3, float[] camFwd3
    );
    private static native int nativePresent(int glFinalColorTex, int width, int height, boolean wantPresenter, boolean vsync);
    private static native void nativeSetPresenterVisible(boolean visible);
    private static native void nativeSuspendIdle();
}
