package com.rdna4boost.profiler;

import com.rdna4boost.api.GpuTimerHooks;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.time.LocalDateTime;
import java.time.format.DateTimeFormatter;
import java.util.*;
import java.util.concurrent.ConcurrentHashMap;

/**
 * Unified CPU + Optional Asynchronous Hardware GPU Timer (GL_TIMESTAMP) Pass Profiler.
 * Uses a 4-frame asynchronous query ring for zero GPU stall.
 */
public final class IrisPassProfiler {
    private static final Logger LOGGER = LoggerFactory.getLogger("RDNA4Boost");
    private static final double EMA_ALPHA = 0.08;
    private static final int FRAME_HISTORY_SIZE = 240;
    private static final int GPU_QUERY_RING = 4;

    private static volatile GpuTimerHooks gpuTimerHooks = null;
    private static volatile Path reportDir = Path.of(".");

    public static void configure(Path gameDir, GpuTimerHooks timerHooks) {
        if (gameDir != null) reportDir = gameDir;
        gpuTimerHooks = timerHooks;
    }

    public static final class PassStats {
        public final String name;
        public final boolean isGpu;
        public double emaMs;
        public double peakMs;
        public double lastMs;
        private long startNs;
        private long frameAccumNs;

        private int[] startQueries;
        private int[] endQueries;
        private boolean[] slotWritten;
        private boolean openThisFrame;

        PassStats(String name, boolean isGpu) {
            this.name = name;
            this.isGpu = isGpu;
        }

        void beginCpu() {
            this.startNs = System.nanoTime();
        }

        void endCpu() {
            if (this.startNs != 0L) {
                this.frameAccumNs += (System.nanoTime() - this.startNs);
                this.startNs = 0L;
            }
        }

        void commitCpuFrame() {
            if (isGpu) return;
            recordSampleMs(this.frameAccumNs / 1_000_000.0);
            this.frameAccumNs = 0L;
        }

        void beginGpu(int slot) {
            GpuTimerHooks hooks = gpuTimerHooks;
            if (hooks == null || openThisFrame) return;
            ensureGpuQueries(hooks);
            if (startQueries == null || slotWritten[slot]) return;
            try {
                hooks.queryTimestamp(startQueries[slot]);
                openThisFrame = true;
            } catch (Throwable ignored) {}
        }

        void endGpu(int slot) {
            GpuTimerHooks hooks = gpuTimerHooks;
            if (hooks == null || !openThisFrame || endQueries == null) return;
            try {
                hooks.queryTimestamp(endQueries[slot]);
                slotWritten[slot] = true;
            } catch (Throwable ignored) {}
            openThisFrame = false;
        }

        void pollGpu(int readSlot) {
            GpuTimerHooks hooks = gpuTimerHooks;
            if (!isGpu || hooks == null || startQueries == null || !slotWritten[readSlot]) return;
            try {
                if (hooks.isResultAvailable(endQueries[readSlot]) && hooks.isResultAvailable(startQueries[readSlot])) {
                    long t0 = hooks.getQueryResultUi64(startQueries[readSlot]);
                    long t1 = hooks.getQueryResultUi64(endQueries[readSlot]);
                    slotWritten[readSlot] = false;
                    if (t1 >= t0) {
                        double ms = (t1 - t0) / 1_000_000.0;
                        if (ms < 500.0) recordSampleMs(ms);
                    }
                }
            } catch (Throwable ignored) {}
        }

        private void ensureGpuQueries(GpuTimerHooks hooks) {
            if (startQueries != null) return;
            try {
                startQueries = new int[GPU_QUERY_RING];
                endQueries = new int[GPU_QUERY_RING];
                slotWritten = new boolean[GPU_QUERY_RING];
                hooks.genQueries(startQueries);
                hooks.genQueries(endQueries);
            } catch (Throwable ignored) {
                startQueries = null;
                endQueries = null;
            }
        }

        private void recordSampleMs(double ms) {
            this.lastMs = ms;
            if (this.emaMs == 0.0) this.emaMs = ms;
            else this.emaMs = this.emaMs * (1.0 - EMA_ALPHA) + ms * EMA_ALPHA;
            if (ms > this.peakMs) this.peakMs = ms;
            else this.peakMs *= 0.998;
        }
    }

    private static final Map<String, PassStats> PASSES = new ConcurrentHashMap<>();
    private static final double[] FRAME_TIMES_MS = new double[FRAME_HISTORY_SIZE];
    private static int frameHistoryIdx = 0;
    private static int frameHistoryCount = 0;
    private static long lastFrameStartNs = 0L;
    private static long frameCounter = 0L;

    private static double emaFrameMs = 16.67;
    private static float frameDeltaMs = 16.67f;
    private static double onePercentLowFps = 0.0;

    private static int currentGpuSlot() {
        return (int) (frameCounter & (GPU_QUERY_RING - 1));
    }

    public static float getFrameDeltaMs() { return frameDeltaMs; }

