#ifndef RDNA4_EXPORTS
#define RDNA4_EXPORTS
#endif
#include "rdna4_core_api.h"

#include <jni.h>
#include <cstdint>
#include <cstring>
#include <vector>

extern "C" {

// ============================================================================
// Common Hardware / Telemetry / FFX SDK / Queries (Java 21 & Java 25 unified)
// ============================================================================

JNIEXPORT jint JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeBoostRenderThread(JNIEnv*, jclass) {
    return static_cast<jint>(rdna4_boost_render_thread());
}

JNIEXPORT jint JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeBindRenderGpu(
    JNIEnv*, jclass, jlong instance, jlong physical, jint graphicsFamily
) {
    return static_cast<jint>(rdna4_bind_render_gpu(
        static_cast<uint64_t>(instance),
        static_cast<uint64_t>(physical),
        static_cast<uint32_t>(graphicsFamily)
    ));
}

JNIEXPORT jobjectArray JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeProbeGpu(
    JNIEnv* env, jclass, jlongArray outNums
) {
    Rdna4GpuInfo info{};
    if (rdna4_probe_amd_gpu(&info) != 0) return nullptr;
    if (outNums && env->GetArrayLength(outNums) >= 18) {
        jlong nums[18] = {
            info.foundAmdDiscrete, info.vendorId, info.deviceId, info.apiVersion, info.driverVersion,
            info.shaderEngineCount, info.computeUnitCount, info.simdsPerComputeUnit, info.wavefrontSize, info.vgprsPerSimd,
            info.hasAntiLag2, info.hasCooperativeMatrix, info.hasFloat16, info.hasExternalMemoryWin32, info.hasMemoryBudget,
            static_cast<jlong>(info.vramTotalMiB), static_cast<jlong>(info.vramUsedMiB), static_cast<jlong>(info.vramBudgetMiB)
        };
        env->SetLongArrayRegion(outNums, 0, 18, nums);
    }
    jclass strCls = env->FindClass("java/lang/String");
    jobjectArray arr = env->NewObjectArray(3, strCls, nullptr);
    env->SetObjectArrayElement(arr, 0, env->NewStringUTF(info.deviceName));
    env->SetObjectArrayElement(arr, 1, env->NewStringUTF(info.driverInfo));
    env->SetObjectArrayElement(arr, 2, env->NewStringUTF(info.fsr4ProviderVersion));
    return arr;
}

JNIEXPORT jboolean JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeQueryVramMiB(
    JNIEnv* env, jclass, jlongArray outPair
) {
    uint64_t used = 0, budget = 0;
    if (rdna4_query_vram_mib(&used, &budget) != 0) return JNI_FALSE;
    if (outPair && env->GetArrayLength(outPair) >= 2) {
        jlong pair[2] = { static_cast<jlong>(used), static_cast<jlong>(budget) };
        env->SetLongArrayRegion(outPair, 0, 2, pair);
    }
    return JNI_TRUE;
}

JNIEXPORT jboolean JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeQueryGpuTelemetry(
    JNIEnv* env, jclass, jintArray outQuad
) {
    int32_t pwr = -1, use = -1, temp = -1, clk = -1;
    if (rdna4_query_gpu_telemetry(&pwr, &use, &temp, &clk) != 0) return JNI_FALSE;
    if (outQuad && env->GetArrayLength(outQuad) >= 4) {
        jint q[4] = { pwr, use, temp, clk };
        env->SetIntArrayRegion(outQuad, 0, 4, q);
    }
    return JNI_TRUE;
}

JNIEXPORT jint JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeLoadFsr4Sdk(
    JNIEnv* env, jclass, jstring nativeDir
) {
    const char* dir = nativeDir ? env->GetStringUTFChars(nativeDir, nullptr) : nullptr;
    int32_t rc = rdna4_fsr4_load_sdk(dir);
    if (dir) env->ReleaseStringUTFChars(nativeDir, dir);
    return static_cast<jint>(rc);
}

JNIEXPORT jint JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeSetMvSpirv(
    JNIEnv* env, jclass, jbyteArray spirv
) {
    if (!spirv) return -1;
    jsize len = env->GetArrayLength(spirv);
    jbyte* ptr = env->GetByteArrayElements(spirv, nullptr);
    int32_t rc = rdna4_fsr4_set_mv_spirv(ptr, static_cast<uint32_t>(len));
    env->ReleaseByteArrayElements(spirv, ptr, JNI_ABORT);
    return static_cast<jint>(rc);
}

JNIEXPORT jint JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeAntiLagUpdate(
    JNIEnv*, jclass, jboolean enabled, jboolean isPresent, jlong frameIdx, jint maxFps
) {
    return static_cast<jint>(rdna4_antilag_update(
        enabled ? 1u : 0u, isPresent ? 1u : 0u,
        static_cast<uint64_t>(frameIdx),
        static_cast<uint32_t>(maxFps > 0 ? maxFps : 0)
    ));
}

JNIEXPORT jintArray JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeGetRenderRes(
    JNIEnv* env, jclass, jint displayW, jint displayH, jint qualityMode
) {
    uint32_t rw = static_cast<uint32_t>(displayW), rh = static_cast<uint32_t>(displayH);
    rdna4_fsr4_get_render_resolution(static_cast<uint32_t>(displayW), static_cast<uint32_t>(displayH),
                                     static_cast<uint32_t>(qualityMode), &rw, &rh);
    jintArray arr = env->NewIntArray(2);
    jint vals[2] = { static_cast<jint>(rw), static_cast<jint>(rh) };
    env->SetIntArrayRegion(arr, 0, 2, vals);
    return arr;
}

JNIEXPORT jfloatArray JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeGetJitterOffset(
    JNIEnv* env, jclass, jint frameIdx, jint renderW, jint displayW
) {
    float jx = 0.0f, jy = 0.0f;
    int32_t phase = 8;
    rdna4_fsr4_get_jitter_offset(frameIdx, static_cast<uint32_t>(renderW), static_cast<uint32_t>(displayW), &jx, &jy, &phase);
    jfloatArray arr = env->NewFloatArray(3);
    jfloat vals[3] = { jx, jy, static_cast<float>(phase) };
    env->SetFloatArrayRegion(arr, 0, 3, vals);
    return arr;
}

JNIEXPORT jint JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeSetProviderVersion(
    JNIEnv* env, jclass, jstring version
) {
    const char* str = version ? env->GetStringUTFChars(version, nullptr) : nullptr;
    int32_t rc = rdna4_fsr4_set_provider_version(str);
    if (str) env->ReleaseStringUTFChars(version, str);
    return static_cast<jint>(rc);
}

JNIEXPORT jstring JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeGetActiveProvider(
    JNIEnv* env, jclass
) {
    char buf[256] = {};
    rdna4_fsr4_get_active_provider(buf, sizeof(buf));
    return env->NewStringUTF(buf);
}

JNIEXPORT jfloat JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeGetLastGpuMs(JNIEnv*, jclass) {
    return rdna4_fsr4_get_last_gpu_ms();
}

JNIEXPORT void JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeDestroyFsrContext(JNIEnv*, jclass) {
    rdna4_fsr4_destroy_context();
}

JNIEXPORT jlong JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeFgGetPresentCount(JNIEnv*, jclass) {
    return static_cast<jlong>(rdna4_fg_get_present_count());
}

JNIEXPORT jboolean JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeFgIsSwapchainActive(JNIEnv*, jclass) {
    return rdna4_fg_is_swapchain_active() != 0 ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jint JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeFgGetStatus(
    JNIEnv* env, jclass, jobjectArray outVer, jintArray outLastRc
) {
    char buf[256] = {};
    int32_t lastRc = 0;
    int32_t st = rdna4_fg_get_status(buf, sizeof(buf), &lastRc);
    if (outVer && env->GetArrayLength(outVer) >= 1) env->SetObjectArrayElement(outVer, 0, env->NewStringUTF(buf));
    if (outLastRc && env->GetArrayLength(outLastRc) >= 1) env->SetIntArrayRegion(outLastRc, 0, 1, &lastRc);
    return static_cast<jint>(st);
}

JNIEXPORT void JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeShutdown(JNIEnv*, jclass) {
    rdna4_shutdown();
}

// ============================================================================
// Vulkan Direct Backend JNI (MC 26.2 - 26.4 RenderPearl VulkanBackend)
// ============================================================================

JNIEXPORT jint JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeAttachAntiLag2(
    JNIEnv*, jclass, jlong vkDeviceHandle
) {
    return static_cast<jint>(rdna4_antilag_attach(static_cast<uint64_t>(vkDeviceHandle)));
}

JNIEXPORT void JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeDetachAntiLag2(JNIEnv*, jclass) {
    rdna4_antilag_detach();
}

JNIEXPORT jint JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeAttachFsr4Device(
    JNIEnv* env, jclass, jlong vkPhysDev, jlong vkDevice, jobjectArray outVer
) {
    char verBuf[256] = {};
    int32_t rc = rdna4_fsr4_attach_device(static_cast<uint64_t>(vkPhysDev), static_cast<uint64_t>(vkDevice),
                                          verBuf, sizeof(verBuf));
    if (outVer && env->GetArrayLength(outVer) >= 1) {
        env->SetObjectArrayElement(outVer, 0, env->NewStringUTF(verBuf));
    }
    return static_cast<jint>(rc);
}

JNIEXPORT jstring JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeInitStandaloneProbe(
    JNIEnv* env, jclass
) {
    char verBuf[256] = {};
    rdna4_fsr4_init_standalone_probe(verBuf, sizeof(verBuf));
    return env->NewStringUTF(verBuf);
}

JNIEXPORT jint JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeExecuteFsr4Vk(
    JNIEnv* env, jclass,
    jlong cmdBuf, jlong worldColorImg, jlong worldDepthImg, jlong dstMainImg, jlong noHandDepthImg,
    jint renderW, jint renderH, jint upscaleW, jint upscaleH,
    jfloat jitterX, jfloat jitterY, jfloat prevJitNdcX, jfloat prevJitNdcY, jfloat curJitNdcX, jfloat curJitNdcY,
    jfloat sharpness, jfloat deltaMs, jfloat camNear, jfloat camFar, jfloat camFovRad,
    jboolean enableSharpen, jboolean resetHistory, jint depthMode,
    jboolean runUpscaler, jboolean enableFg,
    jfloatArray reprojMat16, jfloatArray camPos3, jfloatArray camUp3, jfloatArray camRight3, jfloatArray camFwd3
) {
    Rdna4Fsr4ExecuteParams p{};
    p.vkCommandBuffer   = static_cast<uint64_t>(cmdBuf);
    p.worldColorImage   = static_cast<uint64_t>(worldColorImg);
    p.worldDepthImage   = static_cast<uint64_t>(worldDepthImg);
    p.dstMainColorImage = static_cast<uint64_t>(dstMainImg);
    p.noHandDepthImage  = static_cast<uint64_t>(noHandDepthImg);
    p.renderWidth       = static_cast<uint32_t>(renderW);
    p.renderHeight      = static_cast<uint32_t>(renderH);
    p.upscaleWidth      = static_cast<uint32_t>(upscaleW);
    p.upscaleHeight     = static_cast<uint32_t>(upscaleH);
    p.jitterX           = jitterX;
    p.jitterY           = jitterY;
    p.prevJitterNdcX    = prevJitNdcX;
    p.prevJitterNdcY    = prevJitNdcY;
    p.curJitterNdcX     = curJitNdcX;
    p.curJitterNdcY     = curJitNdcY;
    p.sharpness         = sharpness;
    p.frameTimeDeltaMs  = deltaMs;
    p.cameraNear        = camNear;
    p.cameraFar         = camFar;
    p.cameraFovVerticalRad = camFovRad;
    p.enableSharpening  = enableSharpen ? 1u : 0u;
    p.resetHistory      = resetHistory ? 1u : 0u;
    p.depthMode         = static_cast<uint32_t>(depthMode);
    p.runUpscaler       = runUpscaler ? 1u : 0u;
    p.enableFrameGen    = enableFg ? 1u : 0u;

    if (reprojMat16 && env->GetArrayLength(reprojMat16) >= 16) env->GetFloatArrayRegion(reprojMat16, 0, 16, p.reprojectMatrix);
    if (camPos3 && env->GetArrayLength(camPos3) >= 3)          env->GetFloatArrayRegion(camPos3, 0, 3, p.cameraPos);
    if (camUp3 && env->GetArrayLength(camUp3) >= 3)            env->GetFloatArrayRegion(camUp3, 0, 3, p.cameraUp);
    if (camRight3 && env->GetArrayLength(camRight3) >= 3)      env->GetFloatArrayRegion(camRight3, 0, 3, p.cameraRight);
    if (camFwd3 && env->GetArrayLength(camFwd3) >= 3)          env->GetFloatArrayRegion(camFwd3, 0, 3, p.cameraForward);

    return static_cast<jint>(rdna4_fsr4_execute_vk(&p));
}

JNIEXPORT void JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeFgCancelPreparedFrame(JNIEnv*, jclass) {
    rdna4_fg_cancel_prepared_frame();
}

JNIEXPORT void JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeSuspendIdleVk(JNIEnv*, jclass) {
    rdna4_suspend_idle();
}

JNIEXPORT void JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeFgSetQueues(
    JNIEnv*, jclass,
    jlong gfxQ, jint gfxFam, jlong compQ, jint compFam, jlong xferQ, jint xferFam
) {
    rdna4_fg_set_queues(static_cast<uint64_t>(gfxQ), static_cast<uint32_t>(gfxFam),
                        static_cast<uint64_t>(compQ), static_cast<uint32_t>(compFam),
                        static_cast<uint64_t>(xferQ), static_cast<uint32_t>(xferFam));
}

JNIEXPORT void JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeFgSetPresentQueue(
    JNIEnv*, jclass, jlong presentQ, jint presentFam
) {
    rdna4_fg_set_present_queue(static_cast<uint64_t>(presentQ), static_cast<uint32_t>(presentFam));
}

JNIEXPORT void JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeFgSetAsyncComputeQueue(
    JNIEnv*, jclass, jlong asyncComputeQ, jint asyncComputeFam
) {
    rdna4_fg_set_async_compute_queue(static_cast<uint64_t>(asyncComputeQ), static_cast<uint32_t>(asyncComputeFam));
}

JNIEXPORT jint JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeVkQueueSubmit2(
    JNIEnv*, jclass, jlong vkQueueHandle, jint submitCount, jlong pSubmitsAddr, jlong fenceHandle
) {
    return static_cast<jint>(rdna4_vk_queue_submit2(
        static_cast<uint64_t>(vkQueueHandle),
        static_cast<uint32_t>(submitCount),
        reinterpret_cast<const void*>(static_cast<uintptr_t>(pSubmitsAddr)),
        static_cast<uint64_t>(fenceHandle)
    ));
}

JNIEXPORT jint JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeVkQueueWaitIdle(
    JNIEnv*, jclass, jlong vkQueueHandle
) {
    return static_cast<jint>(rdna4_vk_queue_wait_idle(static_cast<uint64_t>(vkQueueHandle)));
}

JNIEXPORT jint JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeFgCreateSwapchain(
    JNIEnv* env, jclass, jlong vkDeviceHandle, jlong pCreateInfoAddr, jlongArray outSwapchain
) {
    uint64_t sc = 0;
    int32_t rc = rdna4_fg_create_swapchain(
        static_cast<uint64_t>(vkDeviceHandle),
        reinterpret_cast<const void*>(static_cast<uintptr_t>(pCreateInfoAddr)),
        &sc
    );
    if (outSwapchain && env->GetArrayLength(outSwapchain) >= 1) {
        jlong val = static_cast<jlong>(sc);
        env->SetLongArrayRegion(outSwapchain, 0, 1, &val);
    }
    return static_cast<jint>(rc);
}

JNIEXPORT void JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeFgDestroySwapchain(
    JNIEnv*, jclass, jlong vkDeviceHandle, jlong swapchainHandle
) {
    rdna4_fg_destroy_swapchain(static_cast<uint64_t>(vkDeviceHandle), static_cast<uint64_t>(swapchainHandle));
}

JNIEXPORT jint JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeFgGetSwapchainImages(
    JNIEnv*, jclass, jlong vkDeviceHandle, jlong swapchainHandle, jlong pImageCountAddr, jlong pImagesAddr
) {
    return static_cast<jint>(rdna4_fg_get_swapchain_images(
        static_cast<uint64_t>(vkDeviceHandle),
        static_cast<uint64_t>(swapchainHandle),
        reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(pImageCountAddr)),
        reinterpret_cast<uint64_t*>(static_cast<uintptr_t>(pImagesAddr))
    ));
}

JNIEXPORT jint JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeFgAcquireNextImage(
    JNIEnv*, jclass, jlong vkDeviceHandle, jlong swapchainHandle,
    jlong timeout, jlong semaphore, jlong fence, jlong pImageIndexAddr
) {
    return static_cast<jint>(rdna4_fg_acquire_next_image(
        static_cast<uint64_t>(vkDeviceHandle),
        static_cast<uint64_t>(swapchainHandle),
        static_cast<uint64_t>(timeout),
        static_cast<uint64_t>(semaphore),
        static_cast<uint64_t>(fence),
        reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(pImageIndexAddr))
    ));
}

