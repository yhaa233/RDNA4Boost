package com.rdna4boost.api;

/**
 * Optional hardware GPU timestamp query callbacks (implemented by OpenGL versions using GL_TIMESTAMP).
 */
public interface GpuTimerHooks {
    void genQueries(int[] queries);
    void queryTimestamp(int queryId);
    boolean isResultAvailable(int queryId);
    long getQueryResultUi64(int queryId);
}
