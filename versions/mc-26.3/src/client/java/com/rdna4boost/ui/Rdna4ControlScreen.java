package com.rdna4boost.ui;

import com.rdna4boost.Rdna4BoostClient;
import com.rdna4boost.api.ActiveBackend;
import com.rdna4boost.api.BackendPreference;
import com.rdna4boost.backend.AmdBackendController;
import com.rdna4boost.backend.Fsr4DualPipeline;
import com.rdna4boost.config.Rdna4Config;
import com.rdna4boost.core.AmdBackendControllerCore;
import com.rdna4boost.nativebridge.NativeAmdBridge;
import com.rdna4boost.profiler.IrisPassProfiler;
import net.minecraft.client.Minecraft;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.components.Button;
import net.minecraft.client.gui.screens.Screen;
import net.minecraft.client.input.KeyEvent;
import net.minecraft.network.chat.Component;

import java.util.Locale;

/**
 * Interactive non-pausing F8 floating control panel for MC 26.3 (Dual Vulkan/OpenGL Backend).
 */
public final class Rdna4ControlScreen extends Screen {

    private static final int COL_BG     = 0xCC101216;
    private static final int COL_BORDER = 0xFF2B303A;
    private static final int COL_ACCENT = 0xFFED1C24;
    private static final int COL_TITLE  = 0xFFFF5A5F;
    private static final int COL_TEXT   = 0xFFEAECEF;
    private static final int COL_MUTED  = 0xFF9AA3AE;
    private static final int COL_GREEN  = 0xFF4ADE80;
    private static final int COL_YELLOW = 0xFFFACC15;

    private static final int PANEL_X = 8;
    private static final int PANEL_Y = 8;
    private int panelW = 336;
    private static final int PANEL_H = 290;

    private Button btnFgToggle;
    private Button btnHudToggle;
    private Button btnAutoShader;
    private Button btnModel412;
    private Button btnModel316;
    private Button btnModel234;

    private Button btnModeOff;
    private Button btnModeNativeAa;
    private Button btnModeUq;
    private Button btnModeQuality;
    private Button btnModeBalanced;
    private Button btnModePerf;
    private Button btnModeUltraPerf;

    private Button btnSharpMinus;
    private Button btnSharpDisplay;
    private Button btnSharpPlus;
    private Button btnAntiLag;
    private Button btnJitter;

    private Button btnApiAuto;
    private Button btnApiVulkan;
    private Button btnApiOpenGl;

    public Rdna4ControlScreen() {
        super(Component.literal("RDNA4 Boost Control Panel"));
    }

    @Override
    public boolean isPauseScreen() { return false; }

    @Override
    public void extractBackground(GuiGraphicsExtractor gui, int mouseX, int mouseY, float partialTick) {}