    public static long onFrameBegin() {
        long now = System.nanoTime();
        if (lastFrameStartNs != 0L) {
            double dtMs = (now - lastFrameStartNs) / 1_000_000.0;
            frameDeltaMs = (float) Math.max(0.5, Math.min(100.0, dtMs));
            if (dtMs > 0.05 && dtMs < 5000.0) {
                emaFrameMs = emaFrameMs * (1.0 - EMA_ALPHA) + dtMs * EMA_ALPHA;
                FRAME_TIMES_MS[frameHistoryIdx] = dtMs;
                frameHistoryIdx = (frameHistoryIdx + 1) % FRAME_HISTORY_SIZE;
                if (frameHistoryCount < FRAME_HISTORY_SIZE) frameHistoryCount++;
                if ((frameCounter & 15) == 0) recomputeOnePercentLow();
            }
        }
        lastFrameStartNs = now;
        frameCounter++;

        if (gpuTimerHooks != null) {
            int readSlot = (int) ((frameCounter + 1) & (GPU_QUERY_RING - 1));
            for (PassStats stats : PASSES.values()) {
                if (stats.isGpu) stats.pollGpu(readSlot);
            }
        }
        return frameCounter;
    }

    public static void onFrameEnd() {
        for (PassStats stats : PASSES.values()) {
            stats.commitCpuFrame();
            stats.openThisFrame = false;
        }
    }

    public static void beginPass(String passName) {
        PASSES.computeIfAbsent(passName, k -> new PassStats(k, false)).beginCpu();
    }

    public static void endPass(String passName) {
        PassStats s = PASSES.get(passName);
        if (s != null) s.endCpu();
    }

    public static void beginGpuPass(String passName) {
        if (gpuTimerHooks == null) return;
        PASSES.computeIfAbsent(passName, k -> new PassStats(k, true)).beginGpu(currentGpuSlot());
    }

    public static void endGpuPass(String passName) {
        if (gpuTimerHooks == null) return;
        PassStats s = PASSES.get(passName);
        if (s != null) s.endGpu(currentGpuSlot());
    }

    private static void recomputeOnePercentLow() {
        if (frameHistoryCount < 10) return;
        double[] copy = Arrays.copyOf(FRAME_TIMES_MS, frameHistoryCount);
        Arrays.sort(copy);
        int start = Math.max(0, (int) Math.floor(frameHistoryCount * 0.99));
        double sum = 0.0;
        int n = 0;
        for (int i = start; i < frameHistoryCount; i++) {
            sum += copy[i];
            n++;
        }
        double avgWorstMs = n > 0 ? (sum / n) : emaFrameMs;
        onePercentLowFps = avgWorstMs > 0.01 ? (1000.0 / avgWorstMs) : 0.0;
    }

    public static double getEmaFrameMs() { return emaFrameMs; }
    public static double getAvgFps() { return emaFrameMs > 0.01 ? (1000.0 / emaFrameMs) : 0.0; }
    public static double getOnePercentLowFps() { return onePercentLowFps; }
    public static long getFrameCount() { return frameCounter; }

    public static void resetPassStats() {
        for (PassStats stats : PASSES.values()) {
            stats.emaMs = 0.0;
            stats.peakMs = 0.0;
            stats.lastMs = 0.0;
            stats.startNs = stats.frameAccumNs = 0L;
            stats.openThisFrame = false;
            if (stats.slotWritten != null) Arrays.fill(stats.slotWritten, false);
        }
    }

    public static List<PassStats> getTopPasses(int maxCount) {
        List<PassStats> gpuList = new ArrayList<>();
        List<PassStats> cpuList = new ArrayList<>();
        for (PassStats p : PASSES.values()) {
            if (p.emaMs < 0.02) continue;
            if (p.isGpu) gpuList.add(p);
            else cpuList.add(p);
        }
        gpuList.sort((a, b) -> Double.compare(b.emaMs, a.emaMs));
        cpuList.sort((a, b) -> Double.compare(b.emaMs, a.emaMs));
        List<PassStats> combined = new ArrayList<>(gpuList.size() + cpuList.size());
        combined.addAll(gpuList);
        combined.addAll(cpuList);
        return combined.size() > maxCount ? combined.subList(0, maxCount) : combined;
    }

    public static Path dumpReport(String headerSummary) {
        Path out = reportDir.resolve("rdna4boost_profile.txt");
        StringBuilder sb = new StringBuilder();
        sb.append("=== RDNA4Boost Iris Shader Performance Report ===\n");
        sb.append("Timestamp: ").append(LocalDateTime.now().format(DateTimeFormatter.ISO_LOCAL_DATE_TIME)).append("\n");
        sb.append(headerSummary).append("\n");
        sb.append(String.format(Locale.ROOT, "Avg FPS: %.1f | 1%% Low: %.1f | Avg Frame: %.2f ms\n\n",
            getAvgFps(), getOnePercentLowFps(), getEmaFrameMs()));
        sb.append(String.format("%-28s %10s %10s %8s\n", "Render Stage / Pass", "Avg (ms)", "Peak (ms)", "% Frame"));
        sb.append("----------------------------------------------------------------\n");
        double total = Math.max(0.1, emaFrameMs);
        for (PassStats p : getTopPasses(32)) {
            sb.append(String.format(Locale.ROOT, "%-28s %10.2f %10.2f %7.1f%%\n",
                p.name, p.emaMs, p.peakMs, (p.emaMs / total) * 100.0));
        }
        try {
            Files.writeString(out, sb.toString());
            return out;
        } catch (IOException e) {
            LOGGER.error("[RDNA4Boost] Failed to write profile report", e);
            return null;
        }
    }
}
