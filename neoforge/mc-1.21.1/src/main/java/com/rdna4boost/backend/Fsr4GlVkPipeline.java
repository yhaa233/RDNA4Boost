package com.rdna4boost.backend;

import com.mojang.blaze3d.pipeline.RenderTarget;
import com.mojang.blaze3d.pipeline.TextureTarget;
import com.rdna4boost.Rdna4BoostClient;
import com.rdna4boost.api.DepthMode;
import com.rdna4boost.config.Rdna4Config;
import com.rdna4boost.core.AmdBackendControllerCore;
import com.rdna4boost.core.CameraReprojectionCore;
import com.rdna4boost.core.DeferredDestroyQueue;
import com.rdna4boost.nativebridge.NativeAmdBridge;
import com.rdna4boost.profiler.IrisPassProfiler;
import net.minecraft.client.Camera;
import net.minecraft.client.Minecraft;
import net.minecraft.world.phys.Vec3;
import org.joml.Matrix4f;
import org.lwjgl.opengl.GL11C;
import org.lwjgl.opengl.GL30C;

/**
 * OpenGL RenderTarget (GL texture ID) <-> External Vulkan AMD FSR 4.1.2 + FrameGen pipeline for MC 1.21.1 NeoForge.
 * Supports NeoForge RenderTarget stencil buffers and AFTER_LEVEL world render stage integration.
 */
public final class Fsr4GlVkPipeline {

    private static final CameraReprojectionCore CAMERA = new CameraReprojectionCore();
    private static final DeferredDestroyQueue<RenderTarget> DEFERRED_DESTROY =
        new DeferredDestroyQueue<>(RenderTarget::destroyBuffers);

    private static RenderTarget lowResWorldTarget = null;
    private static RenderTarget lastNativeMainTarget = null;
    private static int irisNoHandDepthTexId = 0;
    private static int irisNoHandDepthW = 0;
    private static int irisNoHandDepthH = 0;
    private static int lowResW = 0;
    private static int lowResH = 0;
    private static boolean lowResStencil = false;

    private static boolean activeThisFrame = false;
    private static boolean upscaleActiveThisFrame = false;
    private static boolean fgActiveThisFrame = false;

    private static volatile boolean lastFrameRanFsr4 = false;
    private static volatile int lastDispatchRc = -1;
    private static boolean loggedFirstSuccess = false;
    private static boolean loggedErrorOnce = false;

