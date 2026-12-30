// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
package org.rad3d.android;

import android.content.Context;
import android.graphics.Canvas;
import android.view.MotionEvent;
import android.view.View;

final class SketchView extends View {
    interface Listener {
        void onFeedback(String message);
    }

    final SketchSession session = new SketchSession();
    private final SketchInput input = new SketchInput();
    private final SketchRenderer renderer;
    SketchProjection map;

    SketchView(Context context) {
        super(context);
        setFocusable(true);
        float density = getResources().getDisplayMetrics().density;
        renderer = new SketchRenderer(density);
        map = new SketchProjection(0, 0, density);
    }

    void setListener(Listener listener) { session.listener = listener; }
    void setEngine(NativeEngine engine) { session.bind(engine); invalidate(); }
    void refreshDocument() { session.refresh(); invalidate(); }
    void cancelActiveDrag() { session.cancel(); invalidate(); }

    @Override
    protected void onSizeChanged(int width, int height, int oldWidth, int oldHeight) {
        super.onSizeChanged(width, height, oldWidth, oldHeight);
        cancelActiveDrag();
        map = new SketchProjection(width, height, getResources().getDisplayMetrics().density);
    }

    @Override
    protected void onDetachedFromWindow() {
        cancelActiveDrag();
        super.onDetachedFromWindow();
    }

    @Override
    protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        renderer.draw(canvas, map, session);
    }

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        boolean handled = input.accept(event, map, session);
        invalidate();
        return handled;
    }
}
