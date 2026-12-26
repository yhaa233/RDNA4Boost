package com.rdna4boost.api;

public enum BackendPreference {
    DEFAULT("auto", "Auto (MC Default)"),
    VULKAN("vulkan", "Vulkan (Native)"),
    OPENGL("opengl", "OpenGL (Interop)");

    public final String cliName;
    public final String displayName;

    BackendPreference(String cliName, String displayName) {
        this.cliName = cliName;
        this.displayName = displayName;
    }

    public static BackendPreference fromString(String s) {
        if (s == null) return null;
        return switch (s.trim().toLowerCase()) {
            case "auto", "default" -> DEFAULT;
            case "vulkan", "vk" -> VULKAN;
            case "opengl", "gl" -> OPENGL;
            default -> null;
        };
    }
}
