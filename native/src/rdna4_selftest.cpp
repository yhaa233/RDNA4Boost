#include "rdna4_api.h"
#include <cstdio>

int main(int argc, char** argv) {
    const char* ffxDir = (argc > 1) ? argv[1] : "e:\\work\\fps\\native\\third_party\\ffx\\bin";

    std::printf("=== RDNA4Boost Native Hardware & FSR 4 Self-Test ===\n");
    Rdna4GpuInfo info{};
    int32_t rc = rdna4_probe_amd_gpu(&info);
    std::printf("rdna4_probe_amd_gpu -> rc=%d\n", rc);
    if (rc == 0) {
        std::printf("  GPU         : %s (vendor=0x%04X device=0x%04X discreteAMD=%u)\n",
                    info.deviceName, info.vendorId, info.deviceId, info.foundAmdDiscrete);
        std::printf("  Driver      : %s\n", info.driverInfo);
        std::printf("  RDNA Cores  : %u CUs | %u SEs | %u SIMDs/CU | Wave%u | %u VGPRs/SIMD\n",
                    info.computeUnitCount, info.shaderEngineCount, info.simdsPerComputeUnit,
                    info.wavefrontSize, info.vgprsPerSimd);
        std::printf("  VRAM        : %llu MiB total | %llu MiB used | %llu MiB budget\n",
                    (unsigned long long)info.vramTotalMiB,
                    (unsigned long long)info.vramUsedMiB,
                    (unsigned long long)info.vramBudgetMiB);
        std::printf("  Extensions  : AntiLag2=%u CoopMatrix=%u FP16=%u ExtMemWin32=%u MemBudget=%u\n",
                    info.hasAntiLag2, info.hasCooperativeMatrix, info.hasFloat16,
                    info.hasExternalMemoryWin32, info.hasMemoryBudget);
    }
    int32_t pwrW = -1, gpuUse = -1, edgeC = -1, gfxClk = -1;
    int32_t trc = rdna4_query_gpu_telemetry(&pwrW, &gpuUse, &edgeC, &gfxClk);
    std::printf("rdna4_query_gpu_telemetry -> rc=%d | BoardPower=%d W | GPU=%d%% | Temp=%d C | Clock=%d MHz\n",
                trc, pwrW, gpuUse, edgeC, gfxClk);

    int32_t boostRc = rdna4_boost_render_thread();
    std::printf("rdna4_boost_render_thread -> flags=0x%X\n", boostRc);

    int32_t sdkRc = rdna4_fsr4_load_sdk(ffxDir);
    std::printf("rdna4_fsr4_load_sdk(%s) -> rc=%d\n", ffxDir, sdkRc);
    if (sdkRc == 0) {
        char verBuf[256] = {};
        int32_t probeRc = rdna4_fsr4_init_standalone_probe(verBuf, sizeof(verBuf));
        std::printf("rdna4_fsr4_init_standalone_probe -> rc=%d, upscaler_providers=[%s]\n", probeRc, verBuf);

        char fgVerBuf[256] = {};
        int32_t fgLastRc = 0;
        int32_t fgState = rdna4_fg_get_status(fgVerBuf, sizeof(fgVerBuf), &fgLastRc);
        std::printf("  FrameGen providers=[%s], state=%d\n", fgVerBuf, fgState);

        uint32_t rw = 0, rh = 0;
        rdna4_fsr4_get_render_resolution(2560, 1440, 1 /* QUALITY */, &rw, &rh);
        float jx = 0.0f, jy = 0.0f;
        int32_t phaseCount = 0;
        rdna4_fsr4_get_jitter_offset(0, rw, 2560, &jx, &jy, &phaseCount);
        std::printf("  FSR4 Quality 2560x1440 -> render=%ux%u, jitter0=(%.4f, %.4f), phases=%d\n",
                    rw, rh, jx, jy, phaseCount);

        const char* models[] = {"4.1.2", "3.1.6", "2.3.4"};
        for (const char* model : models) {
            int32_t setRc = rdna4_fsr4_set_provider_version(model);
            uint32_t flags = (1u << 5) | (1u << 8) | (1u << 3); // AUTO_EXPOSURE | NON_LINEAR_COLORSPACE | DEPTH_INVERTED
            int32_t ctxRc = rdna4_fsr4_create_context(rw, rh, 2560, 1440, flags);
            char activeBuf[128] = {};
            rdna4_fsr4_get_active_provider(activeBuf, sizeof(activeBuf));
            std::printf("  Model [%s] setRc=%d createCtxRc=%d -> active=[%s]\n", model, setRc, ctxRc, activeBuf);
        }
        rdna4_fsr4_destroy_context();
    }

    rdna4_shutdown();
    std::printf("=== Self-Test Finished ===\n");
    return 0;
}
