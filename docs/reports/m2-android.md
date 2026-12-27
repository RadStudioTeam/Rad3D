# Rad3D：Android M2 最小交互验证

2026-12-22 · [跨平台交互规则](../06-interaction-rules.md) · [M0/M1 报告](m0-m1-interaction.md) · [iPad 计划](../guides/ipad.md) · [状态](../../STATUS.md)

> 后续（M3）：Android 自检追加了 `PASS m3 selection=1 measure=1`、`PASS m3 motion=1 edit=1 recognition=1 slot=1` 并重新打包；这是共享 C ABI 的原生探针，不改 M2 的文档/画布范围，见 [M3 完成报告](m3-shared-interaction.md) 与 [第一阶段报告](https://github.com/RadStudioTeam/Rad3D/blob/19f3eafd7a1445d7b79fe63677cf67551197cbfd/docs/reports/m3-shared-hit-selection.md)。本报告保留 M2 当时的输出；当前脚本还会校验新增的 `m3` 行。

## 结论

M2 的模拟器验证已完成：Android NDK arm64 使用同一顶层 CMake 目标构建 `rad3d_interaction` 和 `rad3d_core`，JNI 适配器调用 C ABI 与共享交互层，最小二维画布完成了「选中直线端点拖动 → 吸附预览 → 抬笔提交 → 保存并重开 → 一次撤销」，并验证取消与旧 revision 中止。自检运行在 Android 15（API 35）arm64 模拟器上，不是 Android 实体笔设备。

**未完成 / 未验证的 M2 真机部分是 Android 触笔硬件验证。** 当前没有连接 Android 实机或触笔，未测 S Pen、真实掌触隔离、压力/倾角/悬停、旋转分屏和真机延迟分位数。本报告不把模拟器自检、合成触笔事件或 OCCT 交叉编译可运行当作真机硬件验收。

## 交付

| 文件/目标 | 作用 |
|---|---|
| [apps/android](../../apps/android) | 最小 Java Activity、自绘画布、JNI facade、Gradle 8.9 工程；无 AndroidX 依赖 |
| [rad3d_jni.cpp](../../apps/android/app/src/main/cpp/rad3d_jni.cpp) | 每个引擎持有一个 C API 文档和一个活动 `rad_drag` 句柄；输入批次、候选提交、保存/打开/撤销都在原生侧 |
| [build-android.sh](../../scripts/build-android.sh) | `interaction`：独立 NDK 交互库；`occt`：固定源构建 Android OCCT；`app`：Gradle APK |
| [test-android.sh](../../scripts/test-android.sh) | 校验 APK 中的 `.so`，在已连接设备或冷启动的 `rad3d-m2-api35` 模拟器上跑 JNI/文档/UI 探针 |
| [android-m2-emulator.png](../references/android-m2-emulator.png) | 本次模拟器截图：拖后几何与吸附目标、提交状态 |

构建目标：

- 同一 `CMakeLists.txt` 的 `rad3d_interaction` 交叉编译为 ELF aarch64；`RAD3D_ANDROID_CLIENT=ON` 时增加 `librad3d_android.so`，同时链接同一个 `Rad3D::Core` 和 `rad3d_interaction`。
- `compileSdk 35`、`minSdk 26`、`targetSdk 35`、`abiFilters arm64-v8a`；工具链为 NDK 27.0.12077973、SDK CMake 3.31.6、Gradle 8.9、AGP 8.7.3、JDK 17。
- Debug APK 同时打包 `lib/arm64-v8a/librad3d_android.so` 与 `lib/arm64-v8a/libc++_shared.so`。OCCT 8.0.2 以固定源码 `83f9abe...` 构建到 `build/occt-android-arm64`，裁剪模块与 iPad 相同（无 Draw/Visualization；含精确实体、布尔、圆角、偏移、STEP/STL、网格）。

## 数据流

1. `SketchView.onTouchEvent` 只把 `TOOL_TYPE_STYLUS` 和鼠标视为直接编辑工具；手指被拒绝，不当作笔绘图。事件坐标按 `DisplayMetrics.density` 从像素换到逻辑点，再把逻辑点、`originX/originY/unitsPerMm/rotation` 送入 JNI；`rad_drag_config` 的原点/缩放保持同一视图变换。单次 MOVE 把 `getHistoricalEventTime/X/Y` 和当前样本合成一个 JNI 批次。
2. JNI 将批次转换为 `rad_input[]`（device=`RAD_PEN`、pointerId、µs 时间、x/y），一次调用 `rad_drag_feed_v1`。返回的帧只含状态、意图、吸附来源/目标及点数组的临时提案；Kotlin/Java 代码不重新计算命中或吸附。
3. 预览只重绘 `SketchView` 的覆盖数组，不写文档、不改变 revision。抬笔沿用最后有效预览；短于阈值、取消、无变化或旧 revision 不提交。
4. `RAD_COMMIT` 仍只是候选：JNI 把候选点写成同形状 `reshape` JSON，调用 `rad3d_sketch_next(doc, revision, json)`；核心检查约束/重建并返回独立 session。成功才交换 session、重读 `rad3d_sketches_json`、把 `undoDepth` 加一，状态才变为 `COMMIT`；核心拒绝则返回 `ABORT` 并保留原文档。
5. 撤销只在一次成功拖动后允许，调用 `rad3d_undo` 后重新读取草图几何。取消/版本失效/退出销毁 `rad_drag` 句柄；Activity `onDestroy` 关闭引擎。

初始草图是两条开放的直线轮廓：`(0,0)→(20,0)→(20,20)` 与 `(25,12)→(32,14)`，选中第一条边，吸附目标为 `(25,12)`。为让 C ABI 的工程保存路径可用，JNI 先通过核心 `rad3d_edit_next(R3_NEW)` 创建一个独立的矩形拉伸体；回放草图不使用该体，也不依赖它的特征历史。该演示不修改工程格式，仍使用 v7 `.rad3d`。

## Android 独有工作与坑

- 初始机器没有 JDK、Android SDK、NDK、Gradle 或 AVD。本轮安装了 JDK 17、Android command-line tools、platform-tools、platform 35、build-tools 35.0.0、NDK 27、CMake 3.31.6、emulator 和 `system-images;android-35;google_apis;arm64-v8a`。Gradle 8.9 下载后校验 SHA-256 并放入 `.deps/gradle`，工程带 wrapper 及 distribution 校验值。
- 顶层工程要求 CMake ≥ 3.25；SDK 的默认 CMake 3.22.1 不足，改用 SDK CMake 3.31.6。
- NDK 27 libc++ 仍把 `std::stop_token` 标为 experimental。Android core 暂不编译 `core/execution/preview_job.cpp`（M2 不使用异步预览 Job；主机/Apple 构建仍包含它）。`core/exchange/threemf.cpp` 已有的 `__APPLE__` 浮点 `from_chars/to_chars` 回退扩展到 `__ANDROID__`，因为 NDK 27 的 libc++ 同样缺少浮点 charconv。
- Android 15 在 `targetSdk 35` 下强制 edge-to-edge；根布局在 `setOnApplyWindowInsetsListener` 中按 systemBars top/bottom 增加 padding，避免标题被状态栏遮挡。
- 合成 UITouch/MotionEvent 探针暴露了 Android 的 `MotionEvent.addBatch` 语义：追加的样本成为新的当前样本，前一个样本进入 history。探针先创建较旧的 MOVE，再追加 tip 样本；适配器按 history→current 送批次。错误顺序会让 C++ 看到时间倒退并返回 `ABORT`，正确顺序的 UI 报告为 `history=1`。
- 工程没有 AndroidX / Compose / 外部依赖，也不需要网络权限；文件写入只使用应用内部 `getFilesDir()`。JNI 句柄随 Activity 释放，重置时先取消拖动再关闭旧引擎。

## 实测结果（2026-12-22）

设备：Android 模拟器，`sdk_gphone64_arm64` / `emu64a`，Android 15，SDK 35，arm64-v8a，2560×1600，320 dpi。脚本冷启动 AVD、安装 Debug APK、运行自检后自动关闭模拟器。

`build/android/m2-report.txt`（冷启动一轮）：

```text
PASS m2 load=1 create_us=54365
PASS m2 core=1 body=1 points=5
PASS m2 preview=1 snapped=1 intent=1 preview_us=25
PASS m2 commit=1 revision=3 commit_us=316
PASS m2 reopen=1 save_us=3140 open_us=14028
PASS m2 undo=1 revision=4
PASS m2 cancel=1 unchanged_revision=2
PASS m2 stale=abort revision=2
```

`build/android/ui-report.txt`：

```text
PASS ui stylus=1 history=1 status=2 revision=2->3 geometry=ok down_us=2699 move_us=1591 up_us=3969
```

`m2` 自检通过 JNI 实际加载 `librad3d_android.so`，创建一个独立实体和草图，预览不修改已提交几何；`up` 的跳点不重新取点，提交后 revision `2→3`，核心读回点为 `[(0,0),(25,12),(20,20),(25,12),(32,14)]`；保存后用 `rad3d_open_project` 重开，点数组和 revision 一致；撤销一次回到初值且不允许越过拖动历史；预览后取消 revision 不变；旧 revision 的 feed 返回 `ABORT` 且不写。`ui` 探针构造原生 `TOOL_TYPE_STYLUS` MotionEvent（含一个历史样本）走 `SketchView.dispatchTouchEvent` → `onTouchEvent` → JNI，一次 View 合成提交后 revision `2→3`、`geometry=ok`、`history=1`。

时间值是单次 JNI/提交调用的墙钟微秒采样，来自软件描画的 headless 模拟器，**不是**真机触笔输入到显示的延迟分位数，也不是帧率或内存基准。`create_us`/`open_us` 随冷启动磁盘缓存变化较大（本次约 54 ms/14 ms，另一次约 88 ms/1.6 ms），不能作为能力指标。

### 同时确认没有回退共享主线和 iPad

- `ctest --test-dir build/mac --output-on-failure`：**28/28 通过**（约 5.65 s，含 `interaction.replay`）。
- `ctest --test-dir build/interaction --output-on-failure`：**1/1 通过**。
- `./scripts/test-ipad.sh`：模拟器完整套件通过，内核报告仍有 `replay=ok`，Metal 拾取、工程重开、STEP/STL、UI-flow 通过。
- 主机 C++ 交互边界测试、M0/M1 的 JSON 回放与 Swift 对照仍通过；Android 专属的 `__ANDROID__` 分支和 `RAD3D_ANDROID_CLIENT` 不改变 iPad/主机编译输入。

### 失败记录与耗时

- 本轮从 08:21（Asia/Shanghai）开始配置 Android 环境，首轮冷启动完整验证在 08:43 左右通过，最终 JNI revision 返回宽度修正后复跑在 08:47 通过；会话墙钟约 26 分钟，包含工具下载安装、OCCT NDK 构建、两次 NDK 编译兼容修复、模拟器启动与验证；这不是可用于承诺日历工期的工时估算。
- 首次 Gradle CMake 配置失败：SDK CMake 3.22.1 < 项目要求 3.25；换 3.31.6 后通过。
- 首次 NDK 编译失败：`std::stop_token` 不支持、随后浮点 `from_chars` 不支持；上述两处用条件化/已有回退解决。
- 最小适配器失败：08:40:07 合成触笔探针返回 `status=4 ABORT`（时间倒退）；修正 `addBatch` 顺序后 08:40:34 通过，从失败到通过约 27 秒。根因只在合成探针的构造顺序，真实系统 MotionEvent 由 Android 提供有序历史样本。
- 共享用例通过率：主机 `interaction.replay` 1/1；macOS CTest 28/28；Android 原生自检 8 个 PASS 组 + UI 探针 1 个 PASS；iPad 模拟器完整套件通过。没有 Android 实机或真人持笔误操作数据（0 条，不可计算）。

## 未覆盖项 / 边界

- 无 Android 实机，更无带压感触笔的 Android 平板；`TOOL_TYPE_STYLUS` 合成输入和 native selftest 不等同于 S Pen/触控笔硬件验收。真实笔触、掌触、边缘误触、按压力度、倾角、悬停、系统取消、分屏旋转/密度变化、输入到显示的延迟分位数均待测。
- Android 适配器目前只接一个主指针的 STYLUS/MOUSE；第二指针/POINTER_DOWN 会取消活动拖动，不做自定义掌触抑制区域；没有压力/倾角/悬停字段的 JNI 透传。
- 演示画布和 JNI 文档模型只覆盖 M2 的直线草图、端点拖动、吸附和 C ABI 回读；没有在 Android 侧单独运行 H/V/重合传播、多选、圆弧/圆/样条、笔迹识别或数值输入。共享层的 H/V/重合边界由主机 C++ 回放覆盖，但 Android UI 没有接这些工具。
- 当前 Android 演示只暴露一个固定演示草图和撤销按钮，没有重做、多轮廓选择或通用对象管理；没有跨端 iPad↔Android 工程互读（Android 仅重开自身保存的 `.rad3d`），M3 的跨端互读仍待验证。
- Android 不编译异步 `PreviewJob`（NDK 27 stop_token 限制），这会影响将来 Android 端异步预览接入；需升级 NDK/libc++ 后恢复并在 M3 验证。
- 没有测量 Android 内存峰值、帧率、包体发布裁剪或签名发布流程；Debug APK 含调试信息供 M2 自检。