    @Override
    protected void init() {
        this.panelW = Math.min(344, Math.max(280, this.width - 16));
        int x = PANEL_X + 10;
        int w = this.panelW - 18;
        int gap = 4;
        int btnH = 18;

        int y = PANEL_Y + 64;
        int fgW = (int) (w * 0.65f);
        int hudW = w - fgW - gap;
        this.btnFgToggle = addRenderableWidget(Button.builder(Component.empty(), b -> {
            Rdna4Config cfg = Rdna4Config.get();
            cfg.frameGenEnabled = !cfg.frameGenEnabled;
            Rdna4Config.save();
            AmdBackendController.onFsr4ConfigChanged();
            refreshButtonLabels();
        }).bounds(x, y, fgW, btnH).build());

        this.btnHudToggle = addRenderableWidget(Button.builder(Component.empty(), b -> {
            Rdna4Config cfg = Rdna4Config.get();
            cfg.hudEnabled = !cfg.hudEnabled;
            Rdna4Config.save();
            refreshButtonLabels();
        }).bounds(x + fgW + gap, y, hudW, btnH).build());

        y += btnH + 4;
        this.btnAutoShader = addRenderableWidget(Button.builder(Component.empty(), b -> {
            Rdna4Config cfg = Rdna4Config.get();
            cfg.onlyWhenShadersActive = !cfg.onlyWhenShadersActive;
            Rdna4Config.save();
            AmdBackendController.onFsr4ConfigChanged();
            refreshButtonLabels();
        }).bounds(x, y, w, btnH).build());

        y += 32;
        int mW = (w - gap * 2) / 3;
        this.btnModel412 = addRenderableWidget(Button.builder(Component.empty(), b -> setFsrModel("4.1.2")).bounds(x, y, mW, btnH).build());
        this.btnModel316 = addRenderableWidget(Button.builder(Component.empty(), b -> setFsrModel("3.1.6")).bounds(x + mW + gap, y, mW, btnH).build());
        this.btnModel234 = addRenderableWidget(Button.builder(Component.empty(), b -> setFsrModel("2.3.4")).bounds(x + (mW + gap) * 2, y, w - (mW + gap) * 2, btnH).build());

        y += 32;
        int q4W = (w - gap * 3) / 4;
        this.btnModeOff = addRenderableWidget(Button.builder(Component.empty(), b -> setFsrMode(Rdna4Config.Fsr4QualityMode.OFF)).bounds(x, y, q4W, btnH).build());
        this.btnModeNativeAa = addRenderableWidget(Button.builder(Component.empty(), b -> setFsrMode(Rdna4Config.Fsr4QualityMode.NATIVE_AA)).bounds(x + q4W + gap, y, q4W, btnH).build());
        this.btnModeUq = addRenderableWidget(Button.builder(Component.empty(), b -> setFsrMode(Rdna4Config.Fsr4QualityMode.ULTRA_QUALITY)).bounds(x + (q4W + gap) * 2, y, q4W, btnH).build());
        this.btnModeQuality = addRenderableWidget(Button.builder(Component.empty(), b -> setFsrMode(Rdna4Config.Fsr4QualityMode.QUALITY)).bounds(x + (q4W + gap) * 3, y, w - (q4W + gap) * 3, btnH).build());

        y += btnH + 4;
        int q3W = (w - gap * 2) / 3;
        this.btnModeBalanced = addRenderableWidget(Button.builder(Component.empty(), b -> setFsrMode(Rdna4Config.Fsr4QualityMode.BALANCED)).bounds(x, y, q3W, btnH).build());
        this.btnModePerf = addRenderableWidget(Button.builder(Component.empty(), b -> setFsrMode(Rdna4Config.Fsr4QualityMode.PERFORMANCE)).bounds(x + q3W + gap, y, q3W, btnH).build());
        this.btnModeUltraPerf = addRenderableWidget(Button.builder(Component.empty(), b -> setFsrMode(Rdna4Config.Fsr4QualityMode.ULTRA_PERFORMANCE)).bounds(x + (q3W + gap) * 2, y, w - (q3W + gap) * 2, btnH).build());

        y += 32;
        int pmW = 20;
        int shW = 74;
        int alW = 98;
        int jitW = w - (pmW * 2 + shW + alW + gap * 4);
        this.btnSharpMinus = addRenderableWidget(Button.builder(Component.literal("-"), b -> adjustSharpness(-0.05f)).bounds(x, y, pmW, btnH).build());
        this.btnSharpDisplay = addRenderableWidget(Button.builder(Component.empty(), b -> adjustSharpness(0.0f)).bounds(x + pmW + gap, y, shW, btnH).build());
        this.btnSharpDisplay.active = false;
        this.btnSharpPlus = addRenderableWidget(Button.builder(Component.literal("+"), b -> adjustSharpness(0.05f)).bounds(x + pmW + gap + shW + gap, y, pmW, btnH).build());

        int rightX = x + pmW * 2 + shW + gap * 3;
        this.btnAntiLag = addRenderableWidget(Button.builder(Component.empty(), b -> {
            Rdna4Config cfg = Rdna4Config.get();
            cfg.antiLag2Enabled = !cfg.antiLag2Enabled;
            Rdna4Config.save();
            refreshButtonLabels();
        }).bounds(rightX, y, alW, btnH).build());

        this.btnJitter = addRenderableWidget(Button.builder(Component.empty(), b -> {
            Rdna4Config cfg = Rdna4Config.get();
            cfg.fsr4JitterEnabled = !cfg.fsr4JitterEnabled;
            Rdna4Config.save();
            Fsr4DualPipeline.requestReset();
            refreshButtonLabels();
        }).bounds(rightX + alW + gap, y, jitW, btnH).build());

        // Row 6: RenderPearl Graphics Backend Selection (Restart required)
        y += 32;
        int b3W = (w - gap * 2) / 3;
        this.btnApiAuto = addRenderableWidget(Button.builder(Component.empty(), b -> setBackendPref(BackendPreference.DEFAULT)).bounds(x, y, b3W, btnH).build());
        this.btnApiVulkan = addRenderableWidget(Button.builder(Component.empty(), b -> setBackendPref(BackendPreference.VULKAN)).bounds(x + b3W + gap, y, b3W, btnH).build());
        this.btnApiOpenGl = addRenderableWidget(Button.builder(Component.empty(), b -> setBackendPref(BackendPreference.OPENGL)).bounds(x + (b3W + gap) * 2, y, w - (b3W + gap) * 2, btnH).build());

        refreshButtonLabels();
    }

