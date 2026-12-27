# Rad3D M3：共享交互工具迁移完成报告

2026-12-22 · [跨平台交互规则](../06-interaction-rules.md) · [第一阶段：共享命中、选择与标注锚点](https://github.com/RadStudioTeam/Rad3D/blob/19f3eafd7a1445d7b79fe63677cf67551197cbfd/docs/reports/m3-shared-hit-selection.md) · [M2 Android](m2-android.md) · [当前状态](../../STATUS.md)

> 后续：M4 已补充共享三维选择/面推拉与双端 C ABI 互读，见 [M4 报告](m4-shared-picking-interop.md)；本报告保留 M3 交付时的范围与未覆盖项。

## 结论

M3 的共享交互迁移已完成：选择与多选、端点传播与成组拖动、弧/圆/直线拖动、弧变径、数值意图、笔迹识别与实时弧跟踪、通用测量/标注锚点，以及腰形槽轮廓生成，都在无 OCCT/UIKit 的 `core/interaction` 中实现。iPad 默认交互路径使用这些共享实现；Android arm64 编入同一 `rad3d_interaction` 并运行同一组 C ABI 的原生 M3 探针（motion/edit/recognition/slot）。

**完成口径的边界：** 这里完成的是 M3 的共享工具迁移和双端 C ABI 复用。Android 交互画布仍是 M2 的最小直线演示（单条选中线拖动），没有把多选/弧变径/笔迹识别/数值编辑器做成 Android UI；M3 在 Android 侧由原生探针验证共享库命令，**不是 Android 全工具 UI 验收**。M2 的 Android 实体触笔验收、iPad 真机复测和跨端工程互读仍未完成。

腰形槽用共享 `rad_slot_profile_v1` 生成普通 `rad_profile_view`/`rad_segment_view`，再直接走通用选择、测量、`rad_motion_update_v1` 与数值编辑；没有新增触摸/设备事件分支。iPad 的 `--show-slot` 入口只调用该共享生成器并进入普通草图状态，截图见 [m3-slot.png](../references/m3-slot.png)。它不是新增的常驻工具栏按钮。

## 本轮交付

| 共享模块 | 内容 |
|---|---|
| [motion.h](../../core/include/rad3d/motion.h) / [motion.cpp](../../core/src/interaction/motion.cpp) | `SketchMotion` 的 C++ 端口：移动集合与拓扑连接、H/V/coincident 传播、端点传播、多选同一位移、弧通过点随弦旋转/缩放、圆平移、吸附滞回、零长边回退；`rad_motion_update_v1` 每次从不可变源几何算出同形状候选 |
| [sketch_edit.h](../../core/include/rad3d/sketch_edit.h) / [sketch_edit.cpp](../../core/src/interaction/sketch_edit.cpp) | `EdgeMeasurements.command` 的共享数值意图：坐标/方向/半径/扫角/弧长 reshape，以及长度/圆半径的 dimension 结果；校验值域与几何允许字段；`rad_measure_edit_v1` |
| [recognition.h](../../core/include/rad3d/recognition.h) / [recognition.cpp](../../core/src/interaction/recognition.cpp) | `PencilStroke.recognize` 与 `PencilArcTracker` 的完整 C++ 端口：49 点等距重采样、两次 [1,2,1]/4 平滑、直线/圆/弧判定、最小二乘圆、连续跟踪、半径回拖/反向拖动/闭合圆状态；C ABI `rad_recognize_stroke_v1`、`rad_arc_tracker_*_v1` |
| [slot.h](../../core/include/rad3d/slot.h) / [slot.cpp](../../core/src/interaction/slot.cpp) | 由中心线两点和宽度生成两条直线 + 两段半圆的闭合轮廓（4 段）；`rad_slot_profile_v1` |
| [sketch_geometry.hpp](../../core/src/interaction/sketch_geometry.hpp) | 共享内部几何助手（闭合/顶点/弧心、`from|to`、nice rounding/tie）供 selection、motion、edit 共用；不是公开 ABI |
| [SharedMotion.swift](../../apps/ipad/Rad3D/Adapters/Interaction/SharedMotion.swift) | `SharedSketchMotion`：Swift `Draft` ↔ 同形状视图；`SketchMotionDriver` 在共享/旧 Swift 间切换；`dragTarget`/`moveGeometry` 默认走共享 motion |
| [Modeling.swift](../../apps/ipad/Rad3D/Editor/Modeling.swift) | `PencilStroke.recognize` 和 `PencilArcTracker` 改为调用共享 C ABI；旧 Swift 重采样/拟合/跟踪实现已删除，`SketchSurface` 的墨迹识别和实时弧线使用同一 C++ |
| [SketchModel.swift](../../apps/ipad/Rad3D/Editor/Tools/Sketch/SketchModel.swift) | `EdgeMeasurements.command` 改为共享 `rad_measure_edit_v1`（旧 Swift 实现仅作无法测量时兜底）；`dragged` 的非变径路径调用 `SharedSketchMotion`；新增 `verifySharedSlot` |
| [SharedSlot.swift](../../apps/ipad/Rad3D/Adapters/Interaction/SharedSlot.swift) | 共享腰形槽轮廓 → `Draft`；`--show-slot` 用普通草图状态显示，后续选择/拖动/标注走既有路径 |
| [rad3d_jni.cpp](../../apps/android/app/src/main/cpp/rad3d_jni.cpp) | Android 原生 M3 探针：`motionProbe`（端点传播、H/V/coincident、成组、吸附、弧扫角保持）、`editProbe`、`recognitionProbe`、`slotProbe`；`PASS m3 motion=1 edit=1 recognition=1 slot=1` |

## 行为与不变量

### 拖动（`rad_motion_update_v1`）

- 移动集合由选择（边/圆/顶点）或显式端点 handle 决定；闭合链首尾、共享端点、重启段各只移动一次。每组移动从原始几何计算位移，不逐帧累加。
- 端点拖动固定另一端；单边平移保持方向和长度；多选共用一次位移并保持相对位置；弧通过点在旧弦/新弦的局部坐标中变换，保留有向扫角和优/劣弧分支；圆只移动圆心。
- H/V 约束分别进入 x/y 节点传播；coincident 同时传递；未知约束不进入 motion（与原 Swift 路径一致，后续由核心求解/提交校验）。吸附候选为未移动的共享顶点，`10/scale` 逻辑容差进入，`usePrevious` 保持 `1.45×` 退出带；吸附使任何受影响边小于 1e-7 时回退到无吸附的原始位移。
- 入口验证 ABI 尺寸、几何、选择/约束下标；输出数组必须与输入同形。无隐藏状态、无分配；调用方拥有手势生命周期、阈值和提交。

### 数值编辑（`rad_measure_edit_v1`）

- 坐标字段 `y=false/true` 只改对应 u/v；`direction` 固定起点和长度；弧的 radius/sweep/arcLength 以共同圆心重算端点与 through；闭合链首尾副本同步；圆只改 `start`（圆心）。
- `length`（直线或任意线性字段）与 `circle + radius` 返回 `RAD_EDIT_DIMENSION`（只带 contour/index/value，调用方构造 dimension 命令）；其余返回 `RAD_EDIT_RESHAPE` 并全量写回同形几何。值域与字段有效性（如直线不能 edit sweep，弧不能 edit length）在共享层拒绝。
- 与旧 Swift 相比的严格化：旧 `EdgeMeasurements.command` 对未列入 `fields` 的字段仍可能生成退化 reshape；共享编辑明确拒绝它们（例如 line sweep、arc length），UI 正常字段不变。

### 笔迹识别与实时弧

- 阈值、重采样点数、平滑、直线/圆/弧分支与 `PencilArcTracker` 状态机逐条移植；C++ 测试和 iPad 自检均覆盖直线抖动、浅弧、优弧、闭合圆、半径回拖、反向拖动与最终闭圆。
- `PencilArcTracker` 现在是拥有 C 侧句柄的 `final class`；测试中的 `var adjust = tracker` 旧值拷贝用例改为按点重放到 i==18（C++ handle 没有隐式值拷贝）。除这个测试调整外，调用方 API 保持。
- 识别不再有 Swift 算法副本；操作仍由 `SketchSurface.collect` 提供按时间排序的原始点，共享层只做数学与状态。

### 腰形槽和不新增事件分支

`rad_slot_profile_v1` 只生成 1 个闭合 profile、4 段（line/arc/line/arc）；选择用 `rad_pick_v1`、标注用 `rad_measure_*`、移动用 `rad_motion_update_v1`、数值改弧半径用 `rad_measure_edit_v1`。C++ 测试 `interaction.slot` 验证了顶点优先级、四条边/半圆弧命中、半径 5 / 扫角 180°、整槽成组移动后仍闭合；Android `slotProbe` 和 iPad `verifySharedSlot` 也运行同一 C ABI。没有为新轮廓增加触摸分支或平台数学。`--show-slot` 仅用于模拟器显示，不构成产品化工具入口。

## 验证（2026-12-22）

### 主机 / macOS / iPad

- `ctest --test-dir build/interaction --output-on-failure`：**6/6 通过**（`interaction.replay`、`selection`、`motion`、`edit`、`recognition`、`slot`；约 2 s 全量）。新增 C++ 测试文件：
  - [interaction_motion.cpp](../../tests/interaction/interaction_motion.cpp)：端点 snapping/hysteresis、H/V/coincident、成组平移与圆、闭合接缝、disabled snap、非法 ABI。
  - [interaction_edit.cpp](../../tests/interaction/interaction_edit.cpp)：弧半径/扫角/弧长/中心/中点/起终点、直线方向/中点、长度/圆半径 dimension、值域/字段边界。
  - [interaction_recognition.cpp](../../tests/interaction/interaction_recognition.cpp)：识别与 tracker 的线/弧/圆、噪声、回拖、闭圆和 API 契约。
  - [interaction_slot.cpp](../../tests/interaction/interaction_slot.cpp)：腰形槽生成、命中、测量、整槽成组移动、退化输入。
- `ctest --test-dir build/mac --output-on-failure`：**33/33 通过**（约 6.55 s）。
- `./scripts/test-ipad.sh`：iPad 模拟器完整套件通过（`PASS faces=...`、kernel 含 `replay=ok`、`reopen STEP STL`、`ui-flow ... dimension=100->120 rebuild=ok ...`）。
  - 现有 `verifyLinePlacement`、`verifySketchDrags`（弧平移/半径拖动、多选组）、`verifyEndpointDrags`、数值 inspector、弧 ingress/storage、`verifySharedSelection`、`verifySharedMeasure`、`verifySharedSlot` 都在共享路径开启时通过。
  - 识别测试的 4 组抖动输入经共享 tracker 均保持 `.line`；两种方向在 18/36/54/68 更新点上 arc 的 start/end/radius/sweep 通过；i=18 的半径回拖/反向拖动和最终闭合圆通过。
  - 另做了一次临时 Swift↔C++ 识别逐条对照（未入库）：561 条自检记录 0 kind 差异、最大数值差 2.4e-13；320 条确定性 fuzz 轨迹 0 识别/tracker kind 序列差异、最大数值差 5.7e-13。该对照只作迁移证据，不代替正式测试。
- `cmake --build build/iphoneos --config Release ... CODE_SIGNING_ALLOWED=NO`：iPhoneOS Release 编译通过（未部署真机）。

### Android 模拟器

- Android 15（API 35）arm64 模拟器，`./scripts/test-android.sh`：冷启动 AVD、安装 Debug APK、M2 文档自检、合成触笔 View 探针和 M3 原生探针全部通过：
  - `PASS m3 selection=1 measure=1`
  - `PASS m3 motion=1 edit=1 recognition=1 slot=1`
  - `PASS m2 load=1 ...`、`PASS ui stylus=1 history=1 ...` 其余 M2 行继续通过。
- M3 Android 探针与主机 C++ 测试使用同一组几何/操作语义：端点+arc 联合草图的吸附/传播、直线+弧多选平移、弧半径 reshape、直线长度 dimension、1.2 rad 弧识别、90° 半径 tracker、腰形槽命中/测量/整槽移动。它们调用相同 `rad_*` C ABI，但**不是** Android 画布 UI 操作。

### 失败与修正

- `rad_measure_edit_v1` 初版把 `dv` 写成 `y ? 0 : value-old.v`，导致 y=false 的坐标编辑同时改了 v；C++ `interaction.edit` 首先在链接后的弧序列上失败，改为 `y ? value-old.v : 0` 后通过。后续 Swift inspector 数值测试也在共享路径下通过。
- 为迁移明确拒绝 `fields` 之外的字段后，C++ 测试的 line sweep 退化情况被堵住；UI 正常字段（length/radius/sweep/arcLength/direction/start/end/middle/center）不变。
- 共享 motion 的 C++ 测试首次运行即通过；iPad 现有拖动/组移动/endpoint/inspector 回归在默认共享路径下通过。
- 识别迁移由独立实现与原 Swift 算法在完整自检轨迹和 fuzz 上对照，未发现 kind 差异；正式 C++ 测试也已通过。
- 没有把 M3 的 Android UI 尚未扩展、Android 实体笔或 iPad 真机复测说成已验证。

## 工作量记录（本轮会话）

- 本轮从 09:25 左右开始，共享模块、iPad 接入、Android 探针、全量回归、槽截图与文档在约 09:44 前完成；墙钟约 19 分钟（不含之前 M3 第一阶段）。这是自动会话时间，不是人工工期。
- 新增共享 C++ 源码约 1300 行（含内部几何头），新增主机测试约 990 行；iPad 适配/接入约 350 行改动；Android JNI/Java 探针约 200 行。平台专用接触点：C ABI 数组转换、现有 `dragTarget`/`moveGeometry` 的选择路由、`--show-slot` debug 入口；没有新增触摸事件类型分支。
- 共享用例通过率：主机 6/6 CTest；macOS 33/33；iPad 模拟器全套；Android 模拟器全部 M3/M2 探针和 UI 探针。没有真人持笔误操作数据。

## M3 完成状态与未覆盖项

- **共享层完成**：选择/多选、端点传播、弧变径、笔迹识别、数值意图、标注锚点、腰形槽均不再由 iPad 平台数学重复实现；旧 Swift 识别算法已删除，旧 `SketchMotion`/`EdgeMeasurements.legacyCommand` 仅作为 `--legacy-sketch-drag` 或共享非法视图的兜底保留。
- **Android 交互范围**：仍是 M2 的固定直线草图、单条选中边拖动和 `SketchView` 适配；未接选择/多选/弧/圆/笔迹/数值编辑的 Android UI。Android M3 是共享库和命令的原生验证；完整的 Android 工具 UI 属于后续产品化工作。
- **真机边界**：没有 Android 实体触笔设备；M2 的 Android 真机项继续待验收。iPad 仅模拟器跑全套，真机未重装验证；iPhoneOS Release 只编译。
- **跨端及其他**：没有 iPad↔Android 工程互读测试；没有硬件延迟/性能分位数据。Android 仍不编译依赖 NDK 27 不完整 `std::stop_token` 的异步 `PreviewJob`。
- **腰形槽**：生成器和 `--show-slot` 显示/自检已完成，但没有加入常驻工具栏或产品化的创建手势/撤销入口；轮廓不声明永久相切或宽度驱动约束。
- **旧路径保留**：`--legacy-sketch-hit`、`--legacy-sketch-drag` 和 Swift `SketchMotion`/`legacyCommand` 还在，便于回退与对拍；删除它们前需要在真机与所有文件样例上完成后续验收。
