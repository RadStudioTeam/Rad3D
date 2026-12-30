// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
package org.rad3d.android;

import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;

final class SketchRenderer {
    private final float density;
    private final Paint linePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint selectedPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint gridPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint pointPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint snapPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);

    SketchRenderer(float density) {
        this.density = density;
        linePaint.setStyle(Paint.Style.STROKE);
        linePaint.setStrokeWidth(dp(2f));
        linePaint.setColor(Color.rgb(120, 190, 230));
        selectedPaint.setStyle(Paint.Style.STROKE);
        selectedPaint.setStrokeWidth(dp(3f));
        selectedPaint.setColor(Color.rgb(255, 165, 64));
        gridPaint.setStyle(Paint.Style.STROKE);
        gridPaint.setStrokeWidth(dp(0.5f));
        gridPaint.setColor(Color.rgb(39, 44, 52));
        pointPaint.setStyle(Paint.Style.FILL);
        pointPaint.setColor(Color.rgb(220, 226, 235));
        snapPaint.setStyle(Paint.Style.STROKE);
        snapPaint.setStrokeWidth(dp(2f));
        snapPaint.setColor(Color.rgb(80, 220, 130));
        textPaint.setColor(Color.rgb(195, 203, 214));
        textPaint.setTextSize(dp(12f));
    }

    private float dp(float value) {
        return value * density;
    }

    void draw(Canvas canvas, SketchProjection map, SketchSession state) {
        canvas.drawColor(Color.rgb(15, 18, 23));
        if (!map.valid || !state.bound()) return;
        double[] preview = state.preview;
        double[] committed = state.committed;
        int[] edges = state.edges;
        // 5 mm grid is only a visual reference; snapping is computed in C++.
        for (int u = 0; u <= 40; u += 5) {
            float x = map.screenX(u);
            canvas.drawLine(x, map.screenY(25), x, map.screenY(-5), gridPaint);
        }
        for (int v = -5; v <= 25; v += 5) {
            float y = map.screenY(v);
            canvas.drawLine(map.screenX(-2), y, map.screenX(36), y, gridPaint);
        }

        double[] geometry = preview != null ? preview : committed;
        int selected = state.selected;
        for (int i = 0; i + 1 < edges.length; i += 2) {
            int a = edges[i];
            int b = edges[i + 1];
            if (a * 2 + 1 >= geometry.length || b * 2 + 1 >= geometry.length) continue;
            Paint paint = (i / 2 == selected) ? selectedPaint : linePaint;
            canvas.drawLine(map.screenX(geometry[a * 2]), map.screenY(geometry[a * 2 + 1]),
                    map.screenX(geometry[b * 2]), map.screenY(geometry[b * 2 + 1]), paint);
        }
        for (int i = 0; i + 1 < geometry.length; i += 2) {
            canvas.drawCircle(map.screenX(geometry[i]), map.screenY(geometry[i + 1]),
                    dp(preview != null ? 3f : 2.5f), pointPaint);
        }
        if (state.snapped) {
            float x = map.screenX(state.targetU);
            float y = map.screenY(state.targetV);
            canvas.drawCircle(x, y, dp(9f), snapPaint);
            canvas.drawLine(x - dp(13f), y, x + dp(13f), y, snapPaint);
            canvas.drawLine(x, y - dp(13f), x, y + dp(13f), snapPaint);
        }
        canvas.drawText(preview != null ? "preview · 未提交" : "committed", dp(10f), dp(18f),
                textPaint);
    }

}
