package com.rdna4boost.mixin.client;

import com.llamalad7.mixinextras.injector.wrapoperation.Operation;
import com.llamalad7.mixinextras.injector.wrapoperation.WrapOperation;
import com.mojang.blaze3d.systems.RenderSystem;
import com.rdna4boost.backend.Fsr4GlVkPipeline;
import com.rdna4boost.backend.AmdBackendController;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;

/**
 * Wraps GLFW.glfwSwapBuffers inside RenderSystem.flipFrame():
 * When AMD FSR 4.0.2 Frame Generation is enabled, presents MC's final frame via our
 * zero-copy Vulkan Child-HWND FG Swapchain Presenter. Automatically falls back to
 * standard glfwSwapBuffers whenever Frame Generation is OFF or window is minimized.
 */
@Mixin(RenderSystem.class)
public final class MixinRenderSystem {

    @WrapOperation(
        method = "flipFrame",
        at = @At(value = "INVOKE", target = "Lorg/lwjgl/glfw/GLFW;glfwSwapBuffers(J)V", remap = false)
    )
    private static void rdna4boost$presentOrSwapBuffers(long windowHandle, Operation<Void> original) {
        AmdBackendController.beforePresent();
        if (!Fsr4GlVkPipeline.tryPresentViaVulkanFg()) {
            original.call(windowHandle);
        }
    }
}
