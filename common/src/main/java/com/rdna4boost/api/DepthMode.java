package com.rdna4boost.api;

/**
 * Clip-space and depth buffer convention matching native Rdna4DepthMode.
 */
public enum DepthMode {
    /** MC 1.21 - 26.1.2 OpenGL: depth [0..1] (near=0, far=1), NDC Z [-1..1] */
    GL_NEG1_TO_1(0),
    /** Standard [0..1] (glClipControl ZERO_TO_ONE, near=0, far=1) */
    ZERO_TO_ONE(1),
    /** MC 26.2 - 26.4 Vulkan & RenderPearl OpenGL: Reversed-Z [1..0] (near=1, far=0) */
    REVERSED_Z(2);

    public final int nativeValue;

    DepthMode(int nativeValue) {
        this.nativeValue = nativeValue;
    }
}
