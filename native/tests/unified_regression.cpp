#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include "rdna4_core_api.h"
#include "rdna4_device.h"

#include <windows.h>
#include <GL/gl.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <thread>
#include <vector>

#define CHECK(expr) do { \
    if (!(expr)) { \
        std::fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, #expr); \
        std::exit(1); \
    } \
} while (0)

static constexpr GLenum R4_GL_RGBA8                 = 0x8058;
static constexpr GLenum R4_GL_DEPTH_COMPONENT32F    = 0x8CAC;
static constexpr GLenum R4_GL_DEPTH_COMPONENT       = 0x1902;
static constexpr GLenum R4_GL_TEXTURE0              = 0x84C0;
static constexpr GLenum R4_GL_SAMPLER_BINDING       = 0x8919;
static constexpr GLenum R4_GL_IMAGE_BINDING_NAME    = 0x8F3A;
static constexpr GLenum R4_GL_R32F                  = 0x822E;
static constexpr GLenum R4_GL_WRITE_ONLY            = 0x88B9;

using PfnGenSamplers     = void (APIENTRY*)(GLsizei, GLuint*);
using PfnDeleteSamplers  = void (APIENTRY*)(GLsizei, const GLuint*);
using PfnBindSampler     = void (APIENTRY*)(GLuint, GLuint);
using PfnActiveTexture   = void (APIENTRY*)(GLenum);
using PfnBindImageTex    = void (APIENTRY*)(GLuint, GLuint, GLint, GLboolean, GLint, GLenum, GLenum);
using PfnGetIntegeri_v   = void (APIENTRY*)(GLenum, GLuint, GLint*);

static LRESULT CALLBACK testWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void createColorTex(GLuint& tex, int w, int h, uint8_t r, uint8_t g, uint8_t b) {
    std::vector<uint8_t> data(static_cast<size_t>(w) * h * 4);
    for (int i = 0; i < w * h; ++i) {
        data[i * 4 + 0] = r;
        data[i * 4 + 1] = g;
        data[i * 4 + 2] = b;
        data[i * 4 + 3] = 255;
    }
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, R4_GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data.data());
}

static void createDepthTex(GLuint& tex, int w, int h, float val) {
    std::vector<float> data(static_cast<size_t>(w) * h, val);
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, R4_GL_DEPTH_COMPONENT32F, w, h, 0, R4_GL_DEPTH_COMPONENT, GL_FLOAT, data.data());
}

