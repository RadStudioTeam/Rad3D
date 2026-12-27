package org.rad3d.android;

import android.app.Activity;
import android.graphics.Color;
import android.os.Build;
import android.os.Bundle;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;

import org.json.JSONArray;
import org.json.JSONObject;

public final class MainActivity extends Activity implements SketchView.Listener {
    private NativeEngine engine;
    private SketchView view;
    private TextView status;

    private float dp(float value) {
        return value * getResources().getDisplayMetrics().density;
    }

    /** Cycle to the next sketch in the document, refreshing the same view.
     *  Read-only snapshots stay visible but never become editable here. */
    private boolean selectNextSketch() {
        if (engine == null || view == null) return false;
        view.cancelActiveDrag();
        try {
            JSONArray sketches = new JSONArray(engine.sketchJson());
            if (sketches.length() == 0) {
                status.setText("没有可切换的草图");
                return false;
            }
            int current = engine.sketchId();
            int nextIndex = 0;
            for (int i = 0; i < sketches.length(); ++i) {
                JSONObject item = sketches.getJSONObject(i);
                if (item.getInt("id") == current) {
                    nextIndex = (i + 1) % sketches.length();
                    break;
                }
            }
            int nextId = sketches.getJSONObject(nextIndex).getInt("id");
            if (!engine.selectSketch(nextId)) {
                status.setText("切换失败: " + engine.lastError());
                return false;
            }
            view.refreshDocument();
            status.setText((engine.isReadOnly() ? "只读草图 · " + engine.readOnlyReason()
                    : "可编辑草图") + " · id " + nextId);
            return true;
        } catch (Exception error) {
            status.setText("切换失败: " + error.getMessage());
            return false;
        }
    }

    private void writeReport(String name, String text) {
        File file = new File(getFilesDir(), name);
        try (FileOutputStream out = new FileOutputStream(file)) {
            out.write(text.getBytes(StandardCharsets.UTF_8));
        } catch (Exception error) {
            android.util.Log.e("Rad3D", "Report write failed", error);
            if (status != null) status.setText("报告写入失败: " + error);
        }
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        String mode = getIntent() == null ? null : getIntent().getStringExtra("mode");
        if ("interop".equals(mode)) {
            int action = getIntent().getIntExtra("action", 2);
            String inputName = getIntent().getStringExtra("input");
            String outputName = getIntent().getStringExtra("output");
            File input = inputName == null || inputName.isEmpty()
                    ? null : new File(getFilesDir(), inputName);
            File output = outputName == null || outputName.isEmpty()
                    ? null : new File(getFilesDir(), outputName);
            String result = NativeEngine.interop(action,
                    input == null ? "" : input.getAbsolutePath(),
                    output == null ? "" : output.getAbsolutePath());
            writeReport("interop-report.txt", result + "\n");
            finish();
            return;
        }
        if ("verify".equals(mode)) {
            writeReport("m2-report.txt", SelfTest.run(getFilesDir()));
            finish();
            return;
        }

        try {
            engine = NativeEngine.create();
        } catch (Throwable error) {
            TextView failure = new TextView(this);
            failure.setText("Rad3D 原生库加载或初始化失败:\n" + error);
            setContentView(failure);
            return;
        }

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(Color.rgb(15, 18, 23));
        root.setPadding((int) dp(8), (int) dp(8), (int) dp(8), (int) dp(4));
        root.setOnApplyWindowInsetsListener((v, insets) -> {
            int top;
            int bottom;
            if (Build.VERSION.SDK_INT >= 30) {
                android.graphics.Insets bars = insets.getInsets(WindowInsets.Type.systemBars());
                top = bars.top;
                bottom = bars.bottom;
            } else {
                top = insets.getSystemWindowInsetTop();
                bottom = insets.getSystemWindowInsetBottom();
            }
            v.setPadding((int) dp(8), top + (int) dp(8), (int) dp(8), bottom + (int) dp(4));
            return insets;
        });

        TextView heading = new TextView(this);
        heading.setText("Rad3D");
        heading.setTextColor(Color.rgb(232, 236, 242));
        heading.setTextSize(18f);
        root.addView(heading);

        status = new TextView(this);
        status.setTextColor(Color.rgb(195, 203, 214));
        status.setTextSize(13f);
        status.setPadding(0, (int) dp(4), 0, (int) dp(4));
        root.addView(status);

        view = new SketchView(this);
        view.setEngine(engine);
        view.setListener(this);
        root.addView(view, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));

