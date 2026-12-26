package com.rdna4boost.mixin.client;

import com.llamalad7.mixinextras.injector.wrapoperation.Operation;
import com.llamalad7.mixinextras.injector.wrapoperation.WrapOperation;
import com.rdna4boost.profiler.IrisPassProfiler;
import net.irisshaders.iris.pipeline.CompositePass;
import net.irisshaders.iris.pipeline.CompositeRenderer;
import org.spongepowered.asm.mixin.Final;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.Unique;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

import java.util.ArrayDeque;
import java.util.Deque;

@Mixin(value = CompositeRenderer.class, remap = false)
public final class MixinCompositeRenderer {

    @Shadow @Final
    private CompositePass compositePass;

    @Unique
    private final Deque<String> rdna4boost$subPassStack = new ArrayDeque<>();

    @Inject(method = "renderAll", at = @At("HEAD"))
    private void rdna4boost$compositeHead(CallbackInfo ci) {
        this.rdna4boost$subPassStack.clear();
        IrisPassProfiler.beginGpuPass("GPU:" + compositePass.name());
    }

    @WrapOperation(
        method = "renderAll",
        at = @At(value = "INVOKE", target = "Lnet/irisshaders/iris/gl/GLDebug;pushGroup(ILjava/lang/String;)V"),
        require = 0
    )
    private void rdna4boost$onPushGroup(int id, String name, Operation<Void> original) {
        original.call(id, name);
        if (name != null && !name.equalsIgnoreCase(this.compositePass.name())) {
            String key = "GPU:" + name;
            this.rdna4boost$subPassStack.push(key);
            IrisPassProfiler.beginGpuPass(key);
        }
    }

    @WrapOperation(
        method = "renderAll",
        at = @At(value = "INVOKE", target = "Lnet/irisshaders/iris/gl/GLDebug;popGroup()V"),
        require = 0
    )
    private void rdna4boost$onPopGroup(Operation<Void> original) {
        if (!this.rdna4boost$subPassStack.isEmpty()) {
            IrisPassProfiler.endGpuPass(this.rdna4boost$subPassStack.pop());
        }
        original.call();
    }

    @Inject(method = "renderAll", at = @At("RETURN"))
    private void rdna4boost$compositeTail(CallbackInfo ci) {
        while (!this.rdna4boost$subPassStack.isEmpty()) {
            IrisPassProfiler.endGpuPass(this.rdna4boost$subPassStack.pop());
        }
        IrisPassProfiler.endGpuPass("GPU:" + compositePass.name());
    }
}
