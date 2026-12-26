package com.rdna4boost.mixin.client;

import com.rdna4boost.backend.AmdBackendController;
import net.minecraft.client.Minecraft;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(Minecraft.class)
public abstract class MixinMinecraft {

    @Inject(method = "runTick", at = @At("HEAD"))
    private void rdna4boost$onFrameBegin(boolean renderLevel, CallbackInfo ci) {
        AmdBackendController.onFrameBegin();
    }

    @Inject(method = "runTick", at = @At("RETURN"))
    private void rdna4boost$onFrameEnd(boolean renderLevel, CallbackInfo ci) {
        AmdBackendController.onFrameEnd();
    }
}
