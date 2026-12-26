package com.rdna4boost.core;

import java.util.ArrayDeque;
import java.util.Deque;
import java.util.Iterator;
import java.util.function.Consumer;

/**
 * Multi-slot frame-delayed resource destruction queue.
 * Ensures rapid window resizes or FSR quality mode toggles never overwrite
 * a single pending slot and prematurely free an in-flight GPU RenderTarget.
 */
public final class DeferredDestroyQueue<T> {
    private static final class Entry<T> {
        final T resource;
        int framesRemaining;

        Entry(T resource, int delayFrames) {
            this.resource = resource;
            this.framesRemaining = Math.max(1, delayFrames);
        }
    }

    private final Deque<Entry<T>> queue = new ArrayDeque<>();
    private final Consumer<T> destroyer;

    public DeferredDestroyQueue(Consumer<T> destroyer) {
        this.destroyer = destroyer;
    }

    public void enqueue(T resource, int delayFrames) {
        if (resource != null) {
            queue.addLast(new Entry<>(resource, delayFrames));
        }
    }

    public void tick() {
        if (queue.isEmpty()) return;
        Iterator<Entry<T>> it = queue.iterator();
        while (it.hasNext()) {
            Entry<T> e = it.next();
            if (--e.framesRemaining <= 0) {
                it.remove();
                safeDestroy(e.resource);
            }
        }
    }

    public void flushAll() {
        while (!queue.isEmpty()) {
            Entry<T> e = queue.pollFirst();
            if (e != null) safeDestroy(e.resource);
        }
    }

    private void safeDestroy(T resource) {
        try {
            destroyer.accept(resource);
        } catch (Throwable ignored) {}
    }
}