    private void setFsrModel(String version) {
        Rdna4Config cfg = Rdna4Config.get();
        cfg.fsr4ModelVersion = version;
        Rdna4Config.save();
        AmdBackendController.onFsr4ConfigChanged();
        refreshButtonLabels();
    }

    private void setFsrMode(Rdna4Config.Fsr4QualityMode mode) {
        Rdna4Config cfg = Rdna4Config.get();
        cfg.fsr4Mode = mode;
        Rdna4Config.save();
        AmdBackendController.onFsr4ConfigChanged();
        refreshButtonLabels();
    }

    private void adjustSharpness(float delta) {
        Rdna4Config cfg = Rdna4Config.get();
        float next = Math.round((cfg.fsr4Sharpness + delta) * 20.0f) / 20.0f;
        cfg.fsr4Sharpness = Math.max(0.0f, Math.min(1.0f, next));
        Rdna4Config.save();
        refreshButtonLabels();
    }

    private void setBackendPref(BackendPreference pref) {
        AmdBackendControllerCore.setPreferredBackend(pref);
        refreshButtonLabels();
    }

    private static Component mark(String label, boolean active) {
        return Component.literal(active ? ("§a▶ " + label) : ("§7" + label));
    }

    private void refreshButtonLabels() {
        Rdna4Config cfg = Rdna4Config.get();
        boolean pipeActive = AmdBackendControllerCore.isPipelineActive();
        int fgState = AmdBackendControllerCore.getFgState();
        String fgDesc = !cfg.frameGenEnabled
            ? "§c关闭"
            : (!pipeActive
                ? ("§7" + AmdBackendControllerCore.getDormancyReason().zhLabel)
                : (fgState == 2 ? "§a开启 (2x)" : "§e开启 (就绪)"));
        this.btnFgToggle.setMessage(Component.literal("FSR 帧生成: " + fgDesc));
        this.btnHudToggle.setMessage(Component.literal("常驻HUD: " + (cfg.hudEnabled ? "§a开" : "§7关")));

        String shaderTag = AmdBackendControllerCore.isShadersActive() ? "光影中" : AmdBackendControllerCore.getDormancyReason().zhLabel;
        this.btnAutoShader.setMessage(Component.literal(
            cfg.onlyWhenShadersActive
                ? ("仅光影启用 (节能休眠): §a开 [" + shaderTag + "]")
                : "仅光影启用 (节能休眠): §e关 [全局强制]"
        ));

        String m = cfg.fsr4ModelVersion == null ? "auto" : cfg.fsr4ModelVersion.trim();
        this.btnModel412.setMessage(mark("FSR 4.1.2 (AI)", m.equalsIgnoreCase("auto") || m.startsWith("4.1")));
        this.btnModel316.setMessage(mark("FSR 3.1.6 (经典)", m.startsWith("3.1")));
        this.btnModel234.setMessage(mark("FSR 2.3.4", m.startsWith("2.3")));

        this.btnModeOff.setMessage(mark("OFF", cfg.fsr4Mode == Rdna4Config.Fsr4QualityMode.OFF));
        this.btnModeNativeAa.setMessage(mark("NativeAA", cfg.fsr4Mode == Rdna4Config.Fsr4QualityMode.NATIVE_AA));
        this.btnModeUq.setMessage(mark("UQ 1.25x", cfg.fsr4Mode == Rdna4Config.Fsr4QualityMode.ULTRA_QUALITY));
        this.btnModeQuality.setMessage(mark("Quality", cfg.fsr4Mode == Rdna4Config.Fsr4QualityMode.QUALITY));
        this.btnModeBalanced.setMessage(mark("Balanced 1.7x", cfg.fsr4Mode == Rdna4Config.Fsr4QualityMode.BALANCED));
        this.btnModePerf.setMessage(mark("Perf 2.0x", cfg.fsr4Mode == Rdna4Config.Fsr4QualityMode.PERFORMANCE));
        this.btnModeUltraPerf.setMessage(mark("UltraPerf 3.0x", cfg.fsr4Mode == Rdna4Config.Fsr4QualityMode.ULTRA_PERFORMANCE));

        this.btnSharpDisplay.setMessage(Component.literal(String.format(Locale.ROOT, "锐化 %.2f", cfg.fsr4Sharpness)));
        String alTag = !cfg.antiLag2Enabled ? "§7关"
            : (AmdBackendControllerCore.getActiveBackend() == ActiveBackend.OPENGL_INTEROP && !AmdBackendControllerCore.isFgSwapchainActive()
                ? "§e仅FG" : "§a开");
        this.btnAntiLag.setMessage(Component.literal("AntiLag2: " + alTag));
        this.btnJitter.setMessage(Component.literal("Jitter: " + (cfg.fsr4JitterEnabled ? "§a开" : "§7关")));

        BackendPreference pref = AmdBackendControllerCore.getPreferredBackend();
        this.btnApiAuto.setMessage(mark("自动(默认)", pref == BackendPreference.DEFAULT));
        this.btnApiVulkan.setMessage(mark("Vulkan 直通", pref == BackendPreference.VULKAN));
        this.btnApiOpenGl.setMessage(mark("OpenGL 转译", pref == BackendPreference.OPENGL));
    }

