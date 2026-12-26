package com.rdna4boost.mixin.client;

import com.mojang.renderpearl.backend.opengl.GlSurface;
import com.rdna4boost.backend.AmdBackendController;
import com.rdna4boost.backend.Fsr4DualPipeline;
import org.lwjgl.sdl.SDLVideo;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Redirect;

/**
 * Intercepts RenderPearl GlSurface.present() -> SDL_GL_SwapWindow so MC 26.4 OpenGL mode
 * presents seamlessly through the Child-HWND Vulkan AMD FSR 4.0.2 Frame Generation Swapchain!
 */
@Mixin(value = GlSurface.class, remap = false)
public final class MixinRenderPearlGlSurface {

    @Redirect(
        method = "present",
        at = @At(value = "INVOKE", target = "Lorg/lwjgl/sdl/SDLVideo;SDL_GL_SwapWindow(J)Z")
    )
    private boolean rdna4boost$interceptGlSwap(long windowHandle) {
        AmdBackendController.beforePresent();
        if (Fsr4DualPipeline.tryPresentViaVulkanFg()) {
            return true;
        }
        return SDLVideo.SDL_GL_SwapWindow(windowHandle);
    }
}
