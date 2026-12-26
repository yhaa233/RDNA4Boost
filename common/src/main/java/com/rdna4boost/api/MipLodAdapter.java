package com.rdna4boost.api;

/**
 * SPI 5: Applies dynamic negative MIP LOD bias during low-res world rendering.
 */
public interface MipLodAdapter {
    void applyMipLodBias(float bias);
    default void resetMipLodBias() {
        applyMipLodBias(0.0f);
    }
}
