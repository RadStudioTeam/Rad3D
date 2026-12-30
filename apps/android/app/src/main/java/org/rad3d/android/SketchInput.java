// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
package org.rad3d.android;

import android.view.MotionEvent;

/** Capture a single device, tool and contact, including batched historical samples. */
final class SketchInput {
    private int pointer, tool, device;
    private long downTime, lastTime;

    private static boolean isDirectTool(int toolType) {
        return toolType == MotionEvent.TOOL_TYPE_STYLUS ||
                toolType == MotionEvent.TOOL_TYPE_MOUSE;
    }

    boolean accept(MotionEvent event, SketchProjection map, SketchSession session) {
        if (!session.bound()) return false;
        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) {
            session.cancel();
            tool = event.getToolType(0);
            if (event.getPointerCount() != 1 || !isDirectTool(tool)) {
                session.feedback("仅触笔或鼠标可编辑；手指不写入图元");
                return false;
            }
            pointer = event.getPointerId(0);
            device = event.getDeviceId();
            downTime = event.getDownTime();
            lastTime = event.getEventTime();
            return session.begin(map, event.getX(), event.getY(), lastTime * 1000L, pointer);
        }
        if (!session.active) return false;
        boolean up = action == MotionEvent.ACTION_UP;
        if ((!up && action != MotionEvent.ACTION_MOVE) || (event.getFlags() & MotionEvent.FLAG_CANCELED) != 0
                || event.getPointerCount() != 1 || event.getPointerId(0) != pointer
                || event.getToolType(0) != tool || event.getDeviceId() != device
                || event.getDownTime() != downTime) {
            session.cancel();
            return true;
        }
        int history = event.getHistorySize();
        int count = history + (up ? 0 : 1);
        if (count > 0) {
            long[] times = new long[count];
            double[] xs = new double[count], ys = new double[count];
            for (int i = 0; i < count; i++) {
                long t = i < history ? event.getHistoricalEventTime(i) : event.getEventTime();
                if (t < lastTime || t > event.getEventTime()) {
                    session.cancel();
                    return true;
                }
                lastTime = t;
                times[i] = t * 1000L;
                xs[i] = map.logical(i < history ? event.getHistoricalX(i) : event.getX());
                ys[i] = map.logical(i < history ? event.getHistoricalY(i) : event.getY());
            }
            session.feed(map, pointer, times, xs, ys, false);
        }
        if (up) {
            if (event.getEventTime() < lastTime) session.cancel();
            else session.feed(map, pointer, new long[]{event.getEventTime() * 1000L},
                    new double[]{map.logical(event.getX())}, new double[]{map.logical(event.getY())}, true);
        }
        return true;
    }
}
