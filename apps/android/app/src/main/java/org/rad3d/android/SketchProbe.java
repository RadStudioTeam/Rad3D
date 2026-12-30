// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
package org.rad3d.android;

import android.view.InputDevice;
import android.view.MotionEvent;

final class SketchProbe {
    private static MotionEvent stylusEvent(long downTime, long eventTime, int action,
                                            float x, float y) {
        return event(downTime, eventTime, action, x, y, 0, MotionEvent.TOOL_TYPE_STYLUS, 0);
    }

    private static MotionEvent event(long downTime, long eventTime, int action, float x, float y,
                                     int pointer, int tool, int flags) {
        MotionEvent.PointerProperties[] properties = new MotionEvent.PointerProperties[1];
        properties[0] = new MotionEvent.PointerProperties();
        properties[0].id = pointer;
        properties[0].toolType = tool;
        MotionEvent.PointerCoords[] coords = new MotionEvent.PointerCoords[1];
        coords[0] = new MotionEvent.PointerCoords();
        coords[0].x = x;
        coords[0].y = y;
        coords[0].pressure = 1f;
        coords[0].size = 1f;
        return MotionEvent.obtain(downTime, eventTime, action, 1, properties, coords,
                0, 0, 1f, 1f, 0, 0, InputDevice.SOURCE_STYLUS, flags);
    }

    /**
     * Injects stylus-typed MotionEvents through this View's public touch path.
     * It exercises the real adapter and C ABI without requiring a stylus on
     * the emulator. It is not a hardware latency or real-pen claim.
     */
    static String run(SketchView view, NativeEngine engine) {
        if (engine == null) return "FAIL ui no engine\n";
        view.refreshDocument();
        SketchSession state = view.session;
        SketchProjection map = view.map;
        long initial = engine.revision();
        if (!verifyCancellation(view, engine) || initial != engine.revision())
            return "FAIL ui cancellation\n";
        long base = android.os.SystemClock.uptimeMillis();
        long downTime = base;
        MotionEvent down = stylusEvent(downTime, base, MotionEvent.ACTION_DOWN,
                map.screenX(20), map.screenY(0));
        long t0 = System.nanoTime();
        boolean downHandled = view.dispatchTouchEvent(down);
        long downUs = (System.nanoTime() - t0) / 1000;
        down.recycle();
        if (!downHandled || !state.active) return "FAIL ui stylus down not captured\n";

        // addBatch appends a newer sample and shifts the prior sample into
        // history. Create the older sample first, then append the tip sample.
        MotionEvent move = stylusEvent(downTime, base + 10, MotionEvent.ACTION_MOVE,
                map.screenX(25), map.screenY(11));
        move.addBatch(base + 20, map.screenX(25.6), map.screenY(11.8), 1f, 1f, 0);
        long t1 = System.nanoTime();
        view.dispatchTouchEvent(move);
        long moveUs = (System.nanoTime() - t1) / 1000;
        boolean previewSeen = !state.snapped ? false :
                Math.abs(state.targetU - 25) <= 1e-6 && Math.abs(state.targetV - 12) <= 1e-6;
        move.recycle();
        if (state.lastStatus != NativeEngine.STATUS_PREVIEW || !previewSeen)
            return "FAIL ui stylus preview status=" + state.lastStatus + " snapped=" + state.snapped + "\n";
        long previewRevision = engine.revision();

        MotionEvent up = stylusEvent(downTime, base + 30, MotionEvent.ACTION_UP,
                map.screenX(20.2), map.screenY(0.4));
        long t2 = System.nanoTime();
        view.dispatchTouchEvent(up);
        long upUs = (System.nanoTime() - t2) / 1000;
        up.recycle();
        long finalRevision = engine.revision();
        double[] p = state.committed;
        boolean geometry = p.length == 10 &&
                Math.abs(p[2] - 25) <= 1e-6 && Math.abs(p[3] - 12) <= 1e-6;
        String summary = "ui stylus=1 history=1 cancel=1 pointer=1 transform=1 status=" + state.lastStatus +
                " revision=" + previewRevision + "->" + finalRevision +
                " geometry=" + (geometry ? "ok" : "bad") +
                " down_us=" + downUs + " move_us=" + moveUs + " up_us=" + upUs;
        if (state.lastStatus != NativeEngine.STATUS_COMMIT || previewRevision != initial || finalRevision != initial + 1 ||
                !geometry)
            return "FAIL " + summary + "\n";
        return "PASS " + summary + "\n";
    }

