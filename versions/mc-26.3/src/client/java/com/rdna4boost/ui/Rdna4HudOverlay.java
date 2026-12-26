package com.rdna4boost.ui;

import com.rdna4boost.api.ActiveBackend;
import com.rdna4boost.backend.Fsr4DualPipeline;
import com.rdna4boost.config.Rdna4Config;
import com.rdna4boost.core.AmdBackendControllerCore;
import com.rdna4boost.nativebridge.NativeAmdBridge;
import com.rdna4boost.profiler.IrisPassProfiler;
import com.rdna4boost.shader.AmdRdna4ShaderOptimizer;
import net.minecraft.client.DeltaTracker;
import net.minecraft.client.Minecraft;
import net.minecraft.client.gui.Font;
import net.minecraft.client.gui.GuiGraphicsExtractor;

import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

public final class Rdna4HudOverlay {

    private static final int COL_BG        = 0xB8101216;
    private static final int COL_ACCENT    = 0xFFED1C24;
    private static final int COL_TITLE     = 0xFFFF5A5F;
    private static final int COL_TEXT      = 0xFFEAECEF;
    private static final int COL_MUTED     = 0xFF9AA3AE;
    private static final int COL_GREEN     = 0xFF4ADE80;
    private static final int COL_YELLOW    = 0xFFFACC15;
    private static final int COL_RED       = 0xFFFF4D4F;

    private record Line(String text, int color) {}