static void testConcurrentQueries() {
    std::atomic<int> failures{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&, t]() {
            for (int i = 0; i < 64; ++i) {
                uint32_t rw = 0, rh = 0;
                if (rdna4_fsr4_get_render_resolution(2560, 1440, static_cast<uint32_t>((i + t) % 5), &rw, &rh) != 0 || rw < 64 || rh < 64) {
                    failures.fetch_add(1);
                }
                float jx = 0.0f, jy = 0.0f;
                int32_t phases = 0;
                if (rdna4_fsr4_get_jitter_offset(i + t * 17, 1706, 2560, &jx, &jy, &phases) != 0 || phases < 8 || std::fabs(jx) > 0.51f || std::fabs(jy) > 0.51f) {
                    failures.fetch_add(1);
                }
                uint64_t used = 0, bud = 0;
                rdna4_query_vram_mib(&used, &bud);
            }
        });
    }
    for (auto& th : threads) th.join();
    CHECK(failures.load() == 0);
    std::puts("[PASS] Multi-threaded concurrent resolution, jitter & VRAM queries");
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::setvbuf(stderr, nullptr, _IONBF, 0);
    if (argc < 3) {
        std::fprintf(stderr, "Usage: unified_regression <ffx_runtime_dir> <mv_compute.spv>\n");
        return 2;
    }
    const char* ffxDir = argv[1];
    const char* spvPath = argv[2];

    // 1. ABI & helper unit tests
    {
        rdna4::Adapter adapter;
        adapter.id.deviceLUIDValid = VK_TRUE;
        uint8_t other[VK_LUID_SIZE]{1};
        CHECK(!adapter.matches(other, adapter.id.deviceUUID));
        CHECK(adapter.matches(adapter.id.deviceLUID, nullptr));

        uint32_t rw = 0, rh = 0;
        CHECK(rdna4_fsr4_get_render_resolution(2560, 1440, 100, &rw, &rh) == 0);
        CHECK(rw == 2048 && rh == 1152);
        std::puts("[PASS] ABI layout assertions & Ultra Quality (1.25x) math");
    }

    // 2. Hardware probe & standalone VK probe
    Rdna4GpuInfo info{};
    CHECK(rdna4_probe_amd_gpu(&info) == 0);
    std::printf("[INFO] Probed GPU: %s (CU=%u, VRAM=%llu MiB, AntiLag2=%u, ExtMem=%u)\n",
                info.deviceName, info.computeUnitCount,
                static_cast<unsigned long long>(info.vramTotalMiB),
                info.hasAntiLag2, info.hasExternalMemoryWin32);
    CHECK(rdna4_fsr4_load_sdk(ffxDir) == 0);
    char probeVer[256] = {};
    CHECK(rdna4_fsr4_init_standalone_probe(probeVer, sizeof(probeVer)) == 0);
    std::printf("[PASS] Standalone VK Direct probe: FSR=[%s]\n", probeVer);

    testConcurrentQueries();

    // Load unified parameterized MV SPIR-V
    std::ifstream in(spvPath, std::ios::binary | std::ios::ate);
    CHECK(in.is_open());
    std::streamsize spvSize = in.tellg();
    CHECK(spvSize > 0 && (spvSize % 4) == 0);
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> spvBytes(static_cast<size_t>(spvSize));
    CHECK(static_cast<bool>(in.read(reinterpret_cast<char*>(spvBytes.data()), spvSize)));
    CHECK(rdna4_fsr4_set_mv_spirv(spvBytes.data(), static_cast<uint32_t>(spvBytes.size())) == 0);
    std::printf("[PASS] Uploaded unified mv_compute.spv (%zu bytes)\n", spvBytes.size());

    // 3. Real Win32 OpenGL 4.6 context + GL<->Vulkan Interop across all 3 depthModes + GL State Hygiene
    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = testWndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = L"Rdna4UnifiedTestWin";
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(0, L"Rdna4UnifiedTestWin", L"RDNA4 Unified Test",
                                WS_OVERLAPPEDWINDOW, 50, 50, 1280, 720, nullptr, nullptr, hInst, nullptr);
    CHECK(hwnd != nullptr);
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);

    HDC hdc = GetDC(hwnd);
    PIXELFORMATDESCRIPTOR pfd{};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    int pf = ChoosePixelFormat(hdc, &pfd);
    CHECK(pf != 0);
    CHECK(SetPixelFormat(hdc, pf, &pfd) == TRUE);
    HGLRC hglrc = wglCreateContext(hdc);
    CHECK(hglrc != nullptr);
    CHECK(wglMakeCurrent(hdc, hglrc) == TRUE);

    char fsrVer[256] = {}, fgVer[256] = {};
    int32_t initRc = rdna4_glvk_init(ffxDir, reinterpret_cast<uintptr_t>(hwnd), fsrVer, sizeof(fsrVer), fgVer, sizeof(fgVer));
    std::printf("[INFO] rdna4_glvk_init rc=%d | ready=%d | FSR=[%s] | FG=[%s]\n",
                initRc, rdna4_glvk_is_ready(), fsrVer, fgVer);
    CHECK(initRc == 0 && rdna4_glvk_is_ready() == 1);

    const int rw = 854, rh = 480, dw = 1280, dh = 720;
    GLuint worldColor = 0, worldDepth = 0, noHandDepth = 0, dstColor = 0, dummyImgTex = 0;
    createColorTex(worldColor, rw, rh, 128, 128, 96);
    createDepthTex(worldDepth, rw, rh, 0.5f);
    createDepthTex(noHandDepth, rw, rh, 0.5f);
    createColorTex(dstColor, dw, dh, 0, 0, 0);
    createDepthTex(dummyImgTex, 16, 16, 0.25f);

    auto pGenSamplers    = reinterpret_cast<PfnGenSamplers>(wglGetProcAddress("glGenSamplers"));
    auto pDeleteSamplers = reinterpret_cast<PfnDeleteSamplers>(wglGetProcAddress("glDeleteSamplers"));
    auto pBindSampler    = reinterpret_cast<PfnBindSampler>(wglGetProcAddress("glBindSampler"));
    auto pActiveTexture  = reinterpret_cast<PfnActiveTexture>(wglGetProcAddress("glActiveTexture"));
    auto pBindImageTex   = reinterpret_cast<PfnBindImageTex>(wglGetProcAddress("glBindImageTexture"));
    auto pGetIntegeri_v  = reinterpret_cast<PfnGetIntegeri_v>(wglGetProcAddress("glGetIntegeri_v"));

    GLuint testSampler = 0;
    if (pGenSamplers && pBindSampler && pActiveTexture) {
        pGenSamplers(1, &testSampler);
        pActiveTexture(R4_GL_TEXTURE0);
        pBindSampler(0, testSampler);
    }
    if (pBindImageTex) {
        pBindImageTex(0, dummyImgTex, 0, GL_FALSE, 0, R4_GL_WRITE_ONLY, R4_GL_R32F);
    }
    glColorMask(GL_TRUE, GL_FALSE, GL_TRUE, GL_FALSE);
    while (glGetError() != GL_NO_ERROR) {}

    // Exercise ALL 3 depthModes: 0=GL[-1,1], 1=Std[0,1], 2=Reversed-Z[1,0]
    for (uint32_t dm : { RDNA4_DEPTH_GL_NEG1_TO_1, RDNA4_DEPTH_ZERO_TO_ONE, RDNA4_DEPTH_REVERSED_Z }) {
        Rdna4GlVkWorldParams p{};
        p.glWorldColorTex = worldColor;
        p.glWorldDepthTex = worldDepth;
        p.glNoHandDepthTex = noHandDepth;
        p.glDstMainColorTex = dstColor;
        p.renderWidth = rw;
        p.renderHeight = rh;
        p.upscaleWidth = dw;
        p.upscaleHeight = dh;
        p.sharpness = 0.5f;
        p.frameTimeDeltaMs = 16.6f;
        p.cameraNear = 0.05f;
        p.cameraFar = 512.0f;
        p.cameraFovVerticalRad = 1.2217f;
        p.enableSharpening = 1;
        p.resetHistory = 1;
        p.runUpscaler = 1;
        p.enableFrameGen = 1;
        p.depthMode = dm;
        p.reprojectMatrix[0] = p.reprojectMatrix[5] = p.reprojectMatrix[10] = p.reprojectMatrix[15] = 1.0f;
        p.cameraUp[1] = 1.0f; p.cameraRight[0] = 1.0f; p.cameraForward[2] = -1.0f;

        CHECK(rdna4_glvk_present(dstColor, dw, dh, 1, 0) == 1);
        for (int f = 0; f < 4; ++f) {
            p.resetHistory = (f == 0) ? 1u : 0u;
            int32_t wrc = rdna4_glvk_execute_world(&p);
            int32_t prc = rdna4_glvk_present(dstColor, dw, dh, 1, 0);
            CHECK(wrc == 0 && prc == 1);
            CHECK(glGetError() == GL_NO_ERROR);
        }

        GLboolean cm[4] = {};
        glGetBooleanv(GL_COLOR_WRITEMASK, cm);
        CHECK(cm[0] == GL_TRUE && cm[1] == GL_FALSE && cm[2] == GL_TRUE && cm[3] == GL_FALSE);
        if (pBindSampler && pActiveTexture) {
            GLint curSampler = 0;
            pActiveTexture(R4_GL_TEXTURE0);
            glGetIntegerv(R4_GL_SAMPLER_BINDING, &curSampler);
            CHECK(static_cast<GLuint>(curSampler) == testSampler);
        }
        if (pGetIntegeri_v) {
            GLint curImg = 0;
            pGetIntegeri_v(R4_GL_IMAGE_BINDING_NAME, 0, &curImg);
            CHECK(static_cast<GLuint>(curImg) == dummyImgTex);
        }
        std::printf("[PASS] depthMode=%u: FSR4 + FG + GL State Hygiene (ColorMask/Sampler/ImageUnit) + glGetError==0\n", dm);
    }

    DWORD baseline = 0;
    for (int i = 1; i <= 6; ++i) {
        CHECK(rdna4_glvk_present(dstColor, dw, dh, 1, 0) == 1);
        rdna4_glvk_suspend_idle();
        CHECK(rdna4_fg_is_swapchain_active() == 0);
        DWORD handles = 0;
        CHECK(GetProcessHandleCount(GetCurrentProcess(), &handles) == TRUE);
        if (i == 3) baseline = handles;
        if (i == 6) CHECK(handles <= baseline + 16);
    }
    std::puts("[PASS] suspend_idle handle leak check (6 cycles)");

    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    if (pDeleteSamplers && testSampler) pDeleteSamplers(1, &testSampler);
    GLuint texs[] = { worldColor, worldDepth, noHandDepth, dstColor, dummyImgTex };
    glDeleteTextures(5, texs);

    rdna4_shutdown();
    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(hglrc);
    ReleaseDC(hwnd, hdc);
    DestroyWindow(hwnd);

    std::puts("=== ALL UNIFIED PHASE 1 NATIVE TESTS PASSED ===");
    return 0;
}
