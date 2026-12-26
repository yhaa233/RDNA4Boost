package com.rdna4boost.api;

/**
 * SPI 4: Abstracts presentation hooks (GLFW swap / RenderPearl GlSurface.present / VulkanGpuSurface).
 */
public interface PresentAdapter {
    boolean tryPresentViaVulkanFg();
    void setPresenterVisible(boolean visible);
}