JNIEXPORT jint JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeFgQueuePresent(
    JNIEnv*, jclass, jlong vkQueueHandle, jlong pPresentInfoAddr
) {
    return static_cast<jint>(rdna4_fg_queue_present(
        static_cast<uint64_t>(vkQueueHandle),
        reinterpret_cast<const void*>(static_cast<uintptr_t>(pPresentInfoAddr))
    ));
}

// ============================================================================
// OpenGL <-> Vulkan Interop Backend JNI (1.21 - 26.1.2 & 26.2 - 26.4 OpenGL)
// ============================================================================

JNIEXPORT jint JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeGlVkInit(
    JNIEnv* env, jclass, jstring nativeDir, jlong mcHwnd, jobjectArray outVersions
) {
    const char* dir = nativeDir ? env->GetStringUTFChars(nativeDir, nullptr) : nullptr;
    char fsrBuf[256] = {};
    char fgBuf[256] = {};
    int32_t rc = rdna4_glvk_init(dir, static_cast<uint64_t>(mcHwnd), fsrBuf, sizeof(fsrBuf), fgBuf, sizeof(fgBuf));
    if (dir) env->ReleaseStringUTFChars(nativeDir, dir);
    if (outVersions && env->GetArrayLength(outVersions) >= 2) {
        env->SetObjectArrayElement(outVersions, 0, env->NewStringUTF(fsrBuf));
        env->SetObjectArrayElement(outVersions, 1, env->NewStringUTF(fgBuf));
    }
    return static_cast<jint>(rc);
}

