# Rad3D M3 第一阶段：共享命中、选择与标注锚点

2026-12-22 · [跨平台交互规则](../06-interaction-rules.md) · [M0/M1 报告](m0-m1-interaction.md) · [Android M2 报告](m2-android.md) · [当前状态](../../STATUS.md)

> 后续：M3 共享层已完成，见 [M3 完成报告](m3-shared-interaction.md)。本报告保留第一阶段（命中/选择/测量锚点）当时范围；文中“M3 尚未完成”的后续项已由最终报告承接。

## 结论

本轮把 M3 的**选择输入**和**测量/标注锚点**迁到共享 C++ 层，并在 iPad 默认路径接入；Android arm64 编入同一 `rad3d_interaction` 并运行了同一组 C ABI 的原生冒烟用例。没有新增 UIKit/SwiftUI 事件分支，命中优先级、弧采样、选择切换和测量值/锚点由 `core/interaction` 计算。

**M3 尚未完成，本报告不是 M3 收尾。** 多选成组拖动、完整的端点传播/弧变径、手写笔迹识别、数值编辑的 command 生成、通用标注布局和「新增腰形槽无需新事件分支」尚未迁移或验收；Android 端目前只有原生自检探针，没有接 UI 选择。这里的"共享"不能外推到上述未迁移工具。

## 本轮交付

| 文件 | 内容 |
|---|---|
| [selection.h](../../core/include/rad3d/selection.h) | 只读草图视图 C ABI：`rad_pick_v1`、`rad_selection_toggle_v1`、`rad_measure_v1`、`rad_measure_point_v1`、`rad_measure_value_v1` |
| [selection.cpp](../../core/interaction/selection.cpp) | 直线/弧/圆/重启段的命中、按顺序切换选择、线/弧/圆测量与锚点、参数/下标校验；无 OCCT、UIKit 或分配 |
| [SharedSelection.swift](../../apps/ipad/Rad3D/SharedSelection.swift) | `Draft` 几何 → C 视图；iPad `pick(at:vertices:)` 与 `selectSketch` 默认使用共享路径；非法视图返回 nil，旧路径兜底 |
| [SharedMeasure.swift](../../apps/ipad/Rad3D/SharedMeasure.swift) | `EdgeMeasurements` 的 a/b、圆心、半径、sweep、length/direction/sweep/arcLength/坐标值和 start/end/middle/center 锚点来自共享层 |
| [interaction_selection.cpp](../../tests/interaction_selection.cpp) | 主机边界用例：顶点优先级、直线、圆、弧采样、重启段、闭合段、旋转、无顶点命中、非法输入、选择列表、测量值与锚点 |
| [apps/android/native/rad3d_jni.cpp](../../apps/android/native/rad3d_jni.cpp) | 新增只读 `selectionProbe()`：在 Android arm64 上跑同一 C ABI 的顶点/边/弧/圆命中、选择切换、弧测量与锚点检查 |

`rad3d_interaction` 仍是无 OCCT 依赖的静态库，由主机、iPad（`Rad3D::Core` 同时链接）和 Android 共用。新增源文件直接加入该 target；Android APK 不需要额外 `.so`。

## 行为与边界

- 几何视图由 `rad_profile_view` 与 `rad_segment_view` 组成：`start/radius` 表示开放链、闭合链或圆；每段 `end`、可选 `through`（弧）和 `restart`（断开后的起点）。
- 命中优先级沿用 iPad 基线：先将视口逻辑坐标按 origin/scale/rotation 反变换到草图 mm；14 logical 容差内先找顶点，距顶点 ≤7 logical 直接返回；否则按轮廓/边顺序取最近候选。弧用 32 段采样，圆用圆心距与半径之差。`rad_pick_v1` 的平局比较使用 1e-12 mm 容差，使同一弧/直线端点上的先序候选保持稳定。
- `rad_selection_toggle_v1` 保存有序选择集：命中已有项删除并保持其余顺序，新项追加；空命中清空；容量满返回 0。`SharedSelection.toggle` 在 C ABI 拒绝或非法转换时返回 nil，由旧 Swift 逻辑兜底。
- `rad_measure_v1` 对选中直线/弧/圆给出 `rad_measure`；`rad_measure_point_v1` 给出 start/end/middle/center 锚点（直线与圆无独立中心时按基线回退到起点/中点），`rad_measure_value_v1` 给出长度、半径、角度、弧长、方向与坐标值（坐标值按 `y` 选择 v）。重启段、退化弧、顶点选择不可测量，返回 0，与旧 `EdgeMeasurements` 的可选初始化语义一致。
- iPad 的 `EdgeMeasurements` 只在共享测量可用时使用它；其余字段方法 `fields`/`points`、`command`、`dragged`、`polar`、`reshape` 仍是 Swift，数值编辑命令和弧变径仍走旧 `SketchMotion`/`EdgeMeasurements` 命令代码。`--legacy-sketch-hit` 可关闭共享命中/选择以对照旧路径。
- 共享层不读取工程、不写文档、不调用 OCCT，不包含平台 UI 类型；所有输入均按值和借用指针传入，输出写入调用方结构。

