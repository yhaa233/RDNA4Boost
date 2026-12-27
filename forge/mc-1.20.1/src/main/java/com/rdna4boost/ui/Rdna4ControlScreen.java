package com.rdna4boost.ui;

import com.rdna4boost.Rdna4BoostClient;
import com.rdna4boost.backend.AmdBackendController;
import com.rdna4boost.backend.Fsr4GlVkPipeline;
import com.rdna4boost.config.Rdna4Config;
import com.rdna4boost.core.AmdBackendControllerCore;
import com.rdna4boost.nativebridge.NativeAmdBridge;
import com.rdna4boost.profiler.IrisPassProfiler;
import net.minecraft.client.Minecraft;
import net.minecraft.client.gui.GuiGraphics;
import net.minecraft.client.gui.components.Button;
import net.minecraft.client.gui.screens.Screen;
import net.minecraft.network.chat.Component;

import java.util.Locale;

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
    private int panelW = 332;
    private static final int PANEL_H = 256;

    private Button btnFgToggle, btnHudToggle, btnAutoShader;
    private Button btnModel412, btnModel316, btnModel234;
    private Button btnModeOff, btnModeNativeAa, btnModeUq, btnModeQuality, btnModeBalanced, btnModePerf, btnModeUltraPerf;
    private Button btnSharpMinus, btnSharpDisplay, btnSharpPlus, btnAntiLag, btnJitter;

    public Rdna4ControlScreen() {
        super(Component.literal("RDNA4 Boost Control Panel"));
    }

    @Override public boolean isPauseScreen() { return false; }
    @Override public void renderBackground(GuiGraphics gui) {}

    @Override
    protected void init() {
        this.panelW = Math.min(340, Math.max(280, this.width - 16));
        int x = PANEL_X + 10;
        int w = this.panelW - 18;
        int gap = 4, btnH = 18;

        int y = PANEL_Y + 64;
        int fgW = (int) (w * 0.65f);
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
        }).bounds(x + fgW + gap, y, w - fgW - gap, btnH).build());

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
        int pmW = 20, shW = 74, alW = 96;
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
            Fsr4GlVkPipeline.requestReset();
            refreshButtonLabels();
        }).bounds(rightX + alW + gap, y, jitW, btnH).build());

        refreshButtonLabels();
    }

    private void setFsrModel(String version) {
        Rdna4Config.get().fsr4ModelVersion = version;
        Rdna4Config.save();
        AmdBackendController.onFsr4ConfigChanged();
        refreshButtonLabels();
    }

    private void setFsrMode(Rdna4Config.Fsr4QualityMode mode) {
        Rdna4Config.get().fsr4Mode = mode;
        Rdna4Config.save();
        AmdBackendController.onFsr4ConfigChanged();
        refreshButtonLabels();
    }

    private void adjustSharpness(float delta) {
        Rdna4Config cfg = Rdna4Config.get();
        cfg.fsr4Sharpness = Math.max(0.0f, Math.min(1.0f, Math.round((cfg.fsr4Sharpness + delta) * 20.0f) / 20.0f));
        Rdna4Config.save();
        refreshButtonLabels();
    }

    private static Component mark(String label, boolean active) {
        return Component.literal(active ? ("\u00a7a\u25b6 " + label) : ("\u00a77" + label));
    }

    private void refreshButtonLabels() {
        Rdna4Config cfg = Rdna4Config.get();
        boolean pipeActive = AmdBackendControllerCore.isPipelineActive();
        int fgState = AmdBackendControllerCore.getFgState();
        String fgDesc = !cfg.frameGenEnabled ? "\u00a7c\u5173\u95ed"
            : (!pipeActive ? ("\u00a77" + AmdBackendControllerCore.getDormancyReason().zhLabel)
                : (fgState == 2 ? "\u00a7a\u5f00\u542f (2x)" : "\u00a7e\u5f00\u542f (\u5c31\u7eea)"));
        this.btnFgToggle.setMessage(Component.literal("FSR \u5e27\u751f\u6210: " + fgDesc));
        this.btnHudToggle.setMessage(Component.literal("\u5e38\u9a7bHUD: " + (cfg.hudEnabled ? "\u00a7a\u5f00" : "\u00a77\u5173")));

        String shaderTag = AmdBackendControllerCore.isShadersActive() ? "\u5149\u5f71\u4e2d" : AmdBackendControllerCore.getDormancyReason().zhLabel;
        this.btnAutoShader.setMessage(Component.literal(cfg.onlyWhenShadersActive
            ? ("\u4ec5\u5149\u5f71\u542f\u7528 (\u8282\u80fd\u4f11\u7720): \u00a7a\u5f00 [" + shaderTag + "]")
            : "\u4ec5\u5149\u5f71\u542f\u7528 (\u8282\u80fd\u4f11\u7720): \u00a7e\u5173 [\u5168\u5c40\u5f3a\u5236]"));

        String m = cfg.fsr4ModelVersion == null ? "auto" : cfg.fsr4ModelVersion.trim();
        this.btnModel412.setMessage(mark("FSR 4.1.2 (AI)", m.equalsIgnoreCase("auto") || m.startsWith("4.1")));
        this.btnModel316.setMessage(mark("FSR 3.1.6 (\u7ecf\u5178)", m.startsWith("3.1")));
        this.btnModel234.setMessage(mark("FSR 2.3.4", m.startsWith("2.3")));

        this.btnModeOff.setMessage(mark("OFF", cfg.fsr4Mode == Rdna4Config.Fsr4QualityMode.OFF));
        this.btnModeNativeAa.setMessage(mark("NativeAA", cfg.fsr4Mode == Rdna4Config.Fsr4QualityMode.NATIVE_AA));
        this.btnModeUq.setMessage(mark("UQ 1.25x", cfg.fsr4Mode == Rdna4Config.Fsr4QualityMode.ULTRA_QUALITY));
        this.btnModeQuality.setMessage(mark("Quality", cfg.fsr4Mode == Rdna4Config.Fsr4QualityMode.QUALITY));
        this.btnModeBalanced.setMessage(mark("Balanced 1.7x", cfg.fsr4Mode == Rdna4Config.Fsr4QualityMode.BALANCED));
        this.btnModePerf.setMessage(mark("Perf 2.0x", cfg.fsr4Mode == Rdna4Config.Fsr4QualityMode.PERFORMANCE));
        this.btnModeUltraPerf.setMessage(mark("UltraPerf 3.0x", cfg.fsr4Mode == Rdna4Config.Fsr4QualityMode.ULTRA_PERFORMANCE));

        this.btnSharpDisplay.setMessage(Component.literal(String.format(Locale.ROOT, "\u9510\u5316 %.2f", cfg.fsr4Sharpness)));
        this.btnAntiLag.setMessage(Component.literal("AntiLag2: " + (!cfg.antiLag2Enabled ? "\u00a77\u5173"
            : (AmdBackendControllerCore.isFgSwapchainActive() ? "\u00a7a\u5f00" : "\u00a7e\u4ec5FG"))));
        this.btnJitter.setMessage(Component.literal("Jitter: " + (cfg.fsr4JitterEnabled ? "\u00a7a\u5f00" : "\u00a77\u5173")));
    }

    @Override
    public void render(GuiGraphics gui, int mouseX, int mouseY, float partialTick) {
        gui.fill(PANEL_X, PANEL_Y, PANEL_X + panelW, PANEL_Y + PANEL_H, COL_BG);
        gui.fill(PANEL_X, PANEL_Y, PANEL_X + 3, PANEL_Y + PANEL_H, COL_ACCENT);
        gui.fill(PANEL_X + 3, PANEL_Y, PANEL_X + panelW, PANEL_Y + 1, COL_BORDER);
        gui.fill(PANEL_X + 3, PANEL_Y + PANEL_H - 1, PANEL_X + panelW, PANEL_Y + PANEL_H, COL_BORDER);
        gui.fill(PANEL_X + panelW - 1, PANEL_Y, PANEL_X + panelW, PANEL_Y + PANEL_H, COL_BORDER);

        int tx = PANEL_X + 10, ty = PANEL_Y + 8;
        NativeAmdBridge.GpuSnapshot gpu = AmdBackendControllerCore.getGpuSnapshot();
        String title = gpu != null
            ? String.format(Locale.ROOT, "RDNA4 Boost 1.20.1 | %s (%d CU)", gpu.deviceName(), gpu.computeUnitCount())
            : ("RDNA4 Boost 1.20.1 | " + AmdBackendControllerCore.getActiveDeviceNameFromMc());
        gui.drawString(this.font, title, tx, ty, COL_TITLE, true);

        double avgFps = IrisPassProfiler.getAvgFps();
        double low1Fps = IrisPassProfiler.getOnePercentLowFps();
        double presentFps = AmdBackendControllerCore.getDisplayPresentFps();
        long vramUsed = AmdBackendControllerCore.getLiveVramUsedMiB();
        long vramBud = AmdBackendControllerCore.getLiveVramBudgetMiB();
        if (vramBud <= 0 && gpu != null) vramBud = gpu.vramTotalMiB();
        int gpuPowerW = AmdBackendControllerCore.getLiveGpuPowerWatts();
        String pwrTag = gpuPowerW >= 0 ? String.format(Locale.ROOT, " | %dW", gpuPowerW) : "";
        String fpsLine = (AmdBackendControllerCore.isPipelineActive() && AmdBackendControllerCore.getFgState() == 2 && presentFps > 1.0)
            ? String.format(Locale.ROOT, "FPS: %.1f -> FG %.1f (1%% Low %.1f) | VRAM %d/%dM%s", avgFps, presentFps, low1Fps, vramUsed, vramBud, pwrTag)
            : String.format(Locale.ROOT, "FPS: %.1f (1%% Low %.1f) | VRAM %d/%dM%s", avgFps, low1Fps, vramUsed, vramBud, pwrTag);
        gui.drawString(this.font, fpsLine, tx, ty + 13, COL_GREEN, true);

        Rdna4Config cfg = Rdna4Config.get();
        String fsrLine = AmdBackendControllerCore.isPipelineActive()
            ? String.format(Locale.ROOT, "FSR: %s | %s (%dx%d -> %dx%d) %.2fms",
                AmdBackendControllerCore.getFsr4StatusText(), cfg.fsr4Mode.displayName,
                AmdBackendControllerCore.getCurrentRenderW(), AmdBackendControllerCore.getCurrentRenderH(),
                AmdBackendControllerCore.getCurrentDisplayW(), AmdBackendControllerCore.getCurrentDisplayH(),
                Fsr4GlVkPipeline.getLastGpuMs())
            : ("\u72b6\u6001: " + AmdBackendControllerCore.getDormancyReason().zhLabel);
        gui.drawString(this.font, fsrLine, tx, ty + 25, AmdBackendControllerCore.isPipelineActive() ? COL_TEXT : COL_YELLOW, true);

        gui.drawString(this.font, "\u5e27\u751f\u6210\u4e0e\u5149\u5f71\u81ea\u52a8\u4f11\u7720\u63a7\u5236", tx, PANEL_Y + 52, COL_MUTED, false);
        gui.drawString(this.font, "FSR \u8d85\u5206\u6a21\u578b (\u5b9e\u65f6\u5207\u6362 A/B \u5bf9\u6bd4)", tx, PANEL_Y + 106, COL_MUTED, false);
        gui.drawString(this.font, "FSR \u8d85\u5206\u6863\u4f4d", tx, PANEL_Y + 138, COL_MUTED, false);
        gui.drawString(this.font, "\u9510\u5316\u4e0e\u4f4e\u5ef6\u8fdf (OpenGL \u6a21\u5f0f Anti-Lag 2 \u4ec5\u5728 FG \u751f\u6548)", tx, PANEL_Y + 192, COL_MUTED, false);
        gui.drawString(this.font, "\u6309\u63a7\u5236\u952e\u6216 ESC \u5173\u95ed\u9762\u677f (\u5b9e\u65f6\u751f\u6548)", tx, PANEL_Y + PANEL_H - 16, COL_YELLOW, false);

        refreshButtonLabels();
        super.render(gui, mouseX, mouseY, partialTick);
    }

    @Override
    public boolean keyPressed(int keyCode, int scanCode, int modifiers) {
        if (Rdna4BoostClient.matchesToggleKey(keyCode, scanCode)) {
            this.onClose();
            return true;
        }
        return super.keyPressed(keyCode, scanCode, modifiers);
    }

    public static void toggleOpen() {
        Minecraft mc = Minecraft.getInstance();
        if (mc == null) return;
        if (mc.screen instanceof Rdna4ControlScreen) mc.setScreen(null);
        else if (mc.screen == null) mc.setScreen(new Rdna4ControlScreen());
    }
}