    static String cycle(SketchView view, NativeEngine engine, java.util.function.BooleanSupplier next) {
        int start = engine.sketchId();
        boolean startReadOnly = engine.isReadOnly();
        boolean first = next.getAsBoolean();
        int mid = engine.sketchId();
        boolean midReadOnly = engine.isReadOnly();
        String reason = engine.readOnlyReason();
        long revision = engine.revision();
        send(view, stylusEvent(1, 1, MotionEvent.ACTION_DOWN, view.map.screenX(20), view.map.screenY(0)));
        boolean blocked = !view.session.active && revision == engine.revision();
        send(view, stylusEvent(1, 2, MotionEvent.ACTION_CANCEL, 0, 0));
        boolean second = next.getAsBoolean();
        int back = engine.sketchId();
        boolean backReadOnly = engine.isReadOnly();
        boolean pass = blocked && first && second && start != mid && back == start &&
                !startReadOnly && midReadOnly && !backReadOnly && !reason.isEmpty();
        return (pass ? "PASS" : "FAIL") + " ui-sketch-cycle start=" + start +
                " mid=" + mid + " back=" + back + " midReadOnly=" +
                (midReadOnly ? 1 : 0) + " reason=" + reason + "\n";
    }

    private static void send(SketchView view, MotionEvent event) {
        try { view.dispatchTouchEvent(event); }
        finally { event.recycle(); }
    }

    private static boolean verifyCancellation(SketchView view, NativeEngine engine) {
        long base = android.os.SystemClock.uptimeMillis();
        SketchProjection map = view.map;
        float x = map.screenX(20), y = map.screenY(0);
        double[] initial = engine.points();
        send(view, event(base, base, MotionEvent.ACTION_DOWN, x, y, 0, MotionEvent.TOOL_TYPE_FINGER, 0));
        if (view.session.active) return false;
        for (int i = 0; i < 9; i++) {
            base += 40;
            send(view, stylusEvent(base, base, MotionEvent.ACTION_DOWN, x, y));
            send(view, stylusEvent(base, base + 10, MotionEvent.ACTION_MOVE, map.screenX(25), map.screenY(12)));
            if (!view.session.active || view.session.preview == null) return false;
            if (i == 0) {
                send(view, stylusEvent(base, base + 20, MotionEvent.ACTION_CANCEL, x, y));
            } else if (i == 1) {
                send(view, event(base, base + 20, MotionEvent.ACTION_UP, x, y, 0,
                        MotionEvent.TOOL_TYPE_STYLUS, MotionEvent.FLAG_CANCELED));
            } else if (i == 2) {
                send(view, event(base, base + 20, MotionEvent.ACTION_MOVE, x, y, 1,
                        MotionEvent.TOOL_TYPE_STYLUS, 0));
            } else if (i == 3) {
                send(view, event(base, base + 20, MotionEvent.ACTION_UP, x, y, 0,
                        MotionEvent.TOOL_TYPE_FINGER, 0));
            } else if (i == 4) {
                view.onSizeChanged(view.getWidth() + 1, view.getHeight(), view.getWidth(), view.getHeight());
                view.onSizeChanged(view.getWidth(), view.getHeight(), view.getWidth() + 1, view.getHeight());
            } else if (i == 5) {
                view.setEngine(engine);
            } else if (i == 6) {
                send(view, stylusEvent(base, base + 5, MotionEvent.ACTION_UP, x, y));
            } else if (i == 7) {
                // The tip is valid. Only reading the older historical point exposes the reversal.
                MotionEvent move = stylusEvent(base, base + 5, MotionEvent.ACTION_MOVE, x, y);
                move.addBatch(base + 20, x, y, 1f, 1f, 0);
                if (move.getHistorySize() != 1) {
                    move.recycle();
                    return false;
                }
                send(view, move);
            } else {
                MotionEvent.PointerProperties a = new MotionEvent.PointerProperties();
                a.id = 0;
                a.toolType = MotionEvent.TOOL_TYPE_STYLUS;
                MotionEvent.PointerProperties b = new MotionEvent.PointerProperties();
                b.id = 1;
                b.toolType = MotionEvent.TOOL_TYPE_FINGER;
                send(view, MotionEvent.obtain(base, base + 20, MotionEvent.ACTION_POINTER_DOWN |
                        (1 << MotionEvent.ACTION_POINTER_INDEX_SHIFT), 2,
                        new MotionEvent.PointerProperties[]{a, b},
                        new MotionEvent.PointerCoords[]{new MotionEvent.PointerCoords(), new MotionEvent.PointerCoords()},
                        0, 0, 1, 1, 0, 0, InputDevice.SOURCE_STYLUS, 0));
            }
            if (view.session.active || view.session.preview != null) return false;
            send(view, stylusEvent(base, base + 30, MotionEvent.ACTION_UP, x, y));
            if (!java.util.Arrays.equals(engine.points(), initial)) return false;
        }
        return true;
    }
}
