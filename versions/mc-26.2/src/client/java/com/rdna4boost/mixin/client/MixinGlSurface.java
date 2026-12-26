package com.rdna4boost.mixin.client;

import com.llamalad7.mixinextras.injector.wrapoperation.Operation;
import com.llamalad7.mixinextras.injector.wrapoperation.WrapOperation;
import com.mojang.blaze3d.opengl.GlSurface;
import com.rdna4boost.backend.AmdBackendController;
import com.rdna4boost.backend.Fsr4GlVkPipeline;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;

@Mixin(value = GlSurface.class, remap = false)
public final class MixinGlSurface {

    @WrapOperation(
        method = "present",
        at = @At(value = "INVOKE", target = "Lorg/lwjgl/glfw/GLFW;glfwSwapBuffers(J)V", remap = false)
    )
    private void rdna4boost$onSwapBuffers(long window, Operation<Void> original) {
        AmdBackendController.beforePresent();
        if (Fsr4GlVkPipeline.tryPresentViaVulkanFg()) {
            return;
        }
        original.call(window);
    }
}
