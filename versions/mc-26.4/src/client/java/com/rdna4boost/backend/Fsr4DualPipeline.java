package com.rdna4boost.backend;

import com.mojang.blaze3d.pipeline.RenderTarget;
import com.mojang.blaze3d.pipeline.TextureTarget;
import com.mojang.blaze3d.systems.RenderSystem;
import com.mojang.renderpearl.api.GpuFormat;
import com.mojang.renderpearl.api.textures.GpuTexture;
import com.mojang.renderpearl.backend.vulkan.VulkanCommandEncoder;
import com.mojang.renderpearl.backend.vulkan.VulkanDevice;
import com.mojang.renderpearl.backend.vulkan.VulkanGpuTexture;
import com.rdna4boost.Rdna4BoostClient;
import com.rdna4boost.api.ActiveBackend;
import com.rdna4boost.api.DepthMode;
import com.rdna4boost.config.Rdna4Config;
import com.rdna4boost.core.AmdBackendControllerCore;
import com.rdna4boost.core.CameraReprojectionCore;
import com.rdna4boost.core.DeferredDestroyQueue;
import com.rdna4boost.nativebridge.NativeAmdBridge;
import com.rdna4boost.profiler.IrisPassProfiler;
import net.minecraft.client.Minecraft;
import net.minecraft.client.renderer.state.level.CameraRenderState;
import net.minecraft.world.phys.Vec3;
import org.joml.Matrix4f;
import org.joml.Vector4f;
import org.lwjgl.opengl.GL11C;
import org.lwjgl.opengl.GL14C;
import org.lwjgl.opengl.GL33C;
import org.lwjgl.vulkan.VK10;
import org.lwjgl.vulkan.VkCommandBuffer;

import java.util.Collections;
import java.util.Set;
import java.util.WeakHashMap;

/**
 * Unified Dual-Backend AMD FSR 4.1.2 Upscaling + FSR 4.0.2 Frame Generation pipeline for MC 26.4:
 *  - VulkanDirect: zero-copy VulkanGpuTexture + VulkanCommandEncoder transient CommandBuffer
 *  - OpenGL Interop: zero-copy RenderPearl GlTexture + GL_EXT_memory_object + Child-HWND Vulkan FG Swapchain
 */
public final class Fsr4DualPipeline {

    private static final Vector4f CLEAR_BLACK = new Vector4f(0.0f, 0.0f, 0.0f, 1.0f);
    private static final CameraReprojectionCore CAMERA = new CameraReprojectionCore();
    private static final DeferredDestroyQueue<RenderTarget> DEFERRED_DESTROY =
        new DeferredDestroyQueue<>(RenderTarget::destroyBuffers);

    private static RenderTarget lowResWorldTarget = null;
    private static RenderTarget lastNativeMainTarget = null;
    private static GpuTexture irisNoHandDepthTexture = null;
    private static int lowResW = 0;
    private static int lowResH = 0;

    private static boolean activeThisFrame = false;
    private static boolean upscaleActiveThisFrame = false;
    private static boolean fgActiveThisFrame = false;

    private static volatile boolean lastFrameRanFsr4 = false;
    private static volatile int lastDispatchRc = -1;
    private static boolean loggedFirstSuccess = false;
    private static boolean loggedErrorOnce = false;

    // RenderPearl OpenGL backend tracked mipmapped samplers
    private static final Set<Rdna4GlSamplerAccess> MIPMAPPED_GL_SAMPLERS = Collections.newSetFromMap(new WeakHashMap<>());
    private static float lastAppliedGlSamplerBias = 0.0f;

    public static void registerMipmappedGlSampler(Rdna4GlSamplerAccess sampler) {
        if (sampler != null) MIPMAPPED_GL_SAMPLERS.add(sampler);
    }

    public static void unregisterGlSampler(Rdna4GlSamplerAccess sampler) {
        if (sampler != null) MIPMAPPED_GL_SAMPLERS.remove(sampler);
    }

    private static void applyGlSamplerLodBias(float bias) {
        if (AmdBackendControllerCore.getActiveBackend() != ActiveBackend.OPENGL_INTEROP) return;
        if (Math.abs(bias - lastAppliedGlSamplerBias) < 1e-4f) return;
        lastAppliedGlSamplerBias = bias;
        for (Rdna4GlSamplerAccess s : MIPMAPPED_GL_SAMPLERS) {
            if (s != null && !s.rdna4boost$isClosed()) {
                int id = s.rdna4boost$getId();
                if (id > 0) GL33C.glSamplerParameterf(id, GL14C.GL_TEXTURE_LOD_BIAS, bias);
            }
        }
    }

