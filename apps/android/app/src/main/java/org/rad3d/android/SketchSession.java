// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
package org.rad3d.android;

import java.util.Arrays;

/** Owns the drag transaction. Only the shared engine decides geometry and commit. */
final class SketchSession {
    private NativeEngine engine;
    SketchView.Listener listener;
    private long revision;
    private int sketch;
    private SketchProjection transform;
    int selected;
    double[] committed = new double[0];
    double[] preview;
    int[] edges = new int[0];
    boolean snapped;
    double targetU, targetV;
    boolean active;

    int lastStatus = NativeEngine.STATUS_WAIT;

    boolean bound() { return engine != null; }

    void bind(NativeEngine next) {
        cancel();
        engine = next;
        refresh();
    }

    void refresh() {
        cancel();
        lastStatus = NativeEngine.STATUS_WAIT;
        committed = bound() ? engine.points() : new double[0];
        edges = bound() ? engine.edgeEndpoints() : new int[0];
        selected = bound() ? engine.selectedEdge() : -1;
    }

    void cancel() {
        if (active) engine.cancelDrag();
        active = false;
        preview = null;
        snapped = false;
        lastStatus = NativeEngine.STATUS_ABORT;
    }

    boolean begin(SketchProjection map, float x, float y, long time, int pointer) {
        cancel();
        if (!bound() || !map.valid) return false;
        if (engine.isReadOnly()) {
            feedback(engine.readOnlyReason().isEmpty()
                    ? "只读快照；Android 首版不编辑，文件不会被改写" : engine.readOnlyReason());
            return true;
        }
        transform = map;
        revision = engine.revision();
        sketch = engine.sketchId();
        active = engine.beginDrag(map.logical(x), map.logical(y), time, pointer,
                map.originX, map.originY, map.unitsPerMm, 0.0);
        if (!active) return false;
        lastStatus = NativeEngine.STATUS_WAIT;
        feedback("拖动已选直线端点 · 抬起提交，取消不写");
        return true;
    }

    void feed(SketchProjection map, int pointer, long[] times, double[] xs, double[] ys, boolean up) {
        if (!active) return;
        if (transform != map || revision != engine.revision() || sketch != engine.sketchId()
                || engine.isReadOnly()) {
            refresh();
            lastStatus = NativeEngine.STATUS_ABORT;
            return;
        }
        double[] frame = engine.feedDrag(revision, up ? NativeEngine.PHASE_UP : NativeEngine.PHASE_MOVE,
                pointer, times, xs, ys);
        applyFrame(frame, up);
    }

    void feedback(String message) {
        if (listener != null) listener.onFeedback(message);
    }

    private double[] coordinates(double[] frame) {
        if (frame == null || frame.length <= NativeEngine.HEADER) return null;
        return Arrays.copyOfRange(frame, NativeEngine.HEADER, frame.length);
    }

    private void applyFrame(double[] frame, boolean finished) {
        if (frame == null) {
            preview = null;
            snapped = false;
            active = false;
            feedback("内核拒绝输入: " + (engine == null ? "no engine" : engine.lastError()));
            lastStatus = NativeEngine.STATUS_ABORT;
            engine.cancelDrag();
            return;
        }
        int status = (int) Math.round(frame[0]);
        lastStatus = status;
        if (status == NativeEngine.STATUS_PREVIEW) {
            preview = coordinates(frame);
            snapped = Math.round(frame[2]) != 0;
            targetU = frame[5];
            targetV = frame[6];
            feedback(snapped
                    ? String.format(java.util.Locale.US, "吸附 (%.2f, %.2f) mm", targetU, targetV)
                    : "端点预览");
        } else if (status == NativeEngine.STATUS_COMMIT) {
            preview = null;
            snapped = false;
            committed = engine.points();
            feedback("已提交 · revision " + (engine == null ? "?" : engine.revision()));
        } else {
            preview = null;
            snapped = false;
            if (status == NativeEngine.STATUS_ABORT) {
                feedback(engine != null && !engine.lastError().isEmpty()
                        ? "已取消 / 输入失效: " + engine.lastError()
                        : "已取消或输入失效");
            } else if (status == NativeEngine.STATUS_TAP) {
                feedback("轻点");
            } else if (status == NativeEngine.STATUS_UNCHANGED) {
                feedback("几何无变化");
            }
        }
        if (finished || status == NativeEngine.STATUS_ABORT || status == NativeEngine.STATUS_COMMIT) {
            active = false;
            selected = engine.selectedEdge();
        }
    }
}
