package com.rdna4boost.backend;

/**
 * Duck interface mixed into package-private {@code com.mojang.renderpearl.backend.opengl.GlTexture}.
 */
public interface Rdna4GlTextureAccess {
    int rdna4boost$glId();
    boolean rdna4boost$isClosed();
}