    private static boolean isBackendPipelineReady(RenderTarget nativeMainTarget) {
        if (!AmdBackendControllerCore.isBackendReady() || !AmdBackendControllerCore.isFsr4SdkLoaded()) return false;
        if (nativeMainTarget == null || nativeMainTarget.width < 64 || nativeMainTarget.height < 64) return false;
        if (!NativeAmdBridge.ensureBundledMvSpirvUploaded()) return false;

        ActiveBackend backend = AmdBackendControllerCore.getActiveBackend();
        if (backend == ActiveBackend.VULKAN_DIRECT) {
            return AmdBackendController.getVulkanDevice() != null
                && nativeMainTarget.getColorTexture() instanceof VulkanGpuTexture;
        }
        if (backend == ActiveBackend.OPENGL_INTEROP) {
            return NativeAmdBridge.isGlVkReady()
                && nativeMainTarget.getColorTexture() instanceof Rdna4GlTextureAccess;
        }
        return false;
    }

    public static RenderTarget beginWorldRender(RenderTarget nativeMainTarget, CameraRenderState camState) {
        activeThisFrame = false;
        upscaleActiveThisFrame = false;
        fgActiveThisFrame = false;
        lastFrameRanFsr4 = false;
        lastNativeMainTarget = nativeMainTarget;
        irisNoHandDepthTexture = null;

        if (!AmdBackendControllerCore.isPipelineActive()) {
            CAMERA.clearMipBias();
            applyGlSamplerLodBias(0.0f);
            return null;
        }

        if (!isBackendPipelineReady(nativeMainTarget) || camState == null || camState.projectionMatrix == null) {
            applyGlSamplerLodBias(0.0f);
            return null;
        }

        Rdna4Config cfg = Rdna4Config.get();
        boolean wantUpscale = cfg.fsr4Mode != Rdna4Config.Fsr4QualityMode.OFF;
        boolean wantFg = cfg.frameGenEnabled && AmdBackendControllerCore.isFgSwapchainActive();
        if (!wantUpscale && !wantFg) {
            CAMERA.clearMipBias();
            applyGlSamplerLodBias(0.0f);
            return null;
        }

        DEFERRED_DESTROY.tick();

        int displayW = nativeMainTarget.width;
        int displayH = nativeMainTarget.height;
        int renderW = displayW;
        int renderH = displayH;

        if (wantUpscale) {
            int[] res = NativeAmdBridge.getFsr4RenderResolution(displayW, displayH, cfg.fsr4Mode.sdkMode);
            renderW = Math.max(64, Math.min(displayW, res[0]));
            renderH = Math.max(64, Math.min(displayH, res[1]));

            if (lowResWorldTarget == null || lowResW != renderW || lowResH != renderH) {
                if (lowResWorldTarget != null) {
                    DEFERRED_DESTROY.enqueue(lowResWorldTarget, 4);
                }
                lowResWorldTarget = new TextureTarget("rdna4boost_fsr_world", renderW, renderH, GpuFormat.RGBA8_UNORM, GpuFormat.D32_FLOAT);
                lowResW = renderW;
                lowResH = renderH;
                CAMERA.requestReset();
                Rdna4BoostClient.LOGGER.info("[RDNA4Boost] Allocated FSR 4 WorldTarget {}x{} -> {}x{} ({}, backend={})",
                    renderW, renderH, displayW, displayH, cfg.fsr4Mode.displayName, AmdBackendControllerCore.getActiveBackend());
            }

            // MC 26.4 uses Reversed-Z (clear depth = 0.0) in both Vulkan and RenderPearl OpenGL
            RenderSystem.getDevice().createCommandEncoder().clearColorAndDepthTextures(
                lowResWorldTarget.getColorTexture(), CLEAR_BLACK, lowResWorldTarget.getDepthTexture(), 0.0
            );
        }

        CAMERA.computeMipBias(wantUpscale, renderW, displayW);
        applyGlSamplerLodBias(CAMERA.getActiveMipLodBias());

        Vec3 pos = camState.pos != null ? camState.pos : Vec3.ZERO;
        Matrix4f viewRot = camState.viewRotationMatrix != null ? camState.viewRotationMatrix : new Matrix4f();
        CAMERA.prepareFrame(
            camState.projectionMatrix,
            viewRot,
            pos.x, pos.y, pos.z,
            camState.depthFar,
            camState.hudFov,
            AmdBackendControllerCore.getDepthMode(),
            wantUpscale,
            cfg.fsr4JitterEnabled,
            IrisPassProfiler.getFrameCount(),
            renderW, renderH, displayW
        );

        activeThisFrame = true;
        upscaleActiveThisFrame = wantUpscale;
        fgActiveThisFrame = wantFg;
        return wantUpscale ? lowResWorldTarget : null;
    }

