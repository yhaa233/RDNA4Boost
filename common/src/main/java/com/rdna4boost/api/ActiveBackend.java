package com.rdna4boost.api;

public enum ActiveBackend {
    UNKNOWN("Detecting..."),
    VULKAN_DIRECT("Vulkan (AMD Direct)"),
    OPENGL_INTEROP("OpenGL <-> Vulkan Interop");

    public final String label;

    ActiveBackend(String label) {
        this.label = label;
    }
}
