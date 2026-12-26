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
import net.fabricmc.fabric.api.client.command.v2.ClientCommandManager;
import net.fabricmc.fabric.api.client.command.v2.FabricClientCommandSource;
import net.minecraft.network.chat.Component;

import java.nio.file.Path;

public final class Rdna4Commands {

    public static void register(CommandDispatcher<FabricClientCommandSource> dispatcher) {
        dispatcher.register(ClientCommandManager.literal("rdna4")
            .then(ClientCommandManager.literal("status").executes(ctx -> {
                AmdBackendController.initializeIfNeeded();
                ctx.getSource().sendFeedback(Component.literal("=== RDNA4 Boost 1.21.11 Status ==="));
                for (String line : AmdBackendControllerCore.buildSummaryString().split("\n")) {
                    ctx.getSource().sendFeedback(Component.literal(line));
                }
                return 1;
            }))
            .then(ClientCommandManager.literal("runtime").executes(ctx -> {
                ctx.getSource().sendFeedback(Component.literal(NativeAmdBridge.isFfxRuntimeAvailable()
                    ? "[RDNA4Boost] External FFX Runtime READY: " + NativeAmdBridge.getFfxRuntimeDir()
                    : "[RDNA4Boost] External FFX Runtime MISSING! Extract rdna4boost-ffx-runtime-windows-x64.zip to: "
                        + NativeAmdBridge.getRecommendedRuntimeInstallPath()));
                return 1;
            }))
            .then(ClientCommandManager.literal("hud").executes(ctx -> {
                Rdna4Config cfg = Rdna4Config.get();
                cfg.hudEnabled = !cfg.hudEnabled;
                Rdna4Config.save();
                ctx.getSource().sendFeedback(Component.literal("[RDNA4Boost] HUD Overlay: " + (cfg.hudEnabled ? "ON" : "OFF")));
                return 1;
            }))
            .then(ClientCommandManager.literal("antilag")
                .then(ClientCommandManager.argument("enabled", BoolArgumentType.bool()).executes(ctx -> {
                    boolean val = BoolArgumentType.getBool(ctx, "enabled");
                    Rdna4Config.get().antiLag2Enabled = val;
                    Rdna4Config.save();
                    ctx.getSource().sendFeedback(Component.literal("[RDNA4Boost] AMD Anti-Lag 2: " + (val ? "ON" : "OFF")
                        + " (" + AmdBackendControllerCore.getAntiLag2StatusLabel() + ")"));
                    return 1;
                })))
            .then(ClientCommandManager.literal("fsr4")
                .then(ClientCommandManager.argument("mode", StringArgumentType.word())
                    .suggests((ctx, builder) -> {
                        for (String opt : new String[]{"off", "nativeaa", "uq", "quality", "balanced", "perf", "ultraperf"}) builder.suggest(opt);
                        return builder.buildFuture();
                    })
                    .executes(ctx -> {
                        String m = StringArgumentType.getString(ctx, "mode");
                        Rdna4Config.Fsr4QualityMode parsed = Rdna4Config.Fsr4QualityMode.fromString(m);
                        if (parsed == null) {
                            ctx.getSource().sendFeedback(Component.literal("[RDNA4Boost] Invalid FSR 4 mode: " + m));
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
            .then(ClientCommandManager.literal("model")
                .then(ClientCommandManager.argument("version", StringArgumentType.word())
                    .suggests((ctx, builder) -> {
                        for (String opt : new String[]{"auto", "4.1.2", "3.1.6", "2.3.4"}) builder.suggest(opt);
                        return builder.buildFuture();
                    })
                    .executes(ctx -> {
                        String ver = StringArgumentType.getString(ctx, "version").trim();
                        Rdna4Config.get().fsr4ModelVersion = ver;
                        Rdna4Config.save();
                        AmdBackendController.onFsr4ConfigChanged();
                        ctx.getSource().sendFeedback(Component.literal("[RDNA4Boost] FSR Model -> " + ver));
                        return 1;
                    })))
            .then(ClientCommandManager.literal("sharpness")
                .then(ClientCommandManager.argument("value", FloatArgumentType.floatArg(0.0f, 1.0f)).executes(ctx -> {
                    float v = FloatArgumentType.getFloat(ctx, "value");
                    Rdna4Config.get().fsr4Sharpness = v;
                    Rdna4Config.save();
                    ctx.getSource().sendFeedback(Component.literal("[RDNA4Boost] FSR 4 Sharpness -> " + v));
                    return 1;
                })))
            .then(ClientCommandManager.literal("fg")
                .then(ClientCommandManager.argument("enabled", BoolArgumentType.bool()).executes(ctx -> {
                    boolean val = BoolArgumentType.getBool(ctx, "enabled");
                    Rdna4Config.get().frameGenEnabled = val;
                    Rdna4Config.save();
                    AmdBackendController.onFsr4ConfigChanged();
                    ctx.getSource().sendFeedback(Component.literal("[RDNA4Boost] FSR FrameGen -> " + (val ? "ON (2x)" : "OFF")));
                    return 1;
                })))
            .then(ClientCommandManager.literal("shaderonly")
                .then(ClientCommandManager.argument("enabled", BoolArgumentType.bool()).executes(ctx -> {
                    boolean val = BoolArgumentType.getBool(ctx, "enabled");
                    Rdna4Config.get().onlyWhenShadersActive = val;
                    Rdna4Config.save();
                    AmdBackendController.onFsr4ConfigChanged();
                    ctx.getSource().sendFeedback(Component.literal("[RDNA4Boost] Auto-Suspend When Shaders OFF -> " + (val ? "ON" : "OFF")));
                    return 1;
                })))
            .then(ClientCommandManager.literal("jitter")
                .then(ClientCommandManager.argument("enabled", BoolArgumentType.bool()).executes(ctx -> {
                    boolean val = BoolArgumentType.getBool(ctx, "enabled");
                    Rdna4Config.get().fsr4JitterEnabled = val;
                    Rdna4Config.save();
                    Fsr4GlVkPipeline.requestReset();
                    ctx.getSource().sendFeedback(Component.literal("[RDNA4Boost] FSR 4 Jitter -> " + (val ? "ON" : "OFF")));
                    return 1;
                })))
            .then(ClientCommandManager.literal("shaderopt")
                .then(ClientCommandManager.argument("enabled", BoolArgumentType.bool()).executes(ctx -> {
                    boolean val = BoolArgumentType.getBool(ctx, "enabled");
                    Rdna4Config.get().amdShaderOptEnabled = val;
                    Rdna4Config.save();
                    ctx.getSource().sendFeedback(Component.literal("[RDNA4Boost] AMD Shader Optimizer: " + (val ? "ON" : "OFF")));
                    return 1;
                })))
            .then(ClientCommandManager.literal("rsmcap")
                .then(ClientCommandManager.argument("samples", IntegerArgumentType.integer(2, 64)).executes(ctx -> {
                    int cap = IntegerArgumentType.getInteger(ctx, "samples");
                    Rdna4Config.get().rsmMaxSamplesCap = cap;
                    Rdna4Config.save();
                    ctx.getSource().sendFeedback(Component.literal("[RDNA4Boost] RSM Sample Cap -> " + cap));
                    return 1;
                })))
            .then(ClientCommandManager.literal("dump").executes(ctx -> {
                Path out = IrisPassProfiler.dumpReport(AmdBackendControllerCore.buildSummaryString());
                ctx.getSource().sendFeedback(Component.literal(out != null
                    ? "[RDNA4Boost] Exported profile to: " + out.toAbsolutePath()
                    : "[RDNA4Boost] Failed to write profile report."));
                return 1;
            }))
        );
    }
}