    public static void render(GuiGraphicsExtractor gui, DeltaTracker deltaTracker) {
        Rdna4Config cfg = Rdna4Config.get();
        if (!cfg.hudEnabled) return;

        Minecraft mc = Minecraft.getInstance();
        if (mc == null || mc.font == null) return;
        if (mc.gui != null && mc.gui.screen() instanceof Rdna4ControlScreen) return;

        Font font = mc.font;
        List<Line> lines = new ArrayList<>();

        NativeAmdBridge.GpuSnapshot gpu = AmdBackendControllerCore.getGpuSnapshot();
        if (gpu != null) {
            lines.add(new Line(
                String.format(Locale.ROOT, "RDNA4 Boost | %s (%d CU / %s)",
                    gpu.deviceName(), gpu.computeUnitCount(), gpu.driverInfo()),
                COL_TITLE
            ));
        } else {
            lines.add(new Line("RDNA4 Boost | " + AmdBackendControllerCore.getActiveDeviceNameFromMc(), COL_TITLE));
        }

        if (AmdBackendControllerCore.isRunningOnIntegratedGpuWarning()) {
            lines.add(new Line("WARNING: Running on iGPU! Switch javaw.exe to discrete AMD GPU!", COL_RED));
        }

        boolean pipeActive = AmdBackendControllerCore.isPipelineActive();
        lines.add(new Line(
            String.format(Locale.ROOT, "Backend: %s | Anti-Lag 2: %s",
                AmdBackendControllerCore.getActiveBackend().label,
                AmdBackendControllerCore.getAntiLag2StatusLabel()),
            AmdBackendControllerCore.getActiveBackend() == ActiveBackend.VULKAN_DIRECT ? COL_GREEN : COL_YELLOW
        ));

        if (!pipeActive) {
            lines.add(new Line("FSR 4 / FG: STANDBY | " + AmdBackendControllerCore.getDormancyReason().zhLabel, COL_YELLOW));
        } else {
            boolean fsrLive = Fsr4DualPipeline.isLastFrameRanFsr4();
            float fsrGpuMs = Fsr4DualPipeline.getLastGpuMs();
            String fsrStateTag = cfg.fsr4Mode == Rdna4Config.Fsr4QualityMode.OFF
                ? "OFF"
                : (fsrLive ? String.format(Locale.ROOT, "ACTIVE %.2fms", fsrGpuMs) : ("rc=" + Fsr4DualPipeline.getLastDispatchRc()));
            lines.add(new Line(
                String.format(Locale.ROOT, "FSR 4: %s [%s] | %s (%dx%d -> %dx%d)",
                    AmdBackendControllerCore.getFsr4StatusText(), fsrStateTag, cfg.fsr4Mode.displayName,
                    AmdBackendControllerCore.getCurrentRenderW(), AmdBackendControllerCore.getCurrentRenderH(),
                    AmdBackendControllerCore.getCurrentDisplayW(), AmdBackendControllerCore.getCurrentDisplayH()),
                fsrLive ? COL_GREEN : COL_TEXT
            ));

            int fgState = AmdBackendControllerCore.getFgState();
            String fgTag = !cfg.frameGenEnabled ? "OFF"
                : (fgState == 2 ? "ACTIVE 2x | Async + HUD-Less"
                    : (fgState == 1 ? "READY (rc=" + AmdBackendControllerCore.getFgLastRc() + ")"
                        : "FALLBACK (rc=" + AmdBackendControllerCore.getFgLastRc() + ")"));
            lines.add(new Line(
                String.format(Locale.ROOT, "FSR FG: %s [%s]", AmdBackendControllerCore.getFgVersionText(), fgTag),
                fgState == 2 ? COL_GREEN : (!cfg.frameGenEnabled ? COL_MUTED : COL_YELLOW)
            ));
        }

        int fgState = AmdBackendControllerCore.getFgState();
        double presentFps = AmdBackendControllerCore.getDisplayPresentFps();
        double avgFps = IrisPassProfiler.getAvgFps();
        double low1Fps = IrisPassProfiler.getOnePercentLowFps();
        double frameMs = IrisPassProfiler.getEmaFrameMs();
        long vramUsed = AmdBackendControllerCore.getLiveVramUsedMiB();
        long vramBud = AmdBackendControllerCore.getLiveVramBudgetMiB();
        if (vramBud <= 0 && gpu != null) vramBud = gpu.vramTotalMiB();

        int fpsColor = avgFps >= 60.0 ? COL_GREEN : (avgFps >= 30.0 ? COL_YELLOW : COL_RED);
        int gpuPowerW = AmdBackendControllerCore.getLiveGpuPowerWatts();
        String pwrTag = gpuPowerW >= 0 ? String.format(Locale.ROOT, " | 功耗: %dW", gpuPowerW) : "";
        String fpsText = (pipeActive && fgState == 2 && presentFps > 1.0)
            ? String.format(Locale.ROOT, "FPS: %.1f -> FG %.1f (1%% Low: %.1f) | %.2f ms | VRAM: %d/%d MiB%s",
                avgFps, presentFps, low1Fps, frameMs, vramUsed, vramBud, pwrTag)
            : String.format(Locale.ROOT, "FPS: %.1f (1%% Low: %.1f) | Frame: %.2f ms | VRAM: %d/%d MiB%s",
                avgFps, low1Fps, frameMs, vramUsed, vramBud, pwrTag);
        lines.add(new Line(fpsText, fpsColor));

        lines.add(new Line(
            String.format(Locale.ROOT, "AMD ShaderOpt: %s (RSM Cap=%d, Patched=%d/%d) | [F8] 控制面板",
                cfg.amdShaderOptEnabled ? "ON" : "OFF", cfg.rsmMaxSamplesCap,
                AmdRdna4ShaderOptimizer.getOptimizedCount(), AmdRdna4ShaderOptimizer.getInspectedCount()),
            COL_MUTED
        ));

        List<IrisPassProfiler.PassStats> topPasses = IrisPassProfiler.getTopPasses(6);
        if (!topPasses.isEmpty()) {
            lines.add(new Line("--- Top Iris / Shader Passes ---", COL_MUTED));
            double total = Math.max(0.1, frameMs);
            for (IrisPassProfiler.PassStats p : topPasses) {
                double pct = Math.min(100.0, (p.emaMs / total) * 100.0);
                int pColor = p.emaMs >= 8.0 ? COL_RED : (p.emaMs >= 3.0 ? COL_YELLOW : COL_GREEN);
                lines.add(new Line(
                    String.format(Locale.ROOT, "  %-18s %5.2f ms (peak %5.1f) [%4.1f%%]", p.name, p.emaMs, p.peakMs, pct),
                    pColor
                ));
            }
        }

        int pad = 6;
        int lineH = 10;
        int maxW = 0;
        for (Line l : lines) maxW = Math.max(maxW, font.width(l.text()));
        int x = 6, y = 6;
        int boxW = maxW + pad * 2 + 4;
        int boxH = lines.size() * lineH + pad * 2;

        gui.fill(x, y, x + boxW, y + boxH, COL_BG);
        gui.fill(x, y, x + 3, y + boxH, COL_ACCENT);
        int ty = y + pad;
        for (Line l : lines) {
            gui.text(font, l.text(), x + pad + 3, ty, l.color(), true);
            ty += lineH;
        }
    }
}