    @Override
    public void extractRenderState(GuiGraphicsExtractor gui, int mouseX, int mouseY, float partialTick) {
        gui.fill(PANEL_X, PANEL_Y, PANEL_X + panelW, PANEL_Y + PANEL_H, COL_BG);
        gui.fill(PANEL_X, PANEL_Y, PANEL_X + 3, PANEL_Y + PANEL_H, COL_ACCENT);
        gui.fill(PANEL_X + 3, PANEL_Y, PANEL_X + panelW, PANEL_Y + 1, COL_BORDER);
        gui.fill(PANEL_X + 3, PANEL_Y + PANEL_H - 1, PANEL_X + panelW, PANEL_Y + PANEL_H, COL_BORDER);
        gui.fill(PANEL_X + panelW - 1, PANEL_Y, PANEL_X + panelW, PANEL_Y + PANEL_H, COL_BORDER);

        int tx = PANEL_X + 10;
        int ty = PANEL_Y + 8;

        NativeAmdBridge.GpuSnapshot gpu = AmdBackendControllerCore.getGpuSnapshot();
        String title = gpu != null
            ? String.format(Locale.ROOT, "RDNA4 Boost | %s (%d CU) | %s",
                gpu.deviceName(), gpu.computeUnitCount(), AmdBackendControllerCore.getActiveBackend().label)
            : ("RDNA4 Boost | " + AmdBackendControllerCore.getActiveDeviceNameFromMc());
        gui.text(this.font, title, tx, ty, COL_TITLE, true);

        double avgFps = IrisPassProfiler.getAvgFps();
        double low1Fps = IrisPassProfiler.getOnePercentLowFps();
        double presentFps = AmdBackendControllerCore.getDisplayPresentFps();
        int fgState = AmdBackendControllerCore.getFgState();
        long vramUsed = AmdBackendControllerCore.getLiveVramUsedMiB();
        long vramBud = AmdBackendControllerCore.getLiveVramBudgetMiB();
        if (vramBud <= 0 && gpu != null) vramBud = gpu.vramTotalMiB();

        int gpuPowerW = AmdBackendControllerCore.getLiveGpuPowerWatts();
        String pwrTag = gpuPowerW >= 0 ? String.format(Locale.ROOT, " | %dW", gpuPowerW) : "";
        String fpsLine = (AmdBackendControllerCore.isPipelineActive() && fgState == 2 && presentFps > 1.0)
            ? String.format(Locale.ROOT, "FPS: %.1f -> FG %.1f (1%% Low %.1f) | VRAM %d/%dM%s", avgFps, presentFps, low1Fps, vramUsed, vramBud, pwrTag)
            : String.format(Locale.ROOT, "FPS: %.1f (1%% Low %.1f) | VRAM %d/%dM%s", avgFps, low1Fps, vramUsed, vramBud, pwrTag);
        gui.text(this.font, fpsLine, tx, ty + 13, COL_GREEN, true);

        Rdna4Config cfg = Rdna4Config.get();
        String fsrLine = AmdBackendControllerCore.isPipelineActive()
            ? String.format(Locale.ROOT, "FSR: %s | %s (%dx%d -> %dx%d) %.2fms",
                AmdBackendControllerCore.getFsr4StatusText(),
                cfg.fsr4Mode.displayName,
                AmdBackendControllerCore.getCurrentRenderW(), AmdBackendControllerCore.getCurrentRenderH(),
                AmdBackendControllerCore.getCurrentDisplayW(), AmdBackendControllerCore.getCurrentDisplayH(),
                Fsr4DualPipeline.getLastGpuMs())
            : ("状态: " + AmdBackendControllerCore.getDormancyReason().zhLabel);
        gui.text(this.font, fsrLine, tx, ty + 25, AmdBackendControllerCore.isPipelineActive() ? COL_TEXT : COL_YELLOW, true);

        gui.text(this.font, "帧生成与光影自动休眠控制", tx, PANEL_Y + 52, COL_MUTED, false);
        gui.text(this.font, "FSR 超分模型 (实时切换 A/B 对比)", tx, PANEL_Y + 106, COL_MUTED, false);
        gui.text(this.font, "FSR 超分档位", tx, PANEL_Y + 138, COL_MUTED, false);
        gui.text(this.font, "锐化与低延迟设置 (GL模式 Anti-Lag 2 仅在 FG 呈现生效)", tx, PANEL_Y + 192, COL_MUTED, false);
        gui.text(this.font, "主渲染后端 (联动 MC 原生图形 API，重启游戏生效)", tx, PANEL_Y + 224, COL_MUTED, false);
        gui.text(this.font, "按控制键或 ESC 关闭面板 (超分/FG实时生效)", tx, PANEL_Y + PANEL_H - 16, COL_YELLOW, false);

        refreshButtonLabels();
        super.extractRenderState(gui, mouseX, mouseY, partialTick);
    }

    @Override
    public boolean keyPressed(KeyEvent event) {
        if (Rdna4BoostClient.matchesToggleKey(event)) {
            this.onClose();
            return true;
        }
        return super.keyPressed(event);
    }

    public static void toggleOpen() {
        Minecraft mc = Minecraft.getInstance();
        if (mc == null || mc.gui == null) return;
        Screen current = mc.gui.screen();
        if (current instanceof Rdna4ControlScreen) {
            mc.gui.setScreen(null);
        } else if (current == null) {
            mc.gui.setScreen(new Rdna4ControlScreen());
        }
    }
}
