# Rad3D M4 收尾：共享三维选择/面推拉与双端互读

2026-12-22 · [跨平台交互规则](../06-interaction-rules.md) · [M3 完成报告](m3-shared-interaction.md) · [iPad 计划](../guides/ipad.md) · [当前状态](../../STATUS.md)

## 结论

本轮把 M4 共享层、自动互读与性能基线收口；随后在 iPad Air 11-inch (M4) 真机完成自动验收（见 [真机验收报告](ipad-m4-device-acceptance.md)）：

1. **共享三维选择与面推拉意图**：`rad_selection3d_tap_v1`、`rad_pick3d_nearest_v1`、`rad_face_drag_init_v1`/`rad_face_drag_distance_v1` 进入 `core/interaction`；iPad 的 `Selection.tap`、`Viewport.pick` 的最近 ID 选择、`FaceDrag` 的法线投影/屏幕缩放/取整/正视回退都改用共享实现。GPU ID/depth 读回、手势和渲染仍留在平台。
2. **双端 `.rad3d` 互读、编辑、回存**：新增 iPad `--verify-interop`（[InteropCheck.swift](../../apps/ipad/Rad3D/Verification/InteropCheck.swift)）和 Android `mode=interop`（[rad3d_jni.cpp](../../apps/android/app/src/main/cpp/rad3d_jni.cpp)、[MainActivity.java](../../apps/android/app/src/main/java/org/rad3d/android/MainActivity.java)）；[test-interop.sh](../../scripts/test-interop.sh) 自动完成 iPad 创建 → Android 切孔 → iPad 圆角 → Android 重存 → iPad 重开，以及 Android 创建 → iPad 重开和自由建模文件 Android 读取/回存。
3. **回归与回退**：主机 interaction CTest **7/7**、macOS CTest **34/34**、iPad 模拟器全套、Android 模拟器全部探针、iPhoneOS Release 编译和自动互读脚本通过。旧 Swift `SketchMotion`/`EdgeMeasurements.legacyCommand` 仅作显式回退保留。

**没有完成产品级 M4 移动验收。** 本轮是共享层与自动互读的工程收尾，并在 iPad Air 11-inch (M4) 上通过自动真机套件与真机互读；仍没有 Android 实体触笔、人工 Apple Pencil 实测或真机性能数据，没有 Q01–Q06、60 FPS、P95 输入/预览延迟、30 分钟长稳或 100k 三角形数据。Android 交互 UI 仍是 M2 最小直线草图——互读测试里的 Android 编辑通过 C ABI 的板件步骤完成，自由建模文件仅由 Android 打开、核验、回存，未经 Android UI 编辑。

## 交付

| 文件/能力 | 内容 |
|---|---|
| [solid_interaction.h](../../core/include/rad3d/solid_interaction.h) / [solid_interaction.cpp](../../core/src/interaction/solid_interaction.cpp) | 3D 参照选择 tap/单多选语义、ID 裁剪最近点选择、FaceDrag 法线投影与 0.1 mm 取整；无 GPU/OCCT 依赖 |
| [Viewport.swift](../../apps/ipad/Viewport/Viewport.swift) | `Selection.tap`、`Viewport.pick` 最近点和 `FaceDrag` 全部改走共享 C ABI；Metal ID buffer/绘制/手势保持原生 |
| [InteropCheck.swift](../../apps/ipad/Rad3D/Verification/InteropCheck.swift) | iPad `--verify-interop`：通过 [Rad3DCoreBridge](../../apps/ipad/Bridge/Rad3DCoreBridge.h) 调用 C ABI 创建板坯、按 stage 生成下一板件步骤、验证或回存 `.rad3d` |
| [MainActivity.java](../../apps/android/app/src/main/java/org/rad3d/android/MainActivity.java) / [NativeEngine.java](../../apps/android/app/src/main/java/org/rad3d/android/NativeEngine.java) / [rad3d_jni.cpp](../../apps/android/app/src/main/cpp/rad3d_jni.cpp) | Android `mode=interop`：`nativeInterop(action,input,output)` 用同一 C API 打开/创建/编辑/回存工程；不依赖 Android 画布 |
| [test-interop.sh](../../scripts/test-interop.sh) | 自动在已启动 iPad 模拟器与 Android 设备/AVD 间传输 `.rad3d`，记录每步 PASS 报告和 A–G 文件 |
| [interaction_solid.cpp](../../tests/interaction/interaction_solid.cpp) | 主机测试：3D 多选 tap、裁剪最近 ID/平局、FaceDrag 投影、正视回退、0.1 mm 取整、边界输入 |
| [interaction_bench.cpp](../../tests/interaction/interaction_bench.cpp) | 主机共享数学微基准：FaceDrag 距离、side=21 最近 ID、selection tap；只作量级基线，不是 UI/硬件性能验收 |