    public static RenderTarget beginWorldRender(RenderTarget nativeMainTarget, Camera camera, Matrix4f viewRot, Matrix4f projMat, float depthFar) {
        activeThisFrame = false;
        upscaleActiveThisFrame = false;
        fgActiveThisFrame = false;
        lastFrameRanFsr4 = false;
        lastNativeMainTarget = nativeMainTarget;
        irisNoHandDepthTexId = 0;
        irisNoHandDepthW = 0;
        irisNoHandDepthH = 0;

        if (!AmdBackendControllerCore.isPipelineActive()
            || !AmdBackendControllerCore.isBackendReady()
            || !AmdBackendControllerCore.isFsr4SdkLoaded()
            || !NativeAmdBridge.isGlVkReady()
            || !NativeAmdBridge.ensureBundledMvSpirvUploaded()) {
            CAMERA.clearMipBias();
            return null;
        }
        if (nativeMainTarget == null || nativeMainTarget.width < 64 || nativeMainTarget.height < 64
            || camera == null || projMat == null) {
            CAMERA.clearMipBias();
            return null;
        }

        Rdna4Config cfg = Rdna4Config.get();
        boolean wantUpscale = cfg.fsr4Mode != Rdna4Config.Fsr4QualityMode.OFF;
        boolean wantFg = cfg.frameGenEnabled && AmdBackendControllerCore.isFgSwapchainActive();
        if (!wantUpscale && !wantFg) {
            CAMERA.clearMipBias();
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
            boolean needStencil = nativeMainTarget.isStencilEnabled();

            if (lowResWorldTarget == null || lowResW != renderW || lowResH != renderH || lowResStencil != needStencil) {
                if (lowResWorldTarget != null) {
                    DEFERRED_DESTROY.enqueue(lowResWorldTarget, 4);
                }
                lowResWorldTarget = new TextureTarget(renderW, renderH, true, Minecraft.ON_OSX);
                if (needStencil) {
                    lowResWorldTarget.enableStencil();
                }
                lowResW = renderW;
                lowResH = renderH;
                lowResStencil = lowResWorldTarget.isStencilEnabled();
                CAMERA.requestReset();
                Rdna4BoostClient.LOGGER.info("[RDNA4Boost-1.21.1-NeoForge] Allocated FSR 4 WorldTarget {}x{} -> {}x{} ({}, stencil={})",
                    renderW, renderH, displayW, displayH, cfg.fsr4Mode.displayName, lowResStencil);
            }
            lowResWorldTarget.setClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            lowResWorldTarget.clear(Minecraft.ON_OSX);
            lowResWorldTarget.bindWrite(true);
        }

        CAMERA.computeMipBias(wantUpscale, renderW, displayW);

        Vec3 pos = camera.getPosition();
        Matrix4f vr = viewRot != null ? new Matrix4f(viewRot) : new Matrix4f();
        CAMERA.prepareFrame(
            projMat, vr, pos.x, pos.y, pos.z,
            depthFar, 70.0f,
            DepthMode.GL_NEG1_TO_1,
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

    /**
     * Aborts an in-flight world frame if an exception occurs during LevelRenderer.renderLevel
     * prior to NeoForge AFTER_LEVEL / FSR upscale, cleanly restoring projection and mainRenderTarget.
     */
    public static void abortWorldRender(RenderTarget nativeMainTarget, Matrix4f projMat) {
        if (!activeThisFrame) return;
        boolean runUpscale = upscaleActiveThisFrame;
        activeThisFrame = false;
        upscaleActiveThisFrame = false;
        fgActiveThisFrame = false;
        lastFrameRanFsr4 = false;
        if (runUpscale && projMat != null) {
            CAMERA.restoreUnjitteredProjection(projMat);
        }
        requestReset();
        if (nativeMainTarget != null) {
            nativeMainTarget.bindWrite(true);
        }
    }

    public static void endWorldRenderAndUpscale(RenderTarget nativeMainTarget, Matrix4f projMat) {
        if (!activeThisFrame) return;

        boolean runUpscale = upscaleActiveThisFrame;
        boolean runFg = fgActiveThisFrame;
        activeThisFrame = false;
        upscaleActiveThisFrame = false;
        fgActiveThisFrame = false;

        if (runUpscale && projMat != null) {
            CAMERA.restoreUnjitteredProjection(projMat);
        }

        RenderTarget srcTarget = runUpscale ? lowResWorldTarget : nativeMainTarget;
        if (srcTarget == null || nativeMainTarget == null) return;

        int worldColorId = srcTarget.getColorTextureId();
        int worldDepthId = srcTarget.getDepthTextureId();
        int dstMainId = nativeMainTarget.getColorTextureId();
        if (worldColorId <= 0 || worldDepthId <= 0 || dstMainId <= 0) {
            fallbackBlit(runUpscale, srcTarget, nativeMainTarget);
            nativeMainTarget.bindWrite(true);
            return;
        }

        IrisPassProfiler.beginPass("RDNA4:GLVK_FSR4");
        try {
            int noHandTex = (irisNoHandDepthTexId > 0
                && irisNoHandDepthW == srcTarget.width
                && irisNoHandDepthH == srcTarget.height) ? irisNoHandDepthTexId : 0;

            Rdna4Config cfg = Rdna4Config.get();
            float actualDeltaMs = IrisPassProfiler.getFrameDeltaMs();

            int rc = NativeAmdBridge.executeWorld(
                worldColorId,
                worldDepthId,
                noHandTex,
                dstMainId,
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
                DepthMode.GL_NEG1_TO_1.nativeValue,
                CAMERA.getReprojArray(), CAMERA.getCurCamPos(), CAMERA.getCurCamUp(), CAMERA.getCurCamRight(), CAMERA.getCurCamForward()
            );

            lastDispatchRc = rc;
            lastFrameRanFsr4 = runUpscale && (rc == 0);
            CAMERA.finishFrame(rc == 0);

            if (rc == 0 && !loggedFirstSuccess) {
                loggedFirstSuccess = true;
                Rdna4BoostClient.LOGGER.info("[RDNA4Boost-1.21.1-NeoForge] GL<->Vulkan FSR 4 Pipeline is LIVE (upscale={}, fg={}, {}x{} -> {}x{})!",
                    runUpscale, runFg, srcTarget.width, srcTarget.height, nativeMainTarget.width, nativeMainTarget.height);
            } else if (rc != 0 && !loggedErrorOnce) {
                loggedErrorOnce = true;
                Rdna4BoostClient.LOGGER.warn("[RDNA4Boost-1.21.1-NeoForge] GL<->Vulkan FSR 4 dispatch rc={} (linear fallback active)", rc);
            }
        } catch (Throwable t) {
            lastDispatchRc = -99;
            lastFrameRanFsr4 = false;
            requestReset();
            Rdna4BoostClient.LOGGER.error("[RDNA4Boost-1.21.1-NeoForge] Error during GL<->Vulkan FSR 4 pass", t);
            fallbackBlit(runUpscale, srcTarget, nativeMainTarget);
        } finally {
            nativeMainTarget.bindWrite(true);
            IrisPassProfiler.endPass("RDNA4:GLVK_FSR4");
        }
    }

    private static void fallbackBlit(boolean runUpscale, RenderTarget src, RenderTarget dst) {
        if (!runUpscale || src == null || dst == null || src == dst) return;
        try {
            int prevRead = GL11C.glGetInteger(GL30C.GL_READ_FRAMEBUFFER_BINDING);
            int prevDraw = GL11C.glGetInteger(GL30C.GL_DRAW_FRAMEBUFFER_BINDING);
            GL30C.glBindFramebuffer(GL30C.GL_READ_FRAMEBUFFER, src.frameBufferId);
            GL30C.glBindFramebuffer(GL30C.GL_DRAW_FRAMEBUFFER, dst.frameBufferId);
            GL30C.glBlitFramebuffer(0, 0, src.width, src.height, 0, 0, dst.width, dst.height,
                GL11C.GL_COLOR_BUFFER_BIT, GL11C.GL_LINEAR);
            GL30C.glBindFramebuffer(GL30C.GL_READ_FRAMEBUFFER, prevRead);
            GL30C.glBindFramebuffer(GL30C.GL_DRAW_FRAMEBUFFER, prevDraw);
        } catch (Throwable ignored) {}
    }

    public static boolean tryPresentViaVulkanFg() {
        if (!AmdBackendControllerCore.isPipelineActive() || !NativeAmdBridge.isGlVkReady()) return false;
        if (!Rdna4Config.get().frameGenEnabled) return false;

        Minecraft mc = Minecraft.getInstance();
        RenderTarget main = lastNativeMainTarget != null ? lastNativeMainTarget : (mc != null ? mc.getMainRenderTarget() : null);
        if (main == null || main.getColorTextureId() <= 0) {
            NativeAmdBridge.setPresenterVisible(false);
            return false;
        }
        boolean vsync = mc != null && mc.options != null && Boolean.TRUE.equals(mc.options.enableVsync().get());
        int presented = NativeAmdBridge.present(main.getColorTextureId(), main.width, main.height, true, vsync);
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
        DEFERRED_DESTROY.flushAll();
        if (lowResWorldTarget != null) {
            try { lowResWorldTarget.destroyBuffers(); } catch (Throwable ignored) {}
            lowResWorldTarget = null;
        }
        lowResW = lowResH = 0;
        lowResStencil = false;
        CAMERA.requestReset();
        if (NativeAmdBridge.isLoaded()) {
            try { GL11C.glFinish(); } catch (Throwable ignored) {}
            NativeAmdBridge.suspendIdleGlVk();
        }
    }

    public static void shutdown() {
        activeThisFrame = false;
        upscaleActiveThisFrame = false;
        fgActiveThisFrame = false;
        lastFrameRanFsr4 = false;
        DEFERRED_DESTROY.flushAll();
        if (lowResWorldTarget != null) {
            try { lowResWorldTarget.destroyBuffers(); } catch (Throwable ignored) {}
            lowResWorldTarget = null;
        }
        lowResW = lowResH = 0;
        lowResStencil = false;
        CAMERA.requestReset();
    }

    public static void setIrisNoHandDepthTexture(int glTexId, int w, int h) {
        irisNoHandDepthTexId = glTexId;
        irisNoHandDepthW = w;
        irisNoHandDepthH = h;
    }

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