    public static void endWorldRenderAndUpscale(RenderTarget nativeMainTarget, CameraRenderState camState) {
        applyGlSamplerLodBias(0.0f);
        if (!activeThisFrame) return;

        boolean runUpscale = upscaleActiveThisFrame;
        boolean runFg = fgActiveThisFrame;
        activeThisFrame = false;
        upscaleActiveThisFrame = false;
        fgActiveThisFrame = false;

        if (runUpscale && camState != null) {
            CAMERA.restoreUnjitteredProjection(camState.projectionMatrix);
        }

        RenderTarget srcTarget = runUpscale ? lowResWorldTarget : nativeMainTarget;
        if (srcTarget == null || nativeMainTarget == null) return;

        if (AmdBackendControllerCore.getActiveBackend() == ActiveBackend.VULKAN_DIRECT) {
            executeVulkanDirect(srcTarget, nativeMainTarget, runUpscale, runFg);
        } else if (AmdBackendControllerCore.getActiveBackend() == ActiveBackend.OPENGL_INTEROP) {
            executeOpenGlInterop(srcTarget, nativeMainTarget, runUpscale, runFg);
        }
    }

    private static void executeVulkanDirect(RenderTarget srcTarget, RenderTarget nativeMainTarget, boolean runUpscale, boolean runFg) {
        VulkanDevice vkDev = AmdBackendController.getVulkanDevice();
        if (vkDev == null) return;
        if (!(srcTarget.getColorTexture() instanceof VulkanGpuTexture worldColorVk) ||
            !(srcTarget.getDepthTexture() instanceof VulkanGpuTexture worldDepthVk) ||
            !(nativeMainTarget.getColorTexture() instanceof VulkanGpuTexture dstMainVk)) {
            return;
        }

        IrisPassProfiler.beginPass("RDNA4:FSR4_VK");
        try {
            VulkanCommandEncoder encoder = vkDev.createCommandEncoder();
            VkCommandBuffer cmd = encoder.allocateAndBeginTransientCommandBuffer();
            float actualDeltaMs = IrisPassProfiler.getFrameDeltaMs();

            long noHandVkImg = 0L;
            if (irisNoHandDepthTexture instanceof VulkanGpuTexture nhVk
                && !nhVk.isClosed()
                && nhVk.getWidth(0) == srcTarget.width
                && nhVk.getHeight(0) == srcTarget.height) {
                noHandVkImg = nhVk.vkImage();
            }

            Rdna4Config cfg = Rdna4Config.get();
            int rc = NativeAmdBridge.executeFsr4Vulkan(
                cmd.address(),
                worldColorVk.vkImage(),
                worldDepthVk.vkImage(),
                dstMainVk.vkImage(),
                noHandVkImg,
                srcTarget.width, srcTarget.height,
                nativeMainTarget.width, nativeMainTarget.height,
                CAMERA.getCurJitterPxX(), CAMERA.getCurJitterPxY(),
                CAMERA.getPrevJitterNdcX(), CAMERA.getPrevJitterNdcY(),
                CAMERA.getCurJitterNdcX(), CAMERA.getCurJitterNdcY(),
                cfg.fsr4Sharpness, actualDeltaMs,
                CAMERA.getCurCameraNear(), CAMERA.getCurCameraFar(), CAMERA.getCurCameraFovRad(),
                cfg.fsr4Sharpness > 0.001f,
                CAMERA.isResetHistoryNextFrame(),
                DepthMode.REVERSED_Z.nativeValue,
                runUpscale, runFg,
                CAMERA.getReprojArray(), CAMERA.getCurCamPos(), CAMERA.getCurCamUp(), CAMERA.getCurCamRight(), CAMERA.getCurCamForward()
            );

            int endRc = VK10.vkEndCommandBuffer(cmd);
            if (endRc != VK10.VK_SUCCESS) {
                throw new IllegalStateException("vkEndCommandBuffer failed (" + endRc + ")");
            }
            if (rc < 0 && rc != -10) {
                throw new IllegalStateException("Vulkan pass did not record output (" + rc + ")");
            }
            encoder.execute(cmd);

            lastDispatchRc = rc;
            lastFrameRanFsr4 = runUpscale && (rc == 0);
            CAMERA.finishFrame(rc == 0);
            logDispatchStatus("VulkanDirect", rc, runUpscale, runFg, srcTarget, nativeMainTarget);
        } catch (Throwable t) {
            lastDispatchRc = -99;
            lastFrameRanFsr4 = false;
            NativeAmdBridge.fgCancelPreparedFrame();
            requestReset();
            Rdna4BoostClient.LOGGER.error("[RDNA4Boost] Error during Vulkan FSR 4 / FrameGen pass", t);
            fallbackBlit(runUpscale, srcTarget, nativeMainTarget);
        } finally {
            IrisPassProfiler.endPass("RDNA4:FSR4_VK");
        }
    }