## 三维选择与面推拉

- `rad_selection3d_tap_v1`：空白清空；单选替换；多选按扫描顺序添加或移除；容量只在调用方给定范围内写入。iPad `Selection` 的 `kind`/`multiple` 仍是 UI 状态，`ids` 的顺序切换已经共享。
- `rad_pick3d_nearest_v1`：输入 GPU 读回的 `(body, element)` 方阵（`side=2*radius+1`），跳过空引用，取欧氏距离最小者；严格更小才替换，平局保留行主序先出现者，和旧 Swift 循环一致。
- `rad_face_drag_init_v1`：按相机 yaw/tilt 把面法线投影到屏幕，`magnitude<0.25` 为正视回退 `axis=(0,-1)`；`fit=0.415·min(w,h)·camera.scale/radius`，`pointsPerMM=max(0.01, fit·(正视图?1:magnitude))`。
- `rad_face_drag_distance_v1`：只取沿轴分量；`|along|<3` 为 0，否则以 0.1 mm 取整。iPad `FaceDrag` 的 `id/origin/axis/pointsPerMM/frontFacing/distance` 现在由共享结构提供。
- 不迁移的仍是 GPU 渲染/ID-depth 读回、Metal 缓冲布局、手势阈值、点击选中后的 UI 状态、OCCT 后台预览任务和 `rad3d_edit_next` 的 `R3_PUSH_PULL` 提交；这些是平台渲染/原生手势与核心事务边界。

## 双端互读与回存

`test-interop.sh` 在 iPad 模拟器（iPad A16，iOS 27.3）与 Android 15（API 35）arm64 模拟器之间执行；文件传输走 `xcrun simctl get_app_container` 和 `adb`/`run-as`，不修改应用的产品数据目录。核心证据（构建目录 `build/interop/`）：

| 步骤 | 发起方 | 操作 | 回读 |
|---|---|---|---|
| A | iPad | 新建板坯 80×50×6，保存 | `PASS ipad create stage=1 body=1 volume=24000.000000 revision=1` |
| B | Android | 打开 A，施加切孔（40,25,Ø10），保存 | `PASS android edit stage=2 body=1 volume=23528.761102 revision=2` |
| C | iPad | 打开 B，施加 R3 圆角，保存 | `PASS ipad edit stage=3 body=1 volume=23482.407105 revision=3` |
| D | Android | 打开 C，核验并回存 | `PASS android verify stage=3 body=1 volume=23482.407105 revision=3` / `PASS android resave ...` |
| E | iPad | 打开 Android 回存的 D | `PASS ipad verify stage=3 body=1 volume=23482.407105 revision=3` |
| F | Android | 从空会话新建板坯并保存 | `PASS android create stage=1 body=1 volume=24000.000000 revision=1`；iPad `PASS ipad verify ...` |
| G | Android | 打开 iPad 自由建模 `自由建模验证.rad3d`（含草图+实体/特征），核验并回存 | `PASS android verify stage=0 body=1 volume=23482.407105 revision=5`；回存 G 由 iPad 重开同上 |

`A–E` 证明双方都能新建（A/F）、编辑（B/C）、回存（D）并重开对方文件（E）；`G` 证明独立草图对象+实体的自由建模 v7 文件能被 Android 的共享 C API 打开、核验、回存并由 iPad 再次打开。它是 **C ABI/文件格式互读**，不是 Android 产品 UI 的导入/自由编辑，也不是 iPad 文件选择器的跨端交付测试。

## 验证

- `ctest --test-dir build/interaction --output-on-failure`：**7/7 通过**，新增 `interaction.solid3d`（`tests/interaction_solid.cpp`）。
- `ctest --test-dir build/mac --output-on-failure`：**34/34 通过**（约 8.6 s）。
- `./scripts/test-ipad.sh`：iPad 模拟器完整套件通过，包括 `verifyPicking`/`FaceDrag` 投影、`verifySharedSelection`、`verifySharedMeasure`、`verifySharedSlot`、内核/重开/导出/UI-flow；`--verify-interop` 另由 `test-interop.sh` 驱动。
- **iPad 真机**：`./scripts/test-ipad-device.sh` 在 iPad Air 11-inch (M4)、iPadOS 27.2.1 上重建/安装 Debug 版，kernel、pick、reopen、ui-flow 全部通过；真机 `--verify-interop` 完成新建、打开 Android 工程编辑、核验和回存，Android 模拟器验证了真机回存文件。详见 [iPad 真机验收报告](ipad-m4-device-acceptance.md) 与 [真机推拉截图](../references/m4-device-pushpull.png)。
- `./scripts/test-android.sh`：Android 模拟器通过 M2 文档/合成触笔、M3 `selection/measure/motion/edit/recognition/slot` 探针和新增 `PASS m4 solid3d=1`。
- `./scripts/test-interop.sh`：A–G 全流程通过；自动断言文件均在 `build/interop/`。脚本在 Android 未运行时冷启动 `rad3d-m2-api35` 并在退出时关闭它（已有设备时复用不关闭）。
- `cmake --build build/iphoneos ... CODE_SIGNING_ALLOWED=NO`：iPhoneOS Release 编译通过；另以 Debug 真机签名构建部署并完成上述真机验收。
- 回退：`--legacy-sketch-drag`、`--legacy-sketch-hit` 仍在；`verifySharedReplay` 对照旧/新拖动路径通过。**没有删除旧 Swift 回退代码的完整证明**，因为人工触笔、长稳与全文件样例未覆盖。

