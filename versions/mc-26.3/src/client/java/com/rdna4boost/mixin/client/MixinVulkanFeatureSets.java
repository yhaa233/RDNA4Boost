package com.rdna4boost.mixin.client;

import com.mojang.renderpearl.backend.vulkan.VulkanFeatureSets;
import com.mojang.renderpearl.backend.vulkan.init.FeatureSet;
import com.mojang.renderpearl.backend.vulkan.init.VulkanFeature;
import com.mojang.renderpearl.backend.vulkan.init.VulkanPNextStruct;
import com.rdna4boost.Rdna4BoostClient;
import org.lwjgl.vulkan.VkPhysicalDeviceAntiLagFeaturesAMD;
import org.lwjgl.vulkan.VkPhysicalDeviceCooperativeMatrixFeaturesKHR;
import org.lwjgl.vulkan.VkPhysicalDeviceVulkan11Features;
import org.lwjgl.vulkan.VkPhysicalDeviceVulkan12Features;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfoReturnable;

import java.util.LinkedHashSet;
import java.util.Set;

@Mixin(value = VulkanFeatureSets.class, remap = false)
public final class MixinVulkanFeatureSets {
    private static final VulkanPNextStruct RDNA4_V11 = new VulkanPNextStruct(VkPhysicalDeviceVulkan11Features.class);
    private static final VulkanPNextStruct RDNA4_V12 = new VulkanPNextStruct(VkPhysicalDeviceVulkan12Features.class);

    private static final FeatureSet RDNA4_ANTI_LAG = new FeatureSet(
        "rdna4boost_amd_anti_lag",
        Set.of("VK_AMD_anti_lag"),
        Set.of(new VulkanFeature(new VulkanPNextStruct(VkPhysicalDeviceAntiLagFeaturesAMD.class), "antiLag"))
    );
    private static final FeatureSet RDNA4_COOP_MATRIX = new FeatureSet(
        "rdna4boost_coop_matrix",
        Set.of("VK_KHR_cooperative_matrix"),
        Set.of(new VulkanFeature(new VulkanPNextStruct(VkPhysicalDeviceCooperativeMatrixFeaturesKHR.class), "cooperativeMatrix"))
    );
    private static final FeatureSet RDNA4_FP16_INT8 = new FeatureSet(
        "rdna4boost_fp16_int8",
        Set.of("VK_KHR_shader_float16_int8"),
        Set.of(new VulkanFeature(RDNA4_V12, "shaderFloat16"), new VulkanFeature(RDNA4_V12, "shaderInt8"))
    );
    private static final FeatureSet RDNA4_16BIT_STORAGE = new FeatureSet(
        "rdna4boost_16bit_storage",
        Set.of("VK_KHR_16bit_storage"),
        Set.of(new VulkanFeature(RDNA4_V11, "storageBuffer16BitAccess"))
    );
    private static final FeatureSet RDNA4_8BIT_STORAGE = new FeatureSet(
        "rdna4boost_8bit_storage",
        Set.of("VK_KHR_8bit_storage"),
        Set.of(new VulkanFeature(RDNA4_V12, "storageBuffer8BitAccess"),
            new VulkanFeature(RDNA4_V12, "uniformAndStorageBuffer8BitAccess"))
    );
    private static final FeatureSet RDNA4_SUBGROUP_EXT = new FeatureSet(
        "rdna4boost_subgroup_extended_types",
        Set.of("VK_KHR_shader_subgroup_extended_types"),
        Set.of(new VulkanFeature(RDNA4_V12, "shaderSubgroupExtendedTypes"))
    );
    private static final FeatureSet RDNA4_CORE_PROPS = new FeatureSet(
        "rdna4boost_amd_shader_core_props",
        Set.of("VK_AMD_shader_core_properties", "VK_AMD_shader_core_properties2"),
        Set.of()
    );
    private static final FeatureSet RDNA4_MEMORY_BUDGET = new FeatureSet(
        "rdna4boost_memory_budget",
        Set.of("VK_EXT_memory_budget"),
        Set.of()
    );
    private static final FeatureSet RDNA4_COHERENT_MEM = new FeatureSet(
        "rdna4boost_amd_coherent_mem",
        Set.of("VK_AMD_device_coherent_memory"),
        Set.of()
    );

    @Inject(method = "optionalFeatureSets", at = @At("RETURN"), cancellable = true)
    private static void rdna4boost$injectAmdExtensions(CallbackInfoReturnable<Set<FeatureSet>> cir) {
        Set<FeatureSet> merged = new LinkedHashSet<>(cir.getReturnValue());
        merged.add(RDNA4_ANTI_LAG);
        merged.add(RDNA4_COOP_MATRIX);
        merged.add(RDNA4_FP16_INT8);
        merged.add(RDNA4_16BIT_STORAGE);
        merged.add(RDNA4_8BIT_STORAGE);
        merged.add(RDNA4_SUBGROUP_EXT);
        merged.add(RDNA4_CORE_PROPS);
        merged.add(RDNA4_MEMORY_BUDGET);
        merged.add(RDNA4_COHERENT_MEM);
        cir.setReturnValue(merged);
        Rdna4BoostClient.LOGGER.info("[RDNA4Boost] Injected AMD RDNA 4 + FSR 4 + Anti-Lag 2 optional Vulkan extensions into RenderPearl.");
    }
}
