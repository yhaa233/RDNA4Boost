package com.rdna4boost;

import com.mojang.blaze3d.platform.InputConstants;
import com.mojang.blaze3d.systems.RenderSystem;
import com.rdna4boost.api.GpuTimerHooks;
import com.rdna4boost.backend.AmdBackendController;
import com.rdna4boost.command.Rdna4Commands;
import com.rdna4boost.config.Rdna4Config;
import com.rdna4boost.nativebridge.NativeAmdBridge;
import com.rdna4boost.profiler.IrisPassProfiler;
import com.rdna4boost.ui.Rdna4ControlScreen;
import com.rdna4boost.ui.Rdna4HudOverlay;
import net.minecraft.client.KeyMapping;
import net.minecraft.resources.ResourceLocation;
import net.neoforged.api.distmarker.Dist;
import net.neoforged.bus.api.IEventBus;
import net.neoforged.fml.ModContainer;
import net.neoforged.fml.common.Mod;
import net.neoforged.fml.loading.FMLPaths;
import net.neoforged.neoforge.client.event.ClientTickEvent;
import net.neoforged.neoforge.client.event.RegisterClientCommandsEvent;
import net.neoforged.neoforge.client.event.RegisterGuiLayersEvent;
import net.neoforged.neoforge.client.event.RegisterKeyMappingsEvent;
import net.neoforged.neoforge.common.NeoForge;
import net.neoforged.neoforge.event.GameShuttingDownEvent;
import org.lwjgl.opengl.GL15C;
import org.lwjgl.opengl.GL33C;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.nio.file.Path;
import java.util.concurrent.atomic.AtomicBoolean;

@Mod(value = Rdna4BoostClient.MOD_ID, dist = Dist.CLIENT)
public final class Rdna4BoostClient {
    public static final String MOD_ID = "rdna4boost";
    public static final Logger LOGGER = LoggerFactory.getLogger(MOD_ID);

    private static final ResourceLocation HUD_LAYER_ID = ResourceLocation.fromNamespaceAndPath(MOD_ID, "hud_overlay");
    private static final AtomicBoolean SHUTDOWN_EXECUTED = new AtomicBoolean(false);

    private static KeyMapping toggleHudKey;

    public Rdna4BoostClient(IEventBus modEventBus, ModContainer modContainer) {
        String modVer = (modContainer != null && modContainer.getModInfo() != null)
            ? modContainer.getModInfo().getVersion().toString()
            : "0.5.0";
        LOGGER.info("[RDNA4Boost-1.21.1-NeoForge] Initializing unified GL<->Vulkan Interop module ({})...", modVer);

        Path gameDir = FMLPaths.GAMEDIR.get();
        Path configDir = FMLPaths.CONFIGDIR.get();
        Rdna4Config.load(configDir);
        NativeAmdBridge.configurePaths(gameDir, modVer);
        IrisPassProfiler.configure(gameDir, new GpuTimerHooks() {
            @Override public void genQueries(int[] q) { GL15C.glGenQueries(q); }
            @Override public void queryTimestamp(int id) { GL33C.glQueryCounter(id, GL33C.GL_TIMESTAMP); }
            @Override public boolean isResultAvailable(int id) { return GL15C.glGetQueryObjecti(id, GL15C.GL_QUERY_RESULT_AVAILABLE) != 0; }
            @Override public long getQueryResultUi64(int id) { return GL33C.glGetQueryObjectui64(id, GL33C.GL_QUERY_RESULT); }
        });
        AmdBackendController.registerVersionAdapters();

        // Mod Event Bus listeners (lifecycle / registration events)
        modEventBus.addListener(Rdna4BoostClient::onRegisterKeyMappings);
        modEventBus.addListener(Rdna4BoostClient::onRegisterGuiLayers);

        // NeoForge Game Event Bus listeners (runtime / gameplay events)
        NeoForge.EVENT_BUS.addListener(Rdna4BoostClient::onClientTickPost);
        NeoForge.EVENT_BUS.addListener(Rdna4BoostClient::onRegisterClientCommands);
        NeoForge.EVENT_BUS.addListener(Rdna4BoostClient::onGameShuttingDown);
    }

    private static void onRegisterKeyMappings(RegisterKeyMappingsEvent event) {
        toggleHudKey = new KeyMapping(
            "key.rdna4boost.toggle_hud",
            InputConstants.Type.KEYSYM,
            InputConstants.KEY_F8,
            "category.rdna4boost.general"
        );
        event.register(toggleHudKey);
    }

    private static void onRegisterGuiLayers(RegisterGuiLayersEvent event) {
        event.registerAboveAll(HUD_LAYER_ID, Rdna4HudOverlay::render);
    }

    private static void onClientTickPost(ClientTickEvent.Post event) {
        if (toggleHudKey == null) return;
        while (toggleHudKey.consumeClick()) {
            Rdna4ControlScreen.toggleOpen();
        }
    }

    private static void onRegisterClientCommands(RegisterClientCommandsEvent event) {
        Rdna4Commands.register(event.getDispatcher());
    }

    private static void onGameShuttingDown(GameShuttingDownEvent event) {
        if (RenderSystem.isOnRenderThread()) {
            shutdownOnce();
        } else {
            RenderSystem.recordRenderCall(Rdna4BoostClient::shutdownOnce);
        }
    }

    /**
     * Idempotent render-thread shutdown invoked from GameShuttingDownEvent (Minecraft.stop())
     * and guarded by MixinMinecraft at Minecraft.destroy() HEAD before the OpenGL context closes.
     */
    public static void shutdownOnce() {
        if (SHUTDOWN_EXECUTED.compareAndSet(false, true)) {
            AmdBackendController.shutdown();
        }
    }

    public static boolean matchesToggleKey(int keyCode, int scanCode) {
        if (toggleHudKey != null && toggleHudKey.matches(keyCode, scanCode)) return true;
        return keyCode == InputConstants.KEY_F8;
    }
}
