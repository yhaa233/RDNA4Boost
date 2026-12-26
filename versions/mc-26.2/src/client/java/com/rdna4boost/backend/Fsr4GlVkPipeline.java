package com.rdna4boost.backend;

import com.mojang.blaze3d.GpuFormat;
import com.mojang.blaze3d.opengl.GlSampler;
import com.mojang.blaze3d.opengl.GlTexture;
import com.mojang.blaze3d.pipeline.RenderTarget;
import com.mojang.blaze3d.pipeline.TextureTarget;
import com.mojang.blaze3d.systems.RenderSystem;
import com.mojang.blaze3d.textures.GpuTexture;
import com.rdna4boost.Rdna4BoostClient;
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

import java.util.Collections;
import java.util.Set;
import java.util.WeakHashMap;

public final class Fsr4GlVkPipeline {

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

    private static final Set<GlSampler> MIPMAPPED_SAMPLERS = Collections.newSetFromMap(new WeakHashMap<>());
    private static float lastAppliedGlSamplerBias = 0.0f;

    public static void registerMipmappedSampler(GlSampler sampler) {
        if (sampler != null) MIPMAPPED_SAMPLERS.add(sampler);
    }

    public static void unregisterSampler(GlSampler sampler) {
        if (sampler != null) MIPMAPPED_SAMPLERS.remove(sampler);
    }

    private static void applyGlSamplerLodBias(float bias) {
        if (Math.abs(bias - lastAppliedGlSamplerBias) < 1e-4f) return;
        lastAppliedGlSamplerBias = bias;
        for (GlSampler s : MIPMAPPED_SAMPLERS) {
            if (s != null && !s.isClosed()) {
                int id = s.getId();
                if (id > 0) GL33C.glSamplerParameterf(id, GL14C.GL_TEXTURE_LOD_BIAS, bias);
            }
        }
    }

    public static boolean isPipelineReady(RenderTarget nativeMainTarget) {
        if (!AmdBackendControllerCore.isBackendReady() || !NativeAmdBridge.isGlVkReady()) return false;
        if (nativeMainTarget == null || nativeMainTarget.width < 64 || nativeMainTarget.height < 64) return false;
        if (!(nativeMainTarget.getColorTexture() instanceof GlTexture)) return false;
        return NativeAmdBridge.ensureBundledMvSpirvUploaded();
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
        if (!isPipelineReady(nativeMainTarget) || camState == null || camState.projectionMatrix == null) {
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
                if (lowResWorldTarget != null) DEFERRED_DESTROY.enqueue(lowResWorldTarget, 4);
                lowResWorldTarget = new TextureTarget("rdna4boost_fsr_world", renderW, renderH, true, GpuFormat.RGBA8_UNORM);
                lowResW = renderW;
                lowResH = renderH;
                CAMERA.requestReset();
                Rdna4BoostClient.LOGGER.info("[RDNA4Boost-26.2] Allocated FSR 4 GL WorldTarget {}x{} -> {}x{} ({})",
                    renderW, renderH, displayW, displayH, cfg.fsr4Mode.displayName);
            }

            RenderSystem.getDevice().createCommandEncoder().clearColorAndDepthTextures(
                lowResWorldTarget.getColorTexture(), CLEAR_BLACK, lowResWorldTarget.getDepthTexture(), 0.0
            );
        }

        CAMERA.computeMipBias(wantUpscale, renderW, displayW);
        applyGlSamplerLodBias(CAMERA.getActiveMipLodBias());

        Vec3 pos = camState.pos != null ? camState.pos : Vec3.ZERO;
        Matrix4f viewRot = camState.viewRotationMatrix != null ? camState.viewRotationMatrix : new Matrix4f();
        CAMERA.prepareFrame(
            camState.projectionMatrix, viewRot, pos.x, pos.y, pos.z, camState.depthFar, camState.hudFov,
            DepthMode.REVERSED_Z, wantUpscale, cfg.fsr4JitterEnabled,
            IrisPassProfiler.getFrameCount(), renderW, renderH, displayW
        );

