# Android 多草图切换与只读提示（AND-1 增量）

2026-12-27。基线为 19f3eaf 加当前未提交工作区；Android 15 / API 35 / arm64-v8a 模拟器。范围是受限直线画布的多草图可见切换，不是完整 Android 建模 UI。

## 实现

- [MainActivity.java](../../apps/android/app/src/main/java/org/rad3d/android/MainActivity.java) 增加「切换草图」按钮。点击时用 `NativeEngine.sketchJson()` 列出可见草图，从当前 id 循环到下一个，调用现有 `NativeEngine.selectSketch(id)`，刷新同一 `SketchView` 并在状态栏显示「可编辑草图」或「只读草图 · 原因」。
- [NativeEngine.java](../../apps/android/app/src/main/java/org/rad3d/android/NativeEngine.java) 增加 `sketchId()` 读取当前草图 id；只读选择继续由共享 C ABI 的引用/约束/阵列检查决定，不进入写入。
- [rad3d_jni.cpp](../../apps/android/app/src/main/cpp/rad3d_jni.cpp) 的 `createEngine` 将默认样件中由 R3_NEW 生成的矩形草图设为可见：因此默认引擎含可编辑两线草图（#1）和受特征引用的只读矩形（#2），供切换 UI 演示；`reloadSketch` 仍优先选可编辑草图。
- [test-android.sh](../../scripts/test-android.sh) 新增 `mode ui-cycle` 探针：连续调用与按钮相同的 `selectNextSketch()`，断言 `start=1 → mid=2（只读且 reason 非空）→ back=1（可编辑）`，并要求 `PASS ui-sketch-cycle`。

## 实际验证

```sh
./scripts/build-android.sh app
# exit 0
./scripts/test-android.sh
# exit 0
# PASS ui-sketch-cycle start=1 mid=2 back=1 midReadOnly=1 reason=只读快照：草图为只读（被特征引用或含约束），Android 首版仅展示，不写入
```

同一轮 `test-android.sh` 仍通过 M2 load/core/dependency/affected/readScope/preview/commit/reopen/undo/cancel/stale、M3 selection/motion/edit/recognition/slot、M4 solid3d、合成 `ui stylus` 探针与截图。未验证：真实触笔、非线性/椭圆/样条草图的列表、手动点击按钮的人工操作、完整文件打开路径和产品级 Android 验收。