### 主机共享数学微基准（不是产品性能验收）

`./build/interaction/rad3d_interaction_bench`（Apple M2 主机，当前 `build/interaction` 默认构建，100 批；单位 µs/调用；两次运行）：

- `rad_face_drag_distance_v1`：均值约 0.010–0.029，批 P95 约 0.010–0.045。
- `rad_pick3d_nearest_v1`（side=21，441 个 ID 候选）：均值约 0.56–0.63，批 P95 约 0.62–0.88。
- `rad_selection3d_tap_v1`（≤8 项）：均值约 0.008，批 P95 约 0.008–0.009。

这些只是共享纯数学调用的主机量级，不含 Metal 读回/绘制、SwiftUI/UIKit、JNI、OCCT 预览、事件分发或后台队列；批 P95 只是基准稳定性，不是产品交互 P95。没有用它们替代或推断 iPad/Android 真机的 60 FPS、输入反馈、预览/提交延迟、内存或长稳指标。

## 未完成 / 不能宣称完成 M4 移动验收

- **真机与性能**：iPad Air 11-inch (M4) 的自动真机套件和真机互读已通过（[报告](ipad-m4-device-acceptance.md)），但这不含人工 Apple Pencil 触控、手感和真实文件选择器；没有 Android 触笔实体机；没有输入/拾取/预览/提交的 P95 延迟、帧率、内存、长稳数据，也没有 100k 三角形 60 FPS 场景；不能引用 Q01–Q06 或硬件 Q06 用户测试通过。
- **Android 产品 UI**：仍是 M2 最小直线画布/单边拖动；M3 的多选/弧/笔迹/数值和本轮 3D 选择/面推拉只有共享 C ABI 探针；互读中的 Android 编辑是板件 C API 步骤，自由建模文件只读/回存。没有 Android UI 的创建草图→成型全路径，也没有 Android 文件导入界面。
- **互读边界**：未覆盖 iPad UI 导入 Android 文件、Android UI 导入 iPad 文件、`.recovery` 跨端、STEP/STL 导出互回读、约束/特征复杂工程、权限与系统文件选择器。自身 `.rad3d` v7 格式和 C API 的往返已验证。
- **完整清理**：旧 `SketchMotion`、`EdgeMeasurements.legacyCommand`、`--legacy-*` 仍保留；`recognize`/`arc tracker` 的 Swift 旧算法已删除。删去剩余回退前需要人工触笔/全样例验收。
- **腰形槽**：仍是共享生成器 + `--show-slot` 调试入口，不是常驻工具栏工具。
- **M2/M3 遗留**：Android 仍不编译 NDK 27 `std::stop_token` 限制的异步 `PreviewJob`。

## 工作量（本轮会话）

- 本轮从 09:48 左右开始，到 10:05 前后完成共享 3D 模块、iPad 接入、Android 互读桥、自动互读脚本、冷启动复跑、微基准、回归和文档；约 17 分钟墙钟，不等同人工工期。
- iPad Air 11-inch (M4) 真机验收于 10:08–10:13 前后另补完成（Debug 重建/安装、kernel/pick/reopen/ui-flow、真机互读与截图），详见 [真机报告](ipad-m4-device-acceptance.md)。
- 新增共享 3D 源码约 140 行及主机测试/微基准约 200 行；iPad 校验/接入约 130 行；Android interop/JNI 与 Java 约 180 行；互读脚本约 190 行。没有新增触摸事件类型；3D 选择/推拉的平台坐标与 GPU 读回仍由 Viewport 负责。
- 共享用例通过率：主机 interaction 7/7、macOS 34/34、iPad 模拟器全套、Android 模拟器全套探针、自动互读 A–G 全通过。没有真人持笔数据。
