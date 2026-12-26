package com.rdna4boost;

import com.mojang.blaze3d.platform.InputConstants;
import com.rdna4boost.api.GpuTimerHooks;
import com.rdna4boost.backend.AmdBackendController;
import com.rdna4boost.command.Rdna4Commands;
import com.rdna4boost.config.Rdna4Config;
import com.rdna4boost.nativebridge.NativeAmdBridge;
import com.rdna4boost.profiler.IrisPassProfiler;
import com.rdna4boost.ui.Rdna4ControlScreen;
import com.rdna4boost.ui.Rdna4HudOverlay;
import net.fabricmc.api.ClientModInitializer;
import net.fabricmc.fabric.api.client.command.v2.ClientCommandRegistrationCallback;
import net.fabricmc.fabric.api.client.event.lifecycle.v1.ClientLifecycleEvents;
import net.fabricmc.fabric.api.client.event.lifecycle.v1.ClientTickEvents;
import net.fabricmc.fabric.api.client.keybinding.v1.KeyBindingHelper;
import net.fabricmc.fabric.api.client.rendering.v1.hud.HudElementRegistry;
import net.fabricmc.loader.api.FabricLoader;
import net.minecraft.client.KeyMapping;
import net.minecraft.client.input.KeyEvent;
import net.minecraft.resources.ResourceLocation;
import org.lwjgl.opengl.GL15C;
import org.lwjgl.opengl.GL33C;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

public final class Rdna4BoostClient implements ClientModInitializer {
    public static final String MOD_ID = "rdna4boost";
    public static final Logger LOGGER = LoggerFactory.getLogger(MOD_ID);

    private static KeyMapping toggleHudKey;

    @Override
    public void onInitializeClient() {
        String modVer = FabricLoader.getInstance().getModContainer(MOD_ID)
            .map(c -> c.getMetadata().getVersion().getFriendlyString()).orElse("0.5.0");
        LOGGER.info("[RDNA4Boost-1.21.10] Initializing unified GL<->Vulkan Interop module ({})...", modVer);

        var gameDir = FabricLoader.getInstance().getGameDir();
        Rdna4Config.load(FabricLoader.getInstance().getConfigDir());
        NativeAmdBridge.configurePaths(gameDir, modVer);
        IrisPassProfiler.configure(gameDir, new GpuTimerHooks() {
            @Override public void genQueries(int[] q) { GL15C.glGenQueries(q); }
            @Override public void queryTimestamp(int id) { GL33C.glQueryCounter(id, GL33C.GL_TIMESTAMP); }
            @Override public boolean isResultAvailable(int id) { return GL15C.glGetQueryObjecti(id, GL15C.GL_QUERY_RESULT_AVAILABLE) != 0; }
            @Override public long getQueryResultUi64(int id) { return GL33C.glGetQueryObjectui64(id, GL15C.GL_QUERY_RESULT); }
        });
        AmdBackendController.registerVersionAdapters();

        KeyMapping.Category category = KeyMapping.Category.register(ResourceLocation.fromNamespaceAndPath(MOD_ID, "general"));
        toggleHudKey = KeyBindingHelper.registerKeyBinding(new KeyMapping(
            "key.rdna4boost.toggle_hud",
            InputConstants.Type.KEYSYM,
            InputConstants.KEY_F8,
            category
        ));

        ClientTickEvents.END_CLIENT_TICK.register(client -> {
            while (toggleHudKey.consumeClick()) {
                Rdna4ControlScreen.toggleOpen();
            }
        });

        HudElementRegistry.addLast(
            ResourceLocation.fromNamespaceAndPath(MOD_ID, "telemetry_hud"),
            Rdna4HudOverlay::render
        );

        ClientCommandRegistrationCallback.EVENT.register((dispatcher, registryAccess) ->
            Rdna4Commands.register(dispatcher)
        );

        ClientLifecycleEvents.CLIENT_STOPPING.register(client -> AmdBackendController.shutdown());
    }

    public static boolean matchesToggleKey(KeyEvent event) {
        if (event == null) return false;
        if (toggleHudKey != null && toggleHudKey.matches(event)) return true;
        return event.key() == InputConstants.KEY_F8;
    }
}