JNIEXPORT jboolean JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeIsGlVkReady(JNIEnv*, jclass) {
    return rdna4_glvk_is_ready() != 0 ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeIsAntiLag2Ready(JNIEnv*, jclass) {
    return rdna4_glvk_is_antilag2_ready() != 0 ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jint JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeExecuteWorld(
    JNIEnv* env, jclass,
    jint glWorldColor, jint glWorldDepth, jint glNoHandDepth, jint glDstMainColor,
    jint renderW, jint renderH, jint upscaleW, jint upscaleH,
    jfloat jitterX, jfloat jitterY, jfloat prevJitNdcX, jfloat prevJitNdcY, jfloat curJitNdcX, jfloat curJitNdcY,
    jfloat sharpness, jfloat deltaMs, jfloat camNear, jfloat camFar, jfloat camFovRad,
    jboolean enableSharpen, jboolean resetHistory, jboolean runUpscaler, jboolean enableFg, jint depthMode,
    jfloatArray reprojMat16, jfloatArray camPos3, jfloatArray camUp3, jfloatArray camRight3, jfloatArray camFwd3
) {
    Rdna4GlVkWorldParams p{};
    p.glWorldColorTex   = static_cast<uint32_t>(glWorldColor);
    p.glWorldDepthTex   = static_cast<uint32_t>(glWorldDepth);
    p.glNoHandDepthTex  = static_cast<uint32_t>(glNoHandDepth);
    p.glDstMainColorTex = static_cast<uint32_t>(glDstMainColor);
    p.renderWidth       = static_cast<uint32_t>(renderW);
    p.renderHeight      = static_cast<uint32_t>(renderH);
    p.upscaleWidth      = static_cast<uint32_t>(upscaleW);
    p.upscaleHeight     = static_cast<uint32_t>(upscaleH);
    p.jitterX           = jitterX;
    p.jitterY           = jitterY;
    p.prevJitterNdcX    = prevJitNdcX;
    p.prevJitterNdcY    = prevJitNdcY;
    p.curJitterNdcX     = curJitNdcX;
    p.curJitterNdcY     = curJitNdcY;
    p.sharpness         = sharpness;
    p.frameTimeDeltaMs  = deltaMs;
    p.cameraNear        = camNear;
    p.cameraFar         = camFar;
    p.cameraFovVerticalRad = camFovRad;
    p.enableSharpening  = enableSharpen ? 1u : 0u;
    p.resetHistory      = resetHistory ? 1u : 0u;
    p.runUpscaler       = runUpscaler ? 1u : 0u;
    p.enableFrameGen    = enableFg ? 1u : 0u;
    p.depthMode         = static_cast<uint32_t>(depthMode);

    if (reprojMat16 && env->GetArrayLength(reprojMat16) >= 16) env->GetFloatArrayRegion(reprojMat16, 0, 16, p.reprojectMatrix);
    if (camPos3 && env->GetArrayLength(camPos3) >= 3)          env->GetFloatArrayRegion(camPos3, 0, 3, p.cameraPos);
    if (camUp3 && env->GetArrayLength(camUp3) >= 3)            env->GetFloatArrayRegion(camUp3, 0, 3, p.cameraUp);
    if (camRight3 && env->GetArrayLength(camRight3) >= 3)      env->GetFloatArrayRegion(camRight3, 0, 3, p.cameraRight);
    if (camFwd3 && env->GetArrayLength(camFwd3) >= 3)          env->GetFloatArrayRegion(camFwd3, 0, 3, p.cameraForward);

    return static_cast<jint>(rdna4_glvk_execute_world(&p));
}

JNIEXPORT jint JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativePresent(
    JNIEnv*, jclass, jint glFinalColorTex, jint width, jint height, jboolean wantPresenter, jboolean vsync
) {
    return static_cast<jint>(rdna4_glvk_present(
        static_cast<uint32_t>(glFinalColorTex),
        static_cast<uint32_t>(width), static_cast<uint32_t>(height),
        wantPresenter ? 1u : 0u, vsync ? 1u : 0u
    ));
}

JNIEXPORT void JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeSetPresenterVisible(
    JNIEnv*, jclass, jboolean visible
) {
    rdna4_glvk_set_presenter_visible(visible ? 1u : 0u);
}

JNIEXPORT void JNICALL Java_com_rdna4boost_nativebridge_NativeAmdBridge_nativeSuspendIdle(JNIEnv*, jclass) {
    rdna4_glvk_suspend_idle();
}

} // extern "C"
