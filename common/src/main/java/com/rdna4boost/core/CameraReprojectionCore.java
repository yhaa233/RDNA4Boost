package com.rdna4boost.core;

import com.rdna4boost.api.DepthMode;
import com.rdna4boost.nativebridge.NativeAmdBridge;
import org.joml.Matrix4f;

/**
 * Shared temporal camera reprojection, Halton sub-pixel jitter, floating origin,
 * and MIP LOD bias math used identically across all MC versions (1.21.1 - 26.4)
 * and both Vulkan Direct & OpenGL Interop backends.
 */
public final class CameraReprojectionCore {

    private boolean hasPrevFrame = false;
    private final Matrix4f prevViewProj = new Matrix4f();
    private double prevCamX = 0.0, prevCamY = 0.0, prevCamZ = 0.0;
    private float prevJitterNdcX = 0.0f, prevJitterNdcY = 0.0f;

    private final Matrix4f savedUnjitteredProj = new Matrix4f();
    private final Matrix4f currentReprojMat = new Matrix4f();
    private final float[] reprojArray = new float[16];

    private boolean hasFgOrigin = false;
    private double fgOriginX = 0.0, fgOriginY = 0.0, fgOriginZ = 0.0;
    private final float[] curCamPos = new float[3];
    private final float[] curCamUp = new float[]{ 0f, 1f, 0f };
    private final float[] curCamRight = new float[]{ 1f, 0f, 0f };
    private final float[] curCamForward = new float[]{ 0f, 0f, -1f };

    private float curJitterPxX = 0.0f, curJitterPxY = 0.0f;
    private float curJitterNdcX = 0.0f, curJitterNdcY = 0.0f;
    private float curCameraNear = 0.05f;
    private float curCameraFar = 512.0f;
    private float curCameraFovRad = (float) Math.toRadians(70.0);

    private volatile float currentMipLodBias = 0.0f;
    private volatile float currentShaderGradScale = 1.0f;
    private boolean resetHistoryNextFrame = true;

    public void computeMipBias(boolean wantUpscale, int renderW, int displayW) {
        if (wantUpscale && renderW > 0 && renderW < displayW) {
            float bias = (float) (Math.log((double) renderW / (double) displayW) / Math.log(2.0)) - 0.25f;
            currentMipLodBias = Math.max(-2.0f, Math.min(0.0f, bias));
            currentShaderGradScale = (float) Math.pow(2.0, currentMipLodBias);
        } else {
            currentMipLodBias = 0.0f;
            currentShaderGradScale = 1.0f;
        }
    }

    public void clearMipBias() {
        currentMipLodBias = 0.0f;
        currentShaderGradScale = 1.0f;
    }

    /**
     * Captures unjittered projection + view rotation, extracts exact Near/Far/FOV for the active DepthMode,
     * computes camera-relative prevClipFromCurClip, anchors floating FG origin, and optionally applies Halton jitter
     * in-place to projMat.
     */
    public void prepareFrame(
        Matrix4f projMat,
        Matrix4f viewRot,
        double camX, double camY, double camZ,
        float fallbackDepthFar,
        float fallbackFovDeg,
        DepthMode depthMode,
        boolean wantUpscale,
        boolean jitterEnabled,
        long frameIdx,
        int renderW, int renderH, int displayW
    ) {
        savedUnjitteredProj.set(projMat);

        float m11 = Math.abs(savedUnjitteredProj.m11());
        if (m11 > 1e-4f) {
            curCameraFovRad = (float) Math.max(0.05, Math.min(3.0, 2.0 * Math.atan(1.0 / m11)));
        } else {
            curCameraFovRad = (float) Math.toRadians(fallbackFovDeg > 10.0f ? fallbackFovDeg : 70.0f);
        }

        extractNearFar(savedUnjitteredProj, depthMode, fallbackDepthFar);

        Matrix4f curViewRot = (viewRot != null) ? viewRot : new Matrix4f();
        Matrix4f curVP = new Matrix4f(savedUnjitteredProj).mul(curViewRot);

        curCamRight[0]   = curViewRot.m00(); curCamRight[1]   = curViewRot.m10(); curCamRight[2]   = curViewRot.m20();
        curCamUp[0]      = curViewRot.m01(); curCamUp[1]      = curViewRot.m11(); curCamUp[2]      = curViewRot.m21();
        curCamForward[0] = -curViewRot.m02(); curCamForward[1] = -curViewRot.m12(); curCamForward[2] = -curViewRot.m22();

        double dx = camX - prevCamX;
        double dy = camY - prevCamY;
        double dz = camZ - prevCamZ;
        double distSq = dx * dx + dy * dy + dz * dz;

        if (!hasPrevFrame || resetHistoryNextFrame || distSq > 64.0) {
            currentReprojMat.identity();
            resetHistoryNextFrame = true;
            hasFgOrigin = false;
        } else {
            Matrix4f invCurVP = new Matrix4f(curVP).invert();
            Matrix4f deltaTrans = new Matrix4f().translation((float) dx, (float) dy, (float) dz);
            currentReprojMat.set(prevViewProj).mul(deltaTrans).mul(invCurVP);
        }
        currentReprojMat.get(reprojArray);

        if (!hasFgOrigin) {
            fgOriginX = camX;
            fgOriginY = camY;
            fgOriginZ = camZ;
            hasFgOrigin = true;
        }
        curCamPos[0] = (float) (camX - fgOriginX);
        curCamPos[1] = (float) (camY - fgOriginY);
        curCamPos[2] = (float) (camZ - fgOriginZ);

        if (wantUpscale && jitterEnabled && renderW > 0 && renderH > 0) {
            float[] jitter = NativeAmdBridge.getFsr4JitterOffset((int) (frameIdx & 0x7FFFFFFFL), renderW, displayW);
            curJitterPxX = jitter[0];
            curJitterPxY = jitter[1];
            curJitterNdcX = (2.0f * curJitterPxX) / (float) renderW;
            curJitterNdcY = (2.0f * curJitterPxY) / (float) renderH;

            Matrix4f jittered = new Matrix4f()
                .translation(curJitterNdcX, curJitterNdcY, 0.0f)
                .mul(savedUnjitteredProj);
            projMat.set(jittered);
        } else {
            curJitterPxX = curJitterPxY = 0.0f;
            curJitterNdcX = curJitterNdcY = 0.0f;
        }

        prevViewProj.set(curVP);
        prevCamX = camX;
        prevCamY = camY;
        prevCamZ = camZ;
        hasPrevFrame = true;
    }

