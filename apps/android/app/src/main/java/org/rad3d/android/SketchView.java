package org.rad3d.android;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;

import java.util.Arrays;

/**
 * Minimal Android 2D canvas. It only converts MotionEvent samples to logical
 * coordinates and paints feedback; hit testing, snapping and preview geometry
 * come from the shared C++ interaction layer through NativeEngine.
 */
final class SketchView extends View {
    interface Listener {
        void onFeedback(String message);
    }

    private NativeEngine engine;
    private Listener listener;
    private final Paint linePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint selectedPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint gridPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint pointPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint snapPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);

    private float density = 1f;
    private float unitsPerMm = 5f;
    private float originX = 24f;
    private float originY = 200f;
    private double[] committed = new double[0];
    private double[] preview;
    private int[] edges = new int[0];
    private boolean snapped;
    private double targetU, targetV;
    private boolean active;
    private int activePointerId = -1;
    private int lastStatus = NativeEngine.STATUS_WAIT;

    SketchView(Context context) {
        super(context);
        setFocusable(true);
        density = getResources().getDisplayMetrics().density;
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

    void setListener(Listener listener) {
        this.listener = listener;
    }

    void setEngine(NativeEngine engine) {
        this.engine = engine;
        active = false;
        activePointerId = -1;
        preview = null;
        snapped = false;
        lastStatus = NativeEngine.STATUS_WAIT;
        refresh();
    }

    private void refresh() {
        if (engine == null) {
            committed = new double[0];
            edges = new int[0];
        } else {
            committed = engine.points();
            edges = engine.edgeEndpoints();
        }
        invalidate();
    }

    double[] committedPoints() {
        return committed;
    }

    int lastStatus() {
        return lastStatus;
    }

    long documentRevision() {
        return engine == null ? 0 : engine.revision();
    }

    void clearPreview() {
        preview = null;
        snapped = false;
        lastStatus = NativeEngine.STATUS_WAIT;
        invalidate();
    }

    void refreshDocument() {
        preview = null;
        snapped = false;
        lastStatus = NativeEngine.STATUS_WAIT;
        refresh();
    }

    void cancelActiveDrag() {
        if (engine != null && active) engine.cancelDrag();
        active = false;
        activePointerId = -1;
        preview = null;
        snapped = false;
        lastStatus = NativeEngine.STATUS_ABORT;
        invalidate();
    }

    @Override
    protected void onSizeChanged(int width, int height, int oldWidth, int oldHeight) {
        super.onSizeChanged(width, height, oldWidth, oldHeight);
        updateTransform();
    }

    private void updateTransform() {
        float w = getWidth() / density;
        float h = getHeight() / density;
        if (w < 1f || h < 1f) return;
        unitsPerMm = Math.max(1f, Math.min(10f,
                Math.min((w - 48f) / 34f, (h - 48f) / 22f)));
        originX = Math.max(24f, (w - 32f * unitsPerMm) / 2f);
        originY = (h + 20f * unitsPerMm) / 2f;
    }

    private float screenX(double u) {
        return (float) ((originX + u * unitsPerMm) * density);
    }

    private float screenY(double v) {
        return (float) ((originY - v * unitsPerMm) * density);
    }

    private double logicalX(float pixel) {
        return pixel / density;
    }

    private double logicalY(float pixel) {
        return pixel / density;
    }

    @Override
    protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        canvas.drawColor(Color.rgb(15, 18, 23));
        if (engine == null) return;

        // 5 mm grid is only a visual reference; snapping is computed in C++.
        for (int u = 0; u <= 40; u += 5) {
            float x = screenX(u);
            canvas.drawLine(x, screenY(25), x, screenY(-5), gridPaint);
        }
        for (int v = -5; v <= 25; v += 5) {
            float y = screenY(v);
            canvas.drawLine(screenX(-2), y, screenX(36), y, gridPaint);
        }

        double[] geometry = preview != null ? preview : committed;
        int selected = engine.selectedEdge();
        for (int i = 0; i + 1 < edges.length; i += 2) {
            int a = edges[i];
            int b = edges[i + 1];
            if (a * 2 + 1 >= geometry.length || b * 2 + 1 >= geometry.length) continue;
            Paint paint = (i / 2 == selected) ? selectedPaint : linePaint;
            canvas.drawLine(screenX(geometry[a * 2]), screenY(geometry[a * 2 + 1]),
                    screenX(geometry[b * 2]), screenY(geometry[b * 2 + 1]), paint);
        }
        for (int i = 0; i + 1 < geometry.length; i += 2) {
            canvas.drawCircle(screenX(geometry[i]), screenY(geometry[i + 1]),
                    dp(preview != null ? 3f : 2.5f), pointPaint);
        }
        if (snapped) {
            float x = screenX(targetU);
            float y = screenY(targetV);
            canvas.drawCircle(x, y, dp(9f), snapPaint);
            canvas.drawLine(x - dp(13f), y, x + dp(13f), y, snapPaint);
            canvas.drawLine(x, y - dp(13f), x, y + dp(13f), snapPaint);
        }
        canvas.drawText(preview != null ? "preview · 未提交" : "committed", dp(10f), dp(18f),
                textPaint);
    }

    private static boolean isDirectTool(int toolType) {
        return toolType == MotionEvent.TOOL_TYPE_STYLUS ||
                toolType == MotionEvent.TOOL_TYPE_MOUSE;
    }

    private void feedback(String message) {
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
            invalidate();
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
            if (engine != null) committed = engine.points();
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
        if (finished) {
            active = false;
            activePointerId = -1;
        }
        invalidate();
    }

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        if (engine == null) return false;
        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) {
            if (engine.isReadOnly()) {
                feedback(engine.readOnlyReason().isEmpty()
                        ? "只读快照；Android 首版不编辑，文件不会被改写" : engine.readOnlyReason());
                return true;
            }
            if (event.getPointerCount() != 1 || !isDirectTool(event.getToolType(0))) {
                feedback("仅触笔或鼠标可编辑；手指不写入图元");
                return false;
            }
            if (active) cancelActiveDrag();
            activePointerId = event.getPointerId(0);
            boolean started = engine.beginDrag(
                    logicalX(event.getX(0)), logicalY(event.getY(0)),
                    event.getEventTime() * 1000L, activePointerId,
                    originX, originY, unitsPerMm, 0.0);
            if (!started) return false;
            active = true;
            preview = null;
            snapped = false;
            lastStatus = NativeEngine.STATUS_WAIT;
            feedback("拖动已选直线端点 · 抬起提交，取消不写");
            invalidate();
            return true;
        }
        if (action == MotionEvent.ACTION_POINTER_DOWN) {
            if (active) cancelActiveDrag();
            return true;
        }
        if (!active) return super.onTouchEvent(event);
        if (action == MotionEvent.ACTION_CANCEL) {
            cancelActiveDrag();
            return true;
        }
        int pointerIndex = event.findPointerIndex(activePointerId);
        if (pointerIndex < 0 || event.getPointerCount() != 1) {
            cancelActiveDrag();
            return true;
        }
        if (action == MotionEvent.ACTION_MOVE) {
            int historical = event.getHistorySize();
            int count = historical + 1;
            long[] times = new long[count];
            double[] xs = new double[count];
            double[] ys = new double[count];
            for (int i = 0; i < historical; i++) {
                times[i] = event.getHistoricalEventTime(i) * 1000L;
                xs[i] = logicalX(event.getHistoricalX(pointerIndex, i));
                ys[i] = logicalY(event.getHistoricalY(pointerIndex, i));
            }
            times[historical] = event.getEventTime() * 1000L;
            xs[historical] = logicalX(event.getX(pointerIndex));
            ys[historical] = logicalY(event.getY(pointerIndex));
            double[] frame = engine.feedDrag(engine.revision(), NativeEngine.PHASE_MOVE,
                    activePointerId, times, xs, ys);
            applyFrame(frame, false);
            return true;
        }
        if (action == MotionEvent.ACTION_UP) {
            double[] frame = engine.feedDrag(engine.revision(), NativeEngine.PHASE_UP,
                    activePointerId,
                    new long[]{event.getEventTime() * 1000L},
                    new double[]{logicalX(event.getX(pointerIndex))},
                    new double[]{logicalY(event.getY(pointerIndex))});
            applyFrame(frame, true);
            return true;
        }
        return super.onTouchEvent(event);
    }

    private static MotionEvent stylusEvent(long downTime, long eventTime, int action,
                                            float x, float y) {
        MotionEvent.PointerProperties[] properties = new MotionEvent.PointerProperties[1];
        properties[0] = new MotionEvent.PointerProperties();
        properties[0].id = 0;
        properties[0].toolType = MotionEvent.TOOL_TYPE_STYLUS;
        MotionEvent.PointerCoords[] coords = new MotionEvent.PointerCoords[1];
        coords[0] = new MotionEvent.PointerCoords();
        coords[0].x = x;
        coords[0].y = y;
        coords[0].pressure = 1f;
        coords[0].size = 1f;
        return MotionEvent.obtain(downTime, eventTime, action, 1, properties, coords,
                0, 0, 1f, 1f, 0, 0, InputDevice.SOURCE_STYLUS, 0);
    }

    /**
     * Injects stylus-typed MotionEvents through this View's public touch path.
     * It exercises the real adapter and C ABI without requiring a stylus on
     * the emulator. It is not a hardware latency or real-pen claim.
     */
    String runStylusProbe() {
        if (engine == null) return "FAIL ui no engine\n";
        active = false;
        preview = null;
        snapped = false;
        refresh();
        long base = android.os.SystemClock.uptimeMillis();
        long downTime = base;
        MotionEvent down = stylusEvent(downTime, base, MotionEvent.ACTION_DOWN,
                screenX(20), screenY(0));
        long t0 = System.nanoTime();
        boolean downHandled = dispatchTouchEvent(down);
        long downUs = (System.nanoTime() - t0) / 1000;
        down.recycle();
        if (!downHandled || !active) return "FAIL ui stylus down not captured\n";

        // addBatch appends a newer sample and shifts the prior sample into
        // history. Create the older sample first, then append the tip sample.
        MotionEvent move = stylusEvent(downTime, base + 10, MotionEvent.ACTION_MOVE,
                screenX(25), screenY(11));
        move.addBatch(base + 20, screenX(25.6), screenY(11.8), 1f, 1f, 0);
        long t1 = System.nanoTime();
        dispatchTouchEvent(move);
        long moveUs = (System.nanoTime() - t1) / 1000;
        boolean previewSeen = !snapped ? false :
                Math.abs(targetU - 25) <= 1e-6 && Math.abs(targetV - 12) <= 1e-6;
        move.recycle();
        if (lastStatus != NativeEngine.STATUS_PREVIEW || !previewSeen)
            return "FAIL ui stylus preview status=" + lastStatus + " snapped=" + snapped + "\n";
        long previewRevision = engine.revision();

        MotionEvent up = stylusEvent(downTime, base + 30, MotionEvent.ACTION_UP,
                screenX(20.2), screenY(0.4));
        long t2 = System.nanoTime();
        dispatchTouchEvent(up);
        long upUs = (System.nanoTime() - t2) / 1000;
        up.recycle();
        long finalRevision = engine.revision();
        double[] p = committedPoints();
        boolean geometry = p.length == 10 &&
                Math.abs(p[2] - 25) <= 1e-6 && Math.abs(p[3] - 12) <= 1e-6;
        String summary = "ui stylus=1 history=1 status=" + lastStatus +
                " revision=" + previewRevision + "->" + finalRevision +
                " geometry=" + (geometry ? "ok" : "bad") +
                " down_us=" + downUs + " move_us=" + moveUs + " up_us=" + upUs;
        if (lastStatus != NativeEngine.STATUS_COMMIT || finalRevision <= previewRevision ||
                !geometry)
            return "FAIL " + summary + "\n";
        return "PASS " + summary + "\n";
    }
}