## 验证结果（2026-12-22）

- `ctest --test-dir build/interaction --output-on-failure`：**2/2 通过**（`interaction.replay`、新增 `interaction.selection`）。
- `ctest --test-dir build/mac --output-on-failure`：**29/29 通过**（原 28 项 + 新 selection；约 5.93 s）。
- `./scripts/test-ipad.sh`：iPad 模拟器完整套件通过（`PASS faces=...`、kernel 含 `replay=ok`、STEP/STL 重开、UI-flow）。
  - `SketchSurface.verifySharedSelection()`：在 15 个种子世界点 × 5×5 视口偏移 + 37/41 px 网格上，对 `vertices=true/false` 逐点比较旧 `pick` 与共享 `rad_pick_v1`，并比较一组轻点序列的 picks/hint；结果全等，且覆盖 vertex/edge/circle，序列计数为 `[1,2,3,4,3,0]`。
  - `SketchSurface.verifySharedMeasure()`：直线、圆、弧均为 `sharedBacked=true`，值/锚点与已知几何一致；重启段共享与旧路径都返回不可测量。
  - 原有 `verifyLinePlacement`、`verifyEndpointDrags`、`verifySketchDrags`、数值标注、约束、回放、Metal 拾取、UI-flow 均继续通过，说明默认启用共享命中/测量后没有回退。
- Android 15（API 35）arm64 模拟器，`./scripts/test-android.sh`：`PASS m3 selection=1 measure=1`，其余 M2 自检和合成触笔探针继续通过（冷启动 AVD、安装 APK、运行后自动关闭）。
- 未在 Android 实体触笔设备或 iPad 真机重新部署；M3 的 iPad 验证是模拟器，不能当作真机手感或硬件延迟验收。
- iPhoneOS Release 目标（`build/iphoneos`，`CODE_SIGNING_ALLOWED=NO`）增量编译通过，证明共享桥接不依赖模拟器条件；本机未重新安装/运行真机。

### 失败与修正

- 首次共享选择对拍在弧终点 `(90,0)` 且 `vertices=false` 时出现差异：旧路径取弧边 `contour=2,index=1`，共享先取到相邻直线 `index=2`。这是弧采样末点与相邻直线共享端点时的浮点平局；在 `consider` 中对小于 1e-12 mm 的距离差按平局保留先序候选后，恢复包含端点的对拍并全部通过。该修正是共享命中语义的一部分，未放宽测试点到任意较大容差。
- 本轮所有失败都在本地自动测试中复现并修正，没有把失败隐藏为"预期差异"；最终报告保留这条边界说明，后续若改变弧采样步数需重新对拍。

### 本轮工作量（会话记录）

- 本轮从 08:54 开始，核心实现和两端验证在 09:16 左右通过，约 22 分钟墙钟；包含编译、一次对拍失败定位、修复后重跑、iPad/Android 回归与 iPhoneOS 编译。该数字含工具等待，不等同于可承诺的工时。
- 新增/修改的共享交互、测试与 iPad 适配约 900 行；没有新增 Android UI 事件分支；Android 只增加原生 C ABI 冒烟探针并重新打包。没有真人操作数据。
- 共享用例通过率：主机 `interaction.selection` 通过（约 0.5 s/轮）；iPad 模拟器 `verifySharedSelection`/`verifySharedMeasure` 与完整套件通过。Android 只在模拟器上通过同一个 C ABI 的探针，不构成硬件验收。

## 未完成项（M3 后续）

1. **多选成组拖动**：选择集已共享且可在 iPad 多选，但 `rad_drag_*_v1` 仍只接单个选中直线；多选移动继续走旧 `SketchMotion`/`dragTarget` 路径。
2. **端点传播与弧变径的共享化**：M1 只覆盖单条选中直线；弧/圆拖动、半径拖动、以及全部约束下的传播仍以 Swift `EdgeMeasurements.dragged` 和 `SketchMotion` 为准。本轮只共享了命中、测量值/锚点，未迁移 `command`、`dragged`、`polar`、`reshape`。
3. **数值意图**：长度/半径等数值输入仍由 Swift `EdgeMeasurements.command` 生成 `SketchCommand`，共享层目前只提供测量值和锚点，不是完整数值编辑会话。
4. **笔迹识别**：`PencilStroke.recognize`、`PencilArcTracker` 仍在 [Modeling.swift](../../apps/ipad/Rad3D/Modeling.swift) 的 Swift 实现，未进 C++ 回放。
5. **通用标注布局/腰形槽**：没有把 `WorkspaceControls` 的布局或新增槽工具的事件路径迁移完；"新增一个腰形槽无需新事件分支"尚未验证，因此不宣称达到 M3 完成条件。
6. **Android UI 选择/测量**：Android 只有原生冒烟探针；画布仍固定选中第一条直线，无点击选择、无弧/圆编辑，画布仍只画直线。Android 实体触笔设备的 M2 硬件验收仍未完成。
7. **跨端互读与硬件**：没有新的 iPad↔Android 工程互读或真机触笔数据；Android 仍不编译异步 `PreviewJob`（NDK 27 `stop_token` 限制）。