    private void extractNearFar(Matrix4f proj, DepthMode depthMode, float fallbackFar) {
        float m22 = proj.m22();
        float m32 = proj.m32();
        float safeFallbackFar = fallbackFar > 1.0f ? fallbackFar : 512.0f;
        curCameraNear = 0.05f;
        curCameraFar = safeFallbackFar;

        if (depthMode == DepthMode.REVERSED_Z) {
            // Reversed-Z [1..0]: m22 = n/(f-n), m32 = n*f/(f-n) => near = m32/(1+m22), far = m32/m22
            if (m32 > 1e-5f && (1.0f + m22) > 1e-4f) {
                float n = m32 / (1.0f + m22);
                if (n > 0.005f && n < 10.0f) curCameraNear = n;
            }
            if (m22 > 1e-6f && m32 > 1e-5f) {
                float f = m32 / m22;
                if (f > curCameraNear + 1.0f && f < 65536.0f) curCameraFar = f;
            }
        } else if (depthMode == DepthMode.ZERO_TO_ONE) {
            // Standard [0..1]: m22 = -f/(f-n), m32 = -n*f/(f-n) => near = m32/m22, far = m32/(1+m22)
            if (Math.abs(m22) > 1e-4f && Math.abs(m32) > 1e-5f) {
                float n = m32 / m22;
                if (n > 0.005f && n < 10.0f) curCameraNear = n;
            }
            if (Math.abs(1.0f + m22) > 1e-6f && Math.abs(m32) > 1e-5f) {
                float f = m32 / (1.0f + m22);
                if (f > curCameraNear + 1.0f && f < 65536.0f) curCameraFar = f;
            }
        } else {
            // OpenGL [-1..1]: m22 = -(f+n)/(f-n), m32 = -2*f*n/(f-n) => near = m32/(m22-1), far = m32/(m22+1)
            if (Math.abs(m22 - 1.0f) > 1e-4f && Math.abs(m32) > 1e-5f) {
                float n = m32 / (m22 - 1.0f);
                if (n > 0.005f && n < 10.0f) curCameraNear = n;
            }
            if (Math.abs(m22 + 1.0f) > 1e-6f && Math.abs(m32) > 1e-5f) {
                float f = m32 / (m22 + 1.0f);
                if (f > curCameraNear + 1.0f && f < 65536.0f) curCameraFar = f;
            }
        }
    }

    public void restoreUnjitteredProjection(Matrix4f projMat) {
        if (projMat != null) {
            projMat.set(savedUnjitteredProj);
        }
    }

    public void finishFrame(boolean succeeded) {
        resetHistoryNextFrame = !succeeded;
        prevJitterNdcX = curJitterNdcX;
        prevJitterNdcY = curJitterNdcY;
    }

    public void requestReset() {
        resetHistoryNextFrame = true;
        hasPrevFrame = false;
        hasFgOrigin = false;
    }

    public float[] getReprojArray() { return reprojArray; }
    public float[] getCurCamPos() { return curCamPos; }
    public float[] getCurCamUp() { return curCamUp; }
    public float[] getCurCamRight() { return curCamRight; }
    public float[] getCurCamForward() { return curCamForward; }
    public float getCurJitterPxX() { return curJitterPxX; }
    public float getCurJitterPxY() { return curJitterPxY; }
    public float getPrevJitterNdcX() { return prevJitterNdcX; }
    public float getPrevJitterNdcY() { return prevJitterNdcY; }
    public float getCurJitterNdcX() { return curJitterNdcX; }
    public float getCurJitterNdcY() { return curJitterNdcY; }
    public float getCurCameraNear() { return curCameraNear; }
    public float getCurCameraFar() { return curCameraFar; }
    public float getCurCameraFovRad() { return curCameraFovRad; }
    public boolean isResetHistoryNextFrame() { return resetHistoryNextFrame; }
    public float getActiveMipLodBias() { return currentMipLodBias; }
    public float getActiveShaderGradScale() { return currentShaderGradScale; }
}
