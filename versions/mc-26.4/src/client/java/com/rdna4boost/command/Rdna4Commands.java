package com.rdna4boost.command;

import com.mojang.brigadier.CommandDispatcher;
import com.mojang.brigadier.arguments.BoolArgumentType;
import com.mojang.brigadier.arguments.FloatArgumentType;
import com.mojang.brigadier.arguments.IntegerArgumentType;
import com.mojang.brigadier.arguments.StringArgumentType;
import com.rdna4boost.api.BackendPreference;
import com.rdna4boost.backend.AmdBackendController;
import com.rdna4boost.backend.Fsr4DualPipeline;
import com.rdna4boost.config.Rdna4Config;
import com.rdna4boost.core.AmdBackendControllerCore;
import com.rdna4boost.nativebridge.NativeAmdBridge;
import com.rdna4boost.profiler.IrisPassProfiler;
import net.fabricmc.fabric.api.client.command.v2.ClientCommands;
import net.fabricmc.fabric.api.client.command.v2.FabricClientCommandSource;
import net.minecraft.network.chat.Component;

import java.nio.file.Path;

public final class Rdna4Commands {

    public static void register(CommandDispatcher<FabricClientCommandSource> dispatcher) {
        dispatcher.register(ClientCommands.literal("rdna4")
            .then(ClientCommands.literal("status").executes(ctx -> {
                AmdBackendController.initializeIfNeeded();
                NativeAmdBridge.GpuSnapshot g = AmdBackendControllerCore.getGpuSnapshot();
                ctx.getSource().sendFeedback(Component.literal("=== RDNA4 Boost Status ==="));
                for (String line : AmdBackendControllerCore.buildSummaryString().split("\n")) {
                    ctx.getSource().sendFeedback(Component.literal(line));
                }
                if (g != null) {
                    ctx.getSource().sendFeedback(Component.literal(String.format(
                        "Vulkan %s | Extensions: AntiLag2=%s CoopMatrix=%s FP16=%s ExtMem=%s",
                        g.apiVersionString(), g.hasAntiLag2(), g.hasCooperativeMatrix(),
                        g.hasFloat16(), g.hasExternalMemoryWin32()
                    )));
                }
                return 1;
            }))
            .then(ClientCommands.literal("backend")
                .then(ClientCommands.argument("api", StringArgumentType.word())
                    .suggests((ctx, builder) -> {
                        for (String opt : new String[]{"auto", "vulkan", "opengl"}) builder.suggest(opt);
                        return builder.buildFuture();
                    })
                    .executes(ctx -> {
                        String arg = StringArgumentType.getString(ctx, "api");
                        BackendPreference pref = BackendPreference.fromString(arg);
                        if (pref == null) {
                            ctx.getSource().sendFeedback(Component.literal("[RDNA4Boost] Invalid backend '" + arg + "'. Use: auto | vulkan | opengl"));
                            return 0;
                        }
                        boolean ok = AmdBackendControllerCore.setPreferredBackend(pref);
                        ctx.getSource().sendFeedback(Component.literal(ok
                            ? "[RDNA4Boost] Graphics Backend preference -> " + pref.displayName + " (Restart Minecraft to apply)"
                            : "[RDNA4Boost] Graphics Backend selection is not supported on this Minecraft version."));
                        return ok ? 1 : 0;
                    })))
            .then(ClientCommands.literal("runtime").executes(ctx -> {
                if (NativeAmdBridge.isFfxRuntimeAvailable()) {
                    ctx.getSource().sendFeedback(Component.literal("[RDNA4Boost] External FFX Runtime READY: " + NativeAmdBridge.getFfxRuntimeDir()));
                } else {
                    ctx.getSource().sendFeedback(Component.literal("[RDNA4Boost] External FFX Runtime MISSING! Extract rdna4boost-ffx-runtime-windows-x64.zip to: "
                        + NativeAmdBridge.getRecommendedRuntimeInstallPath()));
                }
                return 1;
            }))
            .then(ClientCommands.literal("hud").executes(ctx -> {
                Rdna4Config cfg = Rdna4Config.get();
                cfg.hudEnabled = !cfg.hudEnabled;
                Rdna4Config.save();
                ctx.getSource().sendFeedback(Component.literal("[RDNA4Boost] HUD Overlay: " + (cfg.hudEnabled ? "ON" : "OFF")));
                return 1;
            }))
            .then(ClientCommands.literal("antilag")
                .then(ClientCommands.argument("enabled", BoolArgumentType.bool()).executes(ctx -> {
                    boolean val = BoolArgumentType.getBool(ctx, "enabled");
                    Rdna4Config.get().antiLag2Enabled = val;
                    Rdna4Config.save();
                    ctx.getSource().sendFeedback(Component.literal("[RDNA4Boost] AMD Anti-Lag 2: " + (val ? "ON" : "OFF")
                        + " (" + AmdBackendControllerCore.getAntiLag2StatusLabel() + ")"));
                    return 1;
                })))
            .then(ClientCommands.literal("fsr4")
                .then(ClientCommands.argument("mode", StringArgumentType.word())
                    .suggests((ctx, builder) -> {
                        for (String opt : new String[]{"off", "nativeaa", "uq", "quality", "balanced", "perf", "ultraperf"}) builder.suggest(opt);
                        return builder.buildFuture();
                    })
                    .executes(ctx -> {
                        String m = StringArgumentType.getString(ctx, "mode");
                        Rdna4Config.Fsr4QualityMode parsed = Rdna4Config.Fsr4QualityMode.fromString(m);
                        if (parsed == null) {
                            ctx.getSource().sendFeedback(Component.literal("[RDNA4Boost] Invalid FSR 4 mode '" + m + "'. Use: off|nativeaa|uq|quality|balanced|perf|ultraperf"));
                            return 0;
                        }
                        Rdna4Config.get().fsr4Mode = parsed;
                        Rdna4Config.save();
                        AmdBackendController.onFsr4ConfigChanged();
                        ctx.getSource().sendFeedback(Component.literal(String.format(
                            "[RDNA4Boost] FSR 4 Mode -> %s (%dx%d -> %dx%d) [%s]",
                            parsed.displayName,
                            AmdBackendControllerCore.getCurrentRenderW(), AmdBackendControllerCore.getCurrentRenderH(),
                            AmdBackendControllerCore.getCurrentDisplayW(), AmdBackendControllerCore.getCurrentDisplayH(),
                            AmdBackendControllerCore.getFsr4StatusText()
                        )));
                        return 1;
                    })))
            .then(ClientCommands.literal("model")
                .then(ClientCommands.argument("version", StringArgumentType.word())
                    .suggests((ctx, builder) -> {
                        for (String opt : new String[]{"auto", "4.1.2", "3.1.6", "2.3.4"}) builder.suggest(opt);
                        return builder.buildFuture();
                    })
                    .executes(ctx -> {
                        String ver = StringArgumentType.getString(ctx, "version").trim();
                        Rdna4Config.get().fsr4ModelVersion = ver;
                        Rdna4Config.save();
                        AmdBackendController.onFsr4ConfigChanged();
                        ctx.getSource().sendFeedback(Component.literal(
                            "[RDNA4Boost] FSR Upscaler Model -> " + ver + " (Active: " + AmdBackendControllerCore.getFsr4StatusText() + ")"
                        ));
                        return 1;
                    })))
            .then(ClientCommands.literal("sharpness")
                .then(ClientCommands.argument("value", FloatArgumentType.floatArg(0.0f, 1.0f)).executes(ctx -> {
                    float v = FloatArgumentType.getFloat(ctx, "value");
                    Rdna4Config.get().fsr4Sharpness = v;
                    Rdna4Config.save();
                    ctx.getSource().sendFeedback(Component.literal("[RDNA4Boost] FSR 4 Sharpness -> " + v));
                    return 1;
                })))
            .then(ClientCommands.literal("fg")
                .then(ClientCommands.argument("enabled", BoolArgumentType.bool()).executes(ctx -> {
                    boolean val = BoolArgumentType.getBool(ctx, "enabled");
                    Rdna4Config.get().frameGenEnabled = val;
                    Rdna4Config.save();
                    AmdBackendController.onFsr4ConfigChanged();
                    ctx.getSource().sendFeedback(Component.literal(String.format(
                        "[RDNA4Boost] AMD FSR 4.0.2 Frame Generation -> %s (Swapchain=%s, Provider=%s)",
                        val ? "ON (2x)" : "OFF",
                        AmdBackendControllerCore.isFgSwapchainActive() ? "ACTIVE" : "Standard",
                        AmdBackendControllerCore.getFgVersionText()
                    )));
                    return 1;
                })))
            .then(ClientCommands.literal("shaderonly")
                .then(ClientCommands.argument("enabled", BoolArgumentType.bool()).executes(ctx -> {
                    boolean val = BoolArgumentType.getBool(ctx, "enabled");
                    Rdna4Config.get().onlyWhenShadersActive = val;
                    Rdna4Config.save();
                    AmdBackendController.onFsr4ConfigChanged();
                    ctx.getSource().sendFeedback(Component.literal(
                        "[RDNA4Boost] Auto-Suspend When Shaders OFF -> " + (val ? "ON" : "OFF (Force Always Active)")
                    ));
                    return 1;
                })))
            .then(ClientCommands.literal("jitter")
                .then(ClientCommands.argument("enabled", BoolArgumentType.bool()).executes(ctx -> {
                    boolean val = BoolArgumentType.getBool(ctx, "enabled");
                    Rdna4Config.get().fsr4JitterEnabled = val;
                    Rdna4Config.save();
                    Fsr4DualPipeline.requestReset();
                    ctx.getSource().sendFeedback(Component.literal("[RDNA4Boost] FSR 4 Sub-pixel Jitter -> " + (val ? "ON" : "OFF")));
                    return 1;
                })))
            .then(ClientCommands.literal("shaderopt")
                .then(ClientCommands.argument("enabled", BoolArgumentType.bool()).executes(ctx -> {
                    boolean val = BoolArgumentType.getBool(ctx, "enabled");
                    Rdna4Config.get().amdShaderOptEnabled = val;
                    Rdna4Config.save();
                    ctx.getSource().sendFeedback(Component.literal("[RDNA4Boost] AMD Shader Optimizer: " + (val ? "ON" : "OFF") + " (Press R to reload shaders)"));
                    return 1;
                })))
            .then(ClientCommands.literal("rsmcap")
                .then(ClientCommands.argument("samples", IntegerArgumentType.integer(2, 64)).executes(ctx -> {
                    int cap = IntegerArgumentType.getInteger(ctx, "samples");
                    Rdna4Config.get().rsmMaxSamplesCap = cap;
                    Rdna4Config.save();
                    ctx.getSource().sendFeedback(Component.literal("[RDNA4Boost] RSM Sample Cap -> " + cap + " (Reload shaders to apply)"));
                    return 1;
                })))
            .then(ClientCommands.literal("fp16")
                .then(ClientCommands.argument("enabled", BoolArgumentType.bool()).executes(ctx -> {
                    boolean val = BoolArgumentType.getBool(ctx, "enabled");
                    Rdna4Config.get().amdFp16HintEnabled = val;
                    Rdna4Config.save();
                    ctx.getSource().sendFeedback(Component.literal("[RDNA4Boost] AMD FP16 GLSL Hint: " + (val ? "ON" : "OFF") + " (Reload shaders to apply)"));
                    return 1;
                })))
            .then(ClientCommands.literal("dump").executes(ctx -> {
                Path out = IrisPassProfiler.dumpReport(AmdBackendControllerCore.buildSummaryString());
                ctx.getSource().sendFeedback(Component.literal(out != null
                    ? "[RDNA4Boost] Exported performance profile to: " + out.toAbsolutePath()
                    : "[RDNA4Boost] Failed to write profile report."));
                return 1;
            }))
        );
    }
}