    private static void executeOpenGlInterop(RenderTarget srcTarget, RenderTarget nativeMainTarget, boolean runUpscale, boolean runFg) {
        if (!(srcTarget.getColorTexture() instanceof Rdna4GlTextureAccess worldColorGl) ||
            !(srcTarget.getDepthTexture() instanceof Rdna4GlTextureAccess worldDepthGl) ||
            !(nativeMainTarget.getColorTexture() instanceof Rdna4GlTextureAccess dstMainGl)) {
            return;
        }
        if (worldColorGl.rdna4boost$isClosed() || worldDepthGl.rdna4boost$isClosed() || dstMainGl.rdna4boost$isClosed()) return;

        IrisPassProfiler.beginPass("RDNA4:GLVK_FSR4");
        try {
            float actualDeltaMs = IrisPassProfiler.getFrameDeltaMs();

            int noHandGlTex = 0;
            if (irisNoHandDepthTexture instanceof Rdna4GlTextureAccess nhGl
                && !nhGl.rdna4boost$isClosed()
                && irisNoHandDepthTexture.getWidth(0) == srcTarget.width
                && irisNoHandDepthTexture.getHeight(0) == srcTarget.height) {
                noHandGlTex = nhGl.rdna4boost$glId();
            }

            Rdna4Config cfg = Rdna4Config.get();
            int rc = NativeAmdBridge.executeWorld(
                worldColorGl.rdna4boost$glId(),
                worldDepthGl.rdna4boost$glId(),
                noHandGlTex,
                dstMainGl.rdna4boost$glId(),
                srcTarget.width, srcTarget.height,
                nativeMainTarget.width, nativeMainTarget.height,
                CAMERA.getCurJitterPxX(), CAMERA.getCurJitterPxY(),
                CAMERA.getPrevJitterNdcX(), CAMERA.getPrevJitterNdcY(),
                CAMERA.getCurJitterNdcX(), CAMERA.getCurJitterNdcY(),
                cfg.fsr4Sharpness, actualDeltaMs,
                CAMERA.getCurCameraNear(), CAMERA.getCurCameraFar(), CAMERA.getCurCameraFovRad(),
                cfg.fsr4Sharpness > 0.001f,
                CAMERA.isResetHistoryNextFrame(),
                runUpscale, runFg,
                AmdBackendControllerCore.getDepthMode().nativeValue,
                CAMERA.getReprojArray(), CAMERA.getCurCamPos(), CAMERA.getCurCamUp(), CAMERA.getCurCamRight(), CAMERA.getCurCamForward()
            );

            lastDispatchRc = rc;
            lastFrameRanFsr4 = runUpscale && (rc == 0);
            CAMERA.finishFrame(rc == 0);
            logDispatchStatus("RenderPearl-GLVK", rc, runUpscale, runFg, srcTarget, nativeMainTarget);
        } catch (Throwable t) {
            lastDispatchRc = -99;
            lastFrameRanFsr4 = false;
            requestReset();
            Rdna4BoostClient.LOGGER.error("[RDNA4Boost] Error during RenderPearl GL<->Vulkan FSR 4 pass", t);
            fallbackBlit(runUpscale, srcTarget, nativeMainTarget);
        } finally {
            IrisPassProfiler.endPass("RDNA4:GLVK_FSR4");
        }
    }

    private static void fallbackBlit(boolean runUpscale, RenderTarget srcTarget, RenderTarget nativeMainTarget) {
        if (runUpscale && srcTarget != nativeMainTarget) {
            try {
                srcTarget.blitAndBlendToTexture(nativeMainTarget.getColorTextureView());
            } catch (RuntimeException fallbackError) {
                Rdna4BoostClient.LOGGER.error("[RDNA4Boost] World fallback blit failed", fallbackError);
            }
        }
    }

