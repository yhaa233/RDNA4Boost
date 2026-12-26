package com.rdna4boost.command;

import com.mojang.brigadier.CommandDispatcher;
import com.mojang.brigadier.arguments.BoolArgumentType;
import com.mojang.brigadier.arguments.FloatArgumentType;
import com.mojang.brigadier.arguments.IntegerArgumentType;
import com.mojang.brigadier.arguments.StringArgumentType;
import com.rdna4boost.backend.AmdBackendController;
import com.rdna4boost.backend.Fsr4GlVkPipeline;
import com.rdna4boost.config.Rdna4Config;
import com.rdna4boost.core.AmdBackendControllerCore;
import com.rdna4boost.nativebridge.NativeAmdBridge;
import com.rdna4boost.profiler.IrisPassProfiler;
import net.minecraft.commands.CommandSourceStack;
import net.minecraft.commands.Commands;
import net.minecraft.network.chat.Component;

import java.nio.file.Path;

public final class Rdna4Commands {

    private static void sendFeedback(CommandSourceStack source, String text) {
        source.sendSuccess(() -> Component.literal(text), false);
    }

    public static void register(CommandDispatcher<CommandSourceStack> dispatcher) {
        dispatcher.register(Commands.literal("rdna4")
            .then(Commands.literal("status").executes(ctx -> {
                AmdBackendController.initializeIfNeeded();
                sendFeedback(ctx.getSource(), "=== RDNA4 Boost 1.21.1 (NeoForge) Status ===");
                for (String line : AmdBackendControllerCore.buildSummaryString().split("\n")) {
                    sendFeedback(ctx.getSource(), line);
                }
                return 1;
            }))
            .then(Commands.literal("runtime").executes(ctx -> {
                sendFeedback(ctx.getSource(), NativeAmdBridge.isFfxRuntimeAvailable()
                    ? "[RDNA4Boost] External FFX Runtime READY: " + NativeAmdBridge.getFfxRuntimeDir()
                    : "[RDNA4Boost] External FFX Runtime MISSING! Extract rdna4boost-ffx-runtime-windows-x64.zip to: "
                        + NativeAmdBridge.getRecommendedRuntimeInstallPath());
                return 1;
            }))
            .then(Commands.literal("hud").executes(ctx -> {
                Rdna4Config cfg = Rdna4Config.get();
                cfg.hudEnabled = !cfg.hudEnabled;
                Rdna4Config.save();
                sendFeedback(ctx.getSource(), "[RDNA4Boost] HUD Overlay: " + (cfg.hudEnabled ? "ON" : "OFF"));
                return 1;
            }))
            .then(Commands.literal("antilag")
                .then(Commands.argument("enabled", BoolArgumentType.bool()).executes(ctx -> {
                    boolean val = BoolArgumentType.getBool(ctx, "enabled");
                    Rdna4Config.get().antiLag2Enabled = val;
                    Rdna4Config.save();
                    sendFeedback(ctx.getSource(), "[RDNA4Boost] AMD Anti-Lag 2: " + (val ? "ON" : "OFF")
                        + " (" + AmdBackendControllerCore.getAntiLag2StatusLabel() + ")");
                    return 1;
                })))
            .then(Commands.literal("fsr4")
                .then(Commands.argument("mode", StringArgumentType.word())
                    .suggests((ctx, builder) -> {
                        for (String opt : new String[]{"off", "nativeaa", "uq", "quality", "balanced", "perf", "ultraperf"}) builder.suggest(opt);
                        return builder.buildFuture();
                    })
                    .executes(ctx -> {
                        String m = StringArgumentType.getString(ctx, "mode");
                        Rdna4Config.Fsr4QualityMode parsed = Rdna4Config.Fsr4QualityMode.fromString(m);
                        if (parsed == null) {
                            ctx.getSource().sendFailure(Component.literal("[RDNA4Boost] Invalid FSR 4 mode: " + m));
                            return 0;
                        }
                        Rdna4Config.get().fsr4Mode = parsed;
                        Rdna4Config.save();
                        AmdBackendController.onFsr4ConfigChanged();
                        sendFeedback(ctx.getSource(), String.format(
                            "[RDNA4Boost] FSR 4 Mode -> %s (%dx%d -> %dx%d) [%s]",
                            parsed.displayName,
                            AmdBackendControllerCore.getCurrentRenderW(), AmdBackendControllerCore.getCurrentRenderH(),
                            AmdBackendControllerCore.getCurrentDisplayW(), AmdBackendControllerCore.getCurrentDisplayH(),
                            AmdBackendControllerCore.getFsr4StatusText()
                        ));
                        return 1;
                    })))
            .then(Commands.literal("model")
                .then(Commands.argument("version", StringArgumentType.word())
                    .suggests((ctx, builder) -> {
                        for (String opt : new String[]{"auto", "4.1.2", "3.1.6", "2.3.4"}) builder.suggest(opt);
                        return builder.buildFuture();
                    })
                    .executes(ctx -> {
                        String ver = StringArgumentType.getString(ctx, "version").trim();
                        Rdna4Config.get().fsr4ModelVersion = ver;
                        Rdna4Config.save();
                        AmdBackendController.onFsr4ConfigChanged();
                        sendFeedback(ctx.getSource(), "[RDNA4Boost] FSR Model -> " + ver);
                        return 1;
                    })))
            .then(Commands.literal("sharpness")
                .then(Commands.argument("value", FloatArgumentType.floatArg(0.0f, 1.0f)).executes(ctx -> {
                    float v = FloatArgumentType.getFloat(ctx, "value");
                    Rdna4Config.get().fsr4Sharpness = v;
                    Rdna4Config.save();
                    sendFeedback(ctx.getSource(), "[RDNA4Boost] FSR 4 Sharpness -> " + v);
                    return 1;
                })))
            .then(Commands.literal("fg")
                .then(Commands.argument("enabled", BoolArgumentType.bool()).executes(ctx -> {
                    boolean val = BoolArgumentType.getBool(ctx, "enabled");
                    Rdna4Config.get().frameGenEnabled = val;
                    Rdna4Config.save();
                    AmdBackendController.onFsr4ConfigChanged();
                    sendFeedback(ctx.getSource(), "[RDNA4Boost] FSR FrameGen -> " + (val ? "ON (2x)" : "OFF"));
                    return 1;
                })))
            .then(Commands.literal("shaderonly")
                .then(Commands.argument("enabled", BoolArgumentType.bool()).executes(ctx -> {
                    boolean val = BoolArgumentType.getBool(ctx, "enabled");
                    Rdna4Config.get().onlyWhenShadersActive = val;
                    Rdna4Config.save();
                    AmdBackendController.onFsr4ConfigChanged();
                    sendFeedback(ctx.getSource(), "[RDNA4Boost] Auto-Suspend When Shaders OFF -> " + (val ? "ON" : "OFF"));
                    return 1;
                })))
            .then(Commands.literal("jitter")
                .then(Commands.argument("enabled", BoolArgumentType.bool()).executes(ctx -> {
                    boolean val = BoolArgumentType.getBool(ctx, "enabled");
                    Rdna4Config.get().fsr4JitterEnabled = val;
                    Rdna4Config.save();
                    Fsr4GlVkPipeline.requestReset();
                    sendFeedback(ctx.getSource(), "[RDNA4Boost] FSR 4 Jitter -> " + (val ? "ON" : "OFF"));
                    return 1;
                })))
            .then(Commands.literal("shaderopt")
                .then(Commands.argument("enabled", BoolArgumentType.bool()).executes(ctx -> {
                    boolean val = BoolArgumentType.getBool(ctx, "enabled");
                    Rdna4Config.get().amdShaderOptEnabled = val;
                    Rdna4Config.save();
                    sendFeedback(ctx.getSource(), "[RDNA4Boost] AMD Shader Optimizer: " + (val ? "ON" : "OFF"));
                    return 1;
                })))
            .then(Commands.literal("rsmcap")
                .then(Commands.argument("samples", IntegerArgumentType.integer(2, 64)).executes(ctx -> {
                    int cap = IntegerArgumentType.getInteger(ctx, "samples");
                    Rdna4Config.get().rsmMaxSamplesCap = cap;
                    Rdna4Config.save();
                    sendFeedback(ctx.getSource(), "[RDNA4Boost] RSM Sample Cap -> " + cap);
                    return 1;
                })))
            .then(Commands.literal("dump").executes(ctx -> {
                Path out = IrisPassProfiler.dumpReport(AmdBackendControllerCore.buildSummaryString());
                if (out != null) {
                    sendFeedback(ctx.getSource(), "[RDNA4Boost] Exported profile to: " + out.toAbsolutePath());
                    return 1;
                }
                ctx.getSource().sendFailure(Component.literal("[RDNA4Boost] Failed to write profile report."));
                return 0;
            }))
        );
    }
}
