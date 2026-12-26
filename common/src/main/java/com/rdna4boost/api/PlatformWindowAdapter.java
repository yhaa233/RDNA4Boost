package com.rdna4boost.api;

/**
 * SPI 1: Abstracts GLFW vs SDL3 window handle, framebuffer dimensions, and client world state.
 */
public interface PlatformWindowAdapter {
    long getWin32Hwnd();
    int getFramebufferWidth();
    int getFramebufferHeight();
    boolean isVsyncEnabled();
    boolean isInWorld();
}
