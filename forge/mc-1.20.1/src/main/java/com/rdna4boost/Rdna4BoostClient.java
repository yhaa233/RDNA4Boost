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
import net.minecraftforge.api.distmarker.Dist;
import net.minecraftforge.client.event.RegisterClientCommandsEvent;
import net.minecraftforge.client.event.RegisterGuiOverlaysEvent;
import net.minecraftforge.client.event.RegisterKeyMappingsEvent;
import net.minecraftforge.common.MinecraftForge;
import net.minecraftforge.event.GameShuttingDownEvent;
import net.minecraftforge.event.TickEvent;
import net.minecraftforge.eventbus.api.IEventBus;
import net.minecraftforge.fml.IExtensionPoint;
import net.minecraftforge.fml.ModContainer;
import net.minecraftforge.fml.ModLoadingContext;
import net.minecraftforge.fml.common.Mod;
import net.minecraftforge.fml.javafmlmod.FMLJavaModLoadingContext;
import net.minecraftforge.fml.loading.FMLEnvironment;
import net.minecraftforge.fml.loading.FMLPaths;
import net.minecraftforge.network.NetworkConstants;
import org.lwjgl.opengl.GL15C;
import org.lwjgl.opengl.GL33C;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.nio.file.Path;
import java.util.concurrent.atomic.AtomicBoolean;

@Mod(Rdna4BoostClient.MOD_ID)
public final class Rdna4BoostClient {
    public static final String MOD_ID = "rdna4boost";
    public static final Logger LOGGER = LoggerFactory.getLogger(MOD_ID);

    private static final AtomicBoolean SHUTDOWN_EXECUTED = new AtomicBoolean(false);
    private static volatile KeyMapping toggleHudKey;

    @SuppressWarnings("removal")
    public Rdna4BoostClient() {
        ModLoadingContext ctx = ModLoadingContext.get();
        ctx.registerExtensionPoint(
            IExtensionPoint.DisplayTest.class,
            () -> new IExtensionPoint.DisplayTest(() -> NetworkConstants.IGNORESERVERONLY, (remote, isServer) -> true)
        );

        if (FMLEnvironment.dist != Dist.CLIENT) {
            LOGGER.info("[RDNA4Boost-1.20.1-Forge] Dedicated server detected; client-only mod will remain inactive.");
            return;
        }

        IEventBus modEventBus = FMLJavaModLoadingContext.get().getModEventBus();
        ModContainer modContainer = ctx.getActiveContainer();
        ClientBootstrap.init(modEventBus, modContainer);
    }

    /**
     * Isolated client-only bootstrap class so dedicated servers never resolve client/LWJGL classes.
     */
    private static final class ClientBootstrap {
        static void init(IEventBus modEventBus, ModContainer modContainer) {
            String modVer = (modContainer != null && modContainer.getModInfo() != null)
                ? modContainer.getModInfo().getVersion().toString()
                : "0.5.0";
            LOGGER.info("[RDNA4Boost-1.20.1-Forge] Initializing unified GL<->Vulkan Interop module ({})...", modVer);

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

            // Mod Event Bus listeners (IModBusEvent registration events)
            modEventBus.addListener(ClientBootstrap::onRegisterKeyMappings);
            modEventBus.addListener(ClientBootstrap::onRegisterGuiOverlays);

            // Forge Game Event Bus listeners (runtime / gameplay / lifecycle events)
            MinecraftForge.EVENT_BUS.addListener(ClientBootstrap::onClientTick);
            MinecraftForge.EVENT_BUS.addListener(ClientBootstrap::onRegisterClientCommands);
            MinecraftForge.EVENT_BUS.addListener(ClientBootstrap::onGameShuttingDown);
        }

        private static void onRegisterKeyMappings(RegisterKeyMappingsEvent event) {
            KeyMapping key = new KeyMapping(
                "key.rdna4boost.toggle_hud",
                InputConstants.Type.KEYSYM,
                InputConstants.KEY_F8,
                "category.rdna4boost.general"
            );
            toggleHudKey = key;
            event.register(key);
        }

        private static void onRegisterGuiOverlays(RegisterGuiOverlaysEvent event) {
            event.registerAboveAll("hud_overlay", Rdna4HudOverlay::render);
        }

        private static void onClientTick(TickEvent.ClientTickEvent event) {
            if (event.phase != TickEvent.Phase.END) return;
            KeyMapping key = toggleHudKey;
            if (key == null) return;
            while (key.consumeClick()) {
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
        KeyMapping key = toggleHudKey;
        if (key != null && key.matches(keyCode, scanCode)) return true;
        return keyCode == InputConstants.KEY_F8;
    }
}
