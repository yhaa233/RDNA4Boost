package com.rdna4boost.api;

/**
 * SPI 2: Abstracts active rendering backend detection (Vulkan vs OpenGL),
 * MC 26.2+ PreferredGraphicsApi selection, and depth convention.
 */
public interface BackendRuntimeAdapter {
    ActiveBackend detectActiveBackend();
    String getDeviceNameFromMc();
    DepthMode getDepthMode();
    boolean supportsBackendSelection();
    BackendPreference getPreferredBackend();
    /** Applies preferred graphics API to MC options (takes effect after restart). Returns true if persisted. */
    boolean setPreferredBackend(BackendPreference preference);
}
