package com.rdna4boost.config;

import com.google.gson.Gson;
import com.google.gson.GsonBuilder;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;

/**
 * Shared RDNA4Boost configuration persisted in <configDir>/rdna4boost.json.
 * Pure Java 21 with zero Minecraft/Fabric version coupling.
 */
public final class Rdna4Config {
    private static final Logger LOGGER = LoggerFactory.getLogger("RDNA4Boost");
    private static final Gson GSON = new GsonBuilder().setPrettyPrinting().create();
    private static volatile Path configPath = Path.of("config", "rdna4boost.json");

    public enum Fsr4QualityMode {
        OFF(-1, "OFF", 1.0f),
        NATIVE_AA(0, "Native AA (1.0x)", 1.0f),
        ULTRA_QUALITY(100, "Ultra Quality (1.25x)", 1.25f),
        QUALITY(1, "Quality (1.5x)", 1.5f),
        BALANCED(2, "Balanced (1.7x)", 1.7f),
        PERFORMANCE(3, "Performance (2.0x)", 2.0f),
        ULTRA_PERFORMANCE(4, "Ultra Perf (3.0x)", 3.0f);

        public final int sdkMode;
        public final String displayName;
        public final float scaleRatio;

        Fsr4QualityMode(int sdkMode, String displayName, float scaleRatio) {
            this.sdkMode = sdkMode;
            this.displayName = displayName;
            this.scaleRatio = scaleRatio;
        }

        public static Fsr4QualityMode fromString(String name) {
            if (name == null) return null;
            return switch (name.trim().toLowerCase()) {
                case "off", "0" -> OFF;
                case "nativeaa", "native_aa", "aa" -> NATIVE_AA;
                case "ultraquality", "ultra_quality", "uq" -> ULTRA_QUALITY;
                case "quality", "q" -> QUALITY;
                case "balanced", "b" -> BALANCED;
                case "performance", "perf", "p" -> PERFORMANCE;
                case "ultraperf", "ultra_performance", "ultra", "up" -> ULTRA_PERFORMANCE;
                default -> null;
            };
        }
    }

    public boolean hudEnabled = true;
    public boolean antiLag2Enabled = true;
    public int antiLag2MaxFps = 0; // 0 = unlimited
    public boolean boostRenderThread = true;

    public Fsr4QualityMode fsr4Mode = Fsr4QualityMode.QUALITY;
    public String fsr4ModelVersion = "auto"; // "auto" (4.1.2 AI), "4.1.2", "3.1.6", "2.3.4"
    public float fsr4Sharpness = 0.55f;
    public boolean fsr4JitterEnabled = true;

    // Auto-bypass FSR 4 & FrameGen when Iris shaders are OFF
    public boolean onlyWhenShadersActive = true;

    // AMD FSR 4.0.2 Frame Generation
    public boolean frameGenEnabled = true;

    // AMD RDNA 4 GLSL Shader Optimizer (ITT 3.2 & heavy shaderpacks)
    public boolean amdShaderOptEnabled = true;
    public boolean eliminateTerrainGsEnabled = true;
    public boolean rsmLoopAccelEnabled = true;
    public int rsmMaxSamplesCap = 8;
    public boolean amdFp16HintEnabled = false;

    // Optional explicit override directory for standalone external FFX SDK v2.4.0 DLLs
    public String ffxRuntimeDir = "";

    private static volatile Rdna4Config INSTANCE = new Rdna4Config();

    public static Rdna4Config get() {
        return INSTANCE;
    }

    public static void load(Path configDir) {
        if (configDir != null) {
            configPath = configDir.resolve("rdna4boost.json");
        }
        if (Files.exists(configPath)) {
            try {
                String json = Files.readString(configPath);
                Rdna4Config loaded = GSON.fromJson(json, Rdna4Config.class);
                if (loaded != null) {
                    sanitize(loaded);
                    INSTANCE = loaded;
                    return;
                }
            } catch (Exception e) {
                LOGGER.warn("[RDNA4Boost] Failed to read config, using defaults: {}", e.getMessage());
            }
        }
        INSTANCE = new Rdna4Config();
        save();
    }

    private static void sanitize(Rdna4Config c) {
        if (c.fsr4Mode == null) c.fsr4Mode = Fsr4QualityMode.QUALITY;
        if (c.fsr4ModelVersion == null || c.fsr4ModelVersion.isBlank()) c.fsr4ModelVersion = "auto";
        if (Float.isNaN(c.fsr4Sharpness) || Float.isInfinite(c.fsr4Sharpness)) c.fsr4Sharpness = 0.55f;
        c.fsr4Sharpness = Math.max(0.0f, Math.min(1.0f, c.fsr4Sharpness));
        c.antiLag2MaxFps = Math.max(0, Math.min(1000, c.antiLag2MaxFps));
        c.rsmMaxSamplesCap = Math.max(2, Math.min(64, c.rsmMaxSamplesCap));
        if (c.ffxRuntimeDir == null) c.ffxRuntimeDir = "";
    }

    public static void save() {
        try {
            sanitize(INSTANCE);
            Path parent = configPath.getParent();
            if (parent != null) Files.createDirectories(parent);
            Files.writeString(configPath, GSON.toJson(INSTANCE));
        } catch (IOException e) {
            LOGGER.warn("[RDNA4Boost] Failed to save config: {}", e.getMessage());
        }
    }
}