        LinearLayout buttons = new LinearLayout(this);
        buttons.setGravity(Gravity.CENTER_VERTICAL);
        Button undo = new Button(this);
        undo.setText("撤销");
        undo.setOnClickListener(v -> {
            view.cancelActiveDrag();
            try {
                status.setText(engine.undo() ? "已撤销一次拖动 · revision " + engine.revision()
                        : "没有可撤销的拖动");
                view.refreshDocument();
            } catch (RuntimeException error) {
                status.setText("撤销失败: " + error.getMessage());
            }
        });
        buttons.addView(undo);

        Button nextSketch = new Button(this);
        nextSketch.setText("切换草图");
        nextSketch.setOnClickListener(v -> selectNextSketch());
        buttons.addView(nextSketch);

        Button reset = new Button(this);
        reset.setText("重置");
        reset.setOnClickListener(v -> {
            view.cancelActiveDrag();
            try {
                NativeEngine fresh = NativeEngine.create();
                engine.close();
                engine = fresh;
                view.setEngine(engine);
                status.setText("草图已重置 · revision " + engine.revision());
            } catch (RuntimeException error) {
                status.setText("重置失败: " + error.getMessage());
            }
        });
        buttons.addView(reset);

        Button reopen = new Button(this);
        reopen.setText("保存并重开");
        reopen.setOnClickListener(v -> {
            view.cancelActiveDrag();
            File file = new File(getFilesDir(), "m2-ui.rad3d");
            file.delete();
            if (!engine.save(file.getAbsolutePath())) {
                status.setText("保存失败: " + engine.lastError());
                return;
            }
            try {
                NativeEngine loaded = NativeEngine.open(file.getAbsolutePath());
                engine.close();
                engine = loaded;
                view.setEngine(engine);
                status.setText("已保存并重开 · revision " + engine.revision()
                        + " · body " + engine.bodyCount());
            } catch (RuntimeException error) {
                status.setText("重开失败: " + error.getMessage());
            }
        });
        buttons.addView(reopen);
        root.addView(buttons);
        status.setText("单手写笔拖动橙色端点；抬起提交，取消/异常触摸不写。");
        setContentView(root);

        if ("ui".equals(mode)) {
            view.post(() -> {
                String report = view.runStylusProbe();
                writeReport("ui-report.txt", report);
                status.setText(report.startsWith("PASS")
                        ? "UI 探针通过 · 合成触笔历史批次 → 已提交 · revision " + engine.revision()
                        : report.trim());
            });
        }
        if ("ui-cycle".equals(mode)) {
            view.post(() -> {
                int start = engine.sketchId();
                boolean startReadOnly = engine.isReadOnly();
                boolean first = selectNextSketch();
                int mid = engine.sketchId();
                boolean midReadOnly = engine.isReadOnly();
                String reason = engine.readOnlyReason();
                boolean second = selectNextSketch();
                int back = engine.sketchId();
                boolean backReadOnly = engine.isReadOnly();
                boolean pass = first && second && start != mid && back == start &&
                        !startReadOnly && midReadOnly && !backReadOnly && !reason.isEmpty();
                writeReport("ui-cycle-report.txt",
                        (pass ? "PASS" : "FAIL") + " ui-sketch-cycle start=" + start +
                        " mid=" + mid + " back=" + back + " midReadOnly=" +
                        (midReadOnly ? 1 : 0) + " reason=" + reason + "\n");
            });
        }
    }

    @Override
    public void onFeedback(String message) {
        if (status != null) status.setText(message);
    }

    @Override
    protected void onDestroy() {
        if (view != null) view.cancelActiveDrag();
        if (engine != null) {
            engine.close();
            engine = null;
        }
        super.onDestroy();
    }
}