        activeThisFrame = true;
        upscaleActiveThisFrame = wantUpscale;
        fgActiveThisFrame = wantFg;
        return wantUpscale ? lowResWorldTarget : null;
    }

    public static void endWorldRenderAndUpscale(RenderTarget nativeMainTarget, Matrix4f projMat) {
        applyGlSamplerLodBias(0.0f);
        if (!activeThisFrame) return;

        boolean runUpscale = upscaleActiveThisFrame;
        boolean runFg = fgActiveThisFrame;
        activeThisFrame = false;
        upscaleActiveThisFrame = false;
        fgActiveThisFrame = false;

        if (runUpscale) CAMERA.restoreUnjitteredProjection(projMat);

        RenderTarget srcTarget = runUpscale ? lowResWorldTarget : nativeMainTarget;
        if (srcTarget == null || nativeMainTarget == null) return;
        if (!(srcTarget.getColorTexture() instanceof GlTexture worldColorGl) ||
            !(srcTarget.getDepthTexture() instanceof GlTexture worldDepthGl) ||
            !(nativeMainTarget.getColorTexture() instanceof GlTexture dstMainGl)) {
            return;
        }
        if (worldColorGl.isClosed() || worldDepthGl.isClosed() || dstMainGl.isClosed()) return;

        IrisPassProfiler.beginPass("RDNA4:GLVK_FSR4");
        try {
            int noHandGlTex = 0;
            if (irisNoHandDepthTexture instanceof GlTexture nhGl
                && !nhGl.isClosed()
                && nhGl.getWidth(0) == srcTarget.width
                && nhGl.getHeight(0) == srcTarget.height) {
                noHandGlTex = nhGl.glId();
            }

            Rdna4Config cfg = Rdna4Config.get();
            int rc = NativeAmdBridge.executeWorld(
                worldColorGl.glId(), worldDepthGl.glId(), noHandGlTex, dstMainGl.glId(),
                srcTarget.width, srcTarget.height, nativeMainTarget.width, nativeMainTarget.height,
                CAMERA.getCurJitterPxX(), CAMERA.getCurJitterPxY(),
                CAMERA.getPrevJitterNdcX(), CAMERA.getPrevJitterNdcY(),
                CAMERA.getCurJitterNdcX(), CAMERA.getCurJitterNdcY(),
                cfg.fsr4Sharpness, IrisPassProfiler.getFrameDeltaMs(),
                CAMERA.getCurCameraNear(), CAMERA.getCurCameraFar(), CAMERA.getCurCameraFovRad(),
                cfg.fsr4Sharpness > 0.001f, CAMERA.isResetHistoryNextFrame(),
                runUpscale, runFg, DepthMode.REVERSED_Z.nativeValue,
                CAMERA.getReprojArray(), CAMERA.getCurCamPos(), CAMERA.getCurCamUp(), CAMERA.getCurCamRight(), CAMERA.getCurCamForward()
            );

            lastDispatchRc = rc;
            lastFrameRanFsr4 = runUpscale && (rc == 0);
            CAMERA.finishFrame(rc == 0);

            if (rc == 0 && !loggedFirstSuccess) {
                loggedFirstSuccess = true;
                Rdna4BoostClient.LOGGER.info("[RDNA4Boost-26.2] GL<->Vulkan AMD FSR 4 Pipeline is LIVE (upscale={}, fg={}, {}x{} -> {}x{})!",
                    runUpscale, runFg, srcTarget.width, srcTarget.height, nativeMainTarget.width, nativeMainTarget.height);
            } else if (rc != 0 && !loggedErrorOnce) {
                loggedErrorOnce = true;
                Rdna4BoostClient.LOGGER.warn("[RDNA4Boost-26.2] FSR 4 GL-VK execute returned rc={}", rc);
            }
        } catch (Throwable t) {
            Rdna4BoostClient.LOGGER.error("[RDNA4Boost-26.2] Error during GL<->Vulkan FSR 4 pass", t);
        } finally {
            IrisPassProfiler.endPass("RDNA4:GLVK_FSR4");
        }
    }

    public static boolean tryPresentViaVulkanFg() {
        if (!AmdBackendControllerCore.isPipelineActive() || !NativeAmdBridge.isGlVkReady()) return false;
        if (!Rdna4Config.get().frameGenEnabled) return false;
        Minecraft mc = Minecraft.getInstance();
        RenderTarget main = lastNativeMainTarget;
        if (mc == null || main == null) return false;
        if (!(main.getColorTexture() instanceof GlTexture colorGl) || colorGl.isClosed()) {
            NativeAmdBridge.setPresenterVisible(false);
            return false;
        }

        boolean vsync = mc.options != null && Boolean.TRUE.equals(mc.options.enableVsync().get());
        int presented = NativeAmdBridge.present(colorGl.glId(), main.width, main.height, true, vsync);
        if (presented != 1) requestReset();
        return presented == 1;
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
        if (NativeAmdBridge.isGlVkReady()) {
            try { GL11C.glFinish(); } catch (Throwable ignored) {}
            NativeAmdBridge.suspendIdleGlVk();
        }
    }

    public static void requestReset() {
        CAMERA.requestReset();
        loggedErrorOnce = false;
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
