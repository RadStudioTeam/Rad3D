// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
package org.rad3d.android;

/** JNI facade for one shared-core document and one active drag handle. */
public final class NativeEngine implements AutoCloseable {
    static {
        System.loadLibrary("rad3d_android");
    }

    public static final int PHASE_DOWN = 1;
    public static final int PHASE_MOVE = 2;
    public static final int PHASE_UP = 3;
    public static final int PHASE_CANCEL = 4;

    public static final int STATUS_WAIT = 0;
    public static final int STATUS_PREVIEW = 1;
    public static final int STATUS_COMMIT = 2;
    public static final int STATUS_TAP = 3;
    public static final int STATUS_ABORT = 4;
    public static final int STATUS_UNCHANGED = 5;

    /** status, intent, snapped, source.u/v, target.u/v, then optional points. */
    public static final int HEADER = 7;

    private long handle;

    private NativeEngine(long handle) {
        this.handle = handle;
    }

    public static NativeEngine create() {
        long handle = nativeCreate();
        if (handle == 0) throw new IllegalStateException("native create failed");
        return new NativeEngine(handle);
    }

    /** M3 read-only shared hit/selection C ABI smoke probe; does not touch a document. */
    public static boolean selectionProbe() { return nativeSelectionProbe(); }

    /** M3 shared motion/edit/recognition/slot probe bits: motion=1, edit=2, recognition=4, slot=8. */
    public static int m3Probe() { return nativeM3Probe(); }

    /** M4 shared 3D selection/push-pull probe bit. */
    public static int m4Probe() { return nativeM4Probe(); }

    /** M2 read-scope probe: arbitrary-name straight sketch + untouched other sketch. */
    public static boolean readScopeProbe(String dir) { return nativeReadScopeProbe(dir); }

    /** M4 cross-platform .rad3d interchange: 0 create, 1 edit next plate stage, 2 verify, 3 resave. */
    public static String interop(int action, String input, String output) {
        return nativeInterop(action, input, output);
    }

    public static NativeEngine open(String path) {
        long handle = nativeOpen(path);
        if (handle == 0) throw new IllegalStateException("native open failed");
        return new NativeEngine(handle);
    }

    private long requireHandle() {
        if (handle == 0) throw new IllegalStateException("native engine is closed");
        return handle;
    }

    @Override
    public void close() {
        long owned = handle;
        handle = 0;
        if (owned != 0) nativeDestroy(owned);
    }

    public long revision() { return nativeRevision(requireHandle()); }
    public int bodyCount() { return nativeBodyCount(requireHandle()); }
    public double[] points() { return nativePoints(requireHandle()); }
    public int[] edgeEndpoints() { return nativeEdges(requireHandle()); }
    public int selectedEdge() { return nativeSelectedEdge(requireHandle()); }
    public String lastError() { return nativeLastError(requireHandle()); }
    public String sketchJson() { return nativeSketchJson(requireHandle()); }
    /** Read-only dependency graph snapshot in the shared C ABI JSON format. */
    public String dependencyJson() { return nativeDependencyJson(requireHandle()); }
    public String affectedFeaturesJson(int kind, int id) {
        return nativeAffectedFeaturesJson(requireHandle(), kind, id);
    }
    /** Numeric id of the sketch currently shown (0 when none). */
    public int sketchId() { return nativeSketchId(requireHandle()); }

    /** True when the active sketch is a read-only snapshot (referenced/constrained). */
    public boolean isReadOnly() { return nativeReadOnly(requireHandle()); }
    public String readOnlyReason() { return nativeReadOnlyReason(requireHandle()); }

    /** Select a straight sketch by id (editable if allowed, otherwise read-only). */
    public boolean selectSketch(int id) { return nativeSelectSketch(requireHandle(), id); }

    public boolean beginDrag(double x, double y, long timeUs, long pointerId,
                             double originX, double originY, double scale, double rotation) {
        return nativeBeginDrag(requireHandle(), x, y, timeUs, pointerId,
                originX, originY, scale, rotation);
    }

    public double[] feedDrag(long revision, int phase, long pointerId,
                             long[] times, double[] xs, double[] ys) {
        return nativeFeedDrag(requireHandle(), revision, phase, pointerId, times, xs, ys);
    }

    public double[] feedDrag(long revision, int phase, long pointerId,
                             long timeUs, double x, double y) {
        return feedDrag(revision, phase, pointerId, new long[]{timeUs},
                new double[]{x}, new double[]{y});
    }

    public void cancelDrag() {
        if (handle != 0) nativeCancelDrag(handle);
    }

    public boolean undo() { return nativeUndo(requireHandle()); }
    public boolean save(String path) { return nativeSave(requireHandle(), path); }

    private static native long nativeCreate();
    private static native boolean nativeSelectionProbe();
    private static native int nativeM3Probe();
    private static native int nativeM4Probe();
    private static native boolean nativeReadScopeProbe(String dir);
    private static native String nativeInterop(int action, String input, String output);
    private static native long nativeOpen(String path);
    private static native void nativeDestroy(long handle);
    private static native long nativeRevision(long handle);
    private static native int nativeBodyCount(long handle);
    private static native double[] nativePoints(long handle);
    private static native int[] nativeEdges(long handle);
    private static native int nativeSelectedEdge(long handle);
    private static native String nativeLastError(long handle);
    private static native String nativeSketchJson(long handle);
    private static native String nativeDependencyJson(long handle);
    private static native String nativeAffectedFeaturesJson(long handle, int kind, int id);
    private static native int nativeSketchId(long handle);
    private static native boolean nativeBeginDrag(long handle, double x, double y, long timeUs,
                                                  long pointerId, double originX, double originY,
                                                  double scale, double rotation);
    private static native double[] nativeFeedDrag(long handle, long revision, int phase,
                                                  long pointerId, long[] times,
                                                  double[] xs, double[] ys);
    private static native void nativeCancelDrag(long handle);
    private static native boolean nativeUndo(long handle);
    private static native boolean nativeReadOnly(long handle);
    private static native boolean nativeSelectSketch(long handle, int id);
    private static native String nativeReadOnlyReason(long handle);
    private static native boolean nativeSave(long handle, String path);
}
