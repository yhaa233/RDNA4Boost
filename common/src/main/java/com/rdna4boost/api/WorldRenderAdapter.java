package com.rdna4boost.api;

/**
 * SPI 3: Version-specific world render lifecycle hooks (low-res target lifecycle & idle teardown).
 */
public interface WorldRenderAdapter {
    void requestReset();
    void suspendIdle();
    void shutdown();
    boolean isLastFrameRanFsr4();
    int getLastDispatchRc();
}
