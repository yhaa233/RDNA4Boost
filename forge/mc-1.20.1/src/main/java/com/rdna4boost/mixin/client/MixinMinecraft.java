package com.rdna4boost.mixin.client;

import com.mojang.blaze3d.pipeline.RenderTarget;
import com.rdna4boost.Rdna4BoostClient;
import com.rdna4boost.backend.AmdBackendController;
import com.rdna4boost.backend.Rdna4MainTargetAccessor;
import net.minecraft.client.Minecraft;
import org.spongepowered.asm.mixin.Final;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Mutable;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(Minecraft.class)
public abstract class MixinMinecraft implements Rdna4MainTargetAccessor {

    @Shadow @Final @Mutable
    private RenderTarget mainRenderTarget;

    @Override
    public void rdna4boost$setMainRenderTarget(RenderTarget target) {
        this.mainRenderTarget = target;
    }

    @Inject(method = "runTick", at = @At("HEAD"))
    private void rdna4boost$onFrameBegin(boolean renderLevel, CallbackInfo ci) {
        AmdBackendController.onFrameBegin();
    }

    @Inject(method = "runTick", at = @At("RETURN"))
    private void rdna4boost$onFrameEnd(boolean renderLevel, CallbackInfo ci) {
        AmdBackendController.onFrameEnd();
    }

    /**
     * Safety net ensuring GPU / Vulkan / GL-interop resources are destroyed on the render thread
     * before Minecraft.close() / Window.close() tears down the OpenGL context, even if
     * GameShuttingDownEvent fired off-thread or was bypassed on an abnormal exit.
     */
    @Inject(method = "destroy", at = @At("HEAD"))
    private void rdna4boost$onDestroyHead(CallbackInfo ci) {
        Rdna4BoostClient.shutdownOnce();
    }
}