    private static void logDispatchStatus(String tag, int rc, boolean runUpscale, boolean runFg, RenderTarget src, RenderTarget dst) {
        if (rc == 0 && !loggedFirstSuccess) {
            loggedFirstSuccess = true;
            Rdna4BoostClient.LOGGER.info("[RDNA4Boost] {} FSR 4 Pipeline is LIVE (upscale={}, fg={}, {}x{} -> {}x{})!",
                tag, runUpscale, runFg, src.width, src.height, dst.width, dst.height);
        } else if (rc != 0 && !loggedErrorOnce) {
            loggedErrorOnce = true;
            Rdna4BoostClient.LOGGER.warn("[RDNA4Boost] {} FSR 4 dispatch returned rc={} (linear blit fallback active)", tag, rc);
        }
    }

    public static boolean tryPresentViaVulkanFg() {
        if (AmdBackendControllerCore.getActiveBackend() != ActiveBackend.OPENGL_INTEROP) return false;
        if (!AmdBackendControllerCore.isPipelineActive() || !NativeAmdBridge.isGlVkReady()) return false;
        if (!Rdna4Config.get().frameGenEnabled) return false;

        Minecraft mc = Minecraft.getInstance();
        RenderTarget main = lastNativeMainTarget;
        if (main == null) return false;
        if (!(main.getColorTexture() instanceof Rdna4GlTextureAccess colorGl) || colorGl.rdna4boost$isClosed()) {
            NativeAmdBridge.setPresenterVisible(false);
            return false;
        }

        boolean vsync = mc.options != null && Boolean.TRUE.equals(mc.options.enableVsync().get());
        int presented = NativeAmdBridge.present(colorGl.rdna4boost$glId(), main.width, main.height, true, vsync);
        if (presented != 1) requestReset();
        return presented == 1;
    }

    public static void requestReset() {
        CAMERA.requestReset();
        loggedErrorOnce = false;
    }

    public static void suspendIdle() {
        activeThisFrame = false;
        upscaleActiveThisFrame = false;
        fgActiveThisFrame = false;
        lastFrameRanFsr4 = false;
        CAMERA.clearMipBias();
        applyGlSamplerLodBias(0.0f);
        DEFERRED_DESTROY.flushAll();
        if (lowResWorldTarget != null) {
            try { lowResWorldTarget.destroyBuffers(); } catch (Throwable ignored) {}
            lowResWorldTarget = null;
        }
        lowResW = lowResH = 0;
        CAMERA.requestReset();
        if (NativeAmdBridge.isLoaded()) {
            if (AmdBackendControllerCore.getActiveBackend() == ActiveBackend.VULKAN_DIRECT) {
                NativeAmdBridge.suspendIdleVk();
            } else if (AmdBackendControllerCore.getActiveBackend() == ActiveBackend.OPENGL_INTEROP) {
                try { GL11C.glFinish(); } catch (Throwable ignored) {}
                NativeAmdBridge.suspendIdleGlVk();
            }
        }
    }

    public static void shutdown() {
        applyGlSamplerLodBias(0.0f);
        DEFERRED_DESTROY.flushAll();
        if (lowResWorldTarget != null) {
            try { lowResWorldTarget.destroyBuffers(); } catch (Throwable ignored) {}
            lowResWorldTarget = null;
        }
        lowResW = lowResH = 0;
        CAMERA.requestReset();
    }

    public static void setIrisNoHandDepthTexture(GpuTexture depthTex) { irisNoHandDepthTexture = depthTex; }
    public static void setLastNativeMainTarget(RenderTarget target) { if (target != null) lastNativeMainTarget = target; }
    public static boolean isActiveThisFrame() { return activeThisFrame; }
    public static boolean isUpscaleActiveThisFrame() { return upscaleActiveThisFrame; }
    public static float getActiveMipLodBias() { return CAMERA.getActiveMipLodBias(); }
    public static float getActiveShaderGradScale() { return CAMERA.getActiveShaderGradScale(); }
    public static RenderTarget getLowResWorldTarget() { return lowResWorldTarget; }
    public static RenderTarget getLastNativeMainTarget() { return lastNativeMainTarget; }
    public static boolean isLastFrameRanFsr4() { return lastFrameRanFsr4; }
    public static int getLastDispatchRc() { return lastDispatchRc; }
    public static float getLastGpuMs() { return NativeAmdBridge.getFsr4LastGpuMs(); }
}
