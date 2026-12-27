# Rad3D M0/M1：交互回放与共享拖动

2026-12-22 · [跨平台交互规则](../06-interaction-rules.md) · [iPad 计划](../guides/ipad.md) · [当前状态](../../STATUS.md)

> 后续进展（2026-12-22）：Android M2 首轮模拟器验证已完成，见 [Android M2 报告](m2-android.md)。本报告其余内容保留 M0/M1 当时范围；Android 实体触笔设备仍未验证。

## 结论

M0 与 M1 的首轮实现已经落地。当前默认把「单个已选直线、仅含直线轮廓、只使用水平/竖直/重合约束」的端点拖动和整边平移交给共享 C++20 交互层；其余既有交互继续走 Swift 路径。拖动预览不写入正式文档，抬笔只提交一次候选，取消和版本失效不写入。

本轮验证范围：主机 C++ 回放、iPad 模拟器完整自检（含旧路径对照与 C ABI 提交/撤销/保存重开）、已配对 iPad Air 11 英寸（M4）真机自动部署自检。**该阶段未开始 M2；后续 M2 模拟器结果见 [Android M2 报告](m2-android.md)，仍没有 Android 实机数据、真人持笔与性能测量。**

## 实现范围

| 项目 | 当前已实现 | 当前未迁移 / 保留旧路径 |
|---|---|---|
| 共享核心 | `rad_drag_begin_v1` / `rad_drag_feed_v1` / `rad_drag_destroy_v1`；C++20、无 UIKit/OCCT 依赖 | 完整工具状态机、鼠标/触控板/S Pen、Android JNI |
| 操作 | 单个选中直线的端点拖动、整边平移、临时吸附、取消、抬笔提交 | 多选、圆弧/圆、笔迹识别、数值输入、线体/控制点以外的图元 |
| 约束 | 共享层保持水平、竖直和重合关系；提交仍由现有核心 `constraints::check` / reshape 校验 | 任意拖动求解、group 多目标约束、新的约束关系 |
| 平台 | iPad `SharedDrag.swift` 适配器；默认使用共享路径，`--legacy-sketch-drag` 强制旧路径 | Android 适配器与回放 |
| 验证 | 主机 `rad3d_replay`、模拟器/真机内 Swift 对照、C ABI 提交/撤销/重开 | 真实 `UITouch` 注入、真实 Apple Pencil、压力/倾角、掌触、悬停和延迟 |

主要文件：[interaction.h](../../core/include/rad3d/interaction.h)、[drag.cpp](../../core/src/interaction/drag.cpp)、[interaction_replay.cpp](../../tests/interaction/interaction_replay.cpp)、[SharedDrag.swift](../../apps/ipad/Rad3D/Adapters/Interaction/SharedDrag.swift)、[DragReplay.swift](../../apps/ipad/Rad3D/Verification/DragReplay.swift)、[sketch-drag-v1.json](../examples/sketch-drag-v1.json)。iPad 入口在 [SketchModel.swift](../../apps/ipad/Rad3D/Editor/Tools/Sketch/SketchModel.swift) 的 `dragTarget` / `moveGeometry` 接入，并复用 [Rad3DApp.swift](../../apps/ipad/Rad3D/App/Rad3DApp.swift) 的 `applySketch`、版本检查和一次撤销。

## 工作单（规则第 7 节）

### 需求、不变行为与操作序列

- 保留现有 iPad 版本和界面；优先交付一条完整操作：选中直线的端点拖动与吸附，同时覆盖可选整边平移。
- 按下时只接受笔输入，锁定当前一次接触；指触导航、第二指针、错误输入不改变当前操作。原有笔绘图和手指导航分离不变。
- 端点命中先于边命中：点击位置在选中边端点的 `min(13 / scale, 0.34 × 弦长)` 内为端点拖动；否则若在选中边 `14 / scale` 内为整边平移；都不满足则不捕获，继续原有画笔或选择逻辑。
- 视图坐标以左上为原点、Y 向下，经与旧 Swift 相同的 pivot/旋转/缩放/中心变换进入草图毫米坐标。角度在 C++ 内使用弧度，边界只转换一次。
- 移动阈值 4 逻辑点；未超过阈值的按下/抬笔不写文档。关闭吸附时不计算临时吸附。
- 吸附以 `11 / scale` 进入，以 `11 × 1.45 = 15.95 / scale` 退出；已锁定目标在退出范围内优先保持，否则重新按候选距离选择。C++ 的候选遍历采用固定点索引顺序，不依赖哈希表遍历。
- 抬笔使用最后一个有效预览，不因抬笔跳点重新分类或重新吸附。没有有效预览的抬笔按原有轻点选择路径处理。

### 能力、意图与 C ABI

- `rad_drag_config` 带结构大小、选中边索引、吸附开关、文档 revision、视图原点和 view→UV 变换参数；`rad_drag_begin_v1` 验证固定宽度结构、有限坐标、边索引和零长边后返回不透明句柄。
- `rad_input` 一次只接受实测笔样本（`RAD_PEN`）；`rad_drag_feed_v1` 接收有序样本批次，输出帧状态、意图（端点 / 平移）、吸附来源与目标的草图毫米坐标、预览点索引；点数组只在下次 feed 或 destroy 前有效，调用方立即复制。
- Swift 适配器把草图直线顶点和边转成固定宽度数组，把水平、竖直、重合约束转成连接位，再从 C++ 点数组构造唯一的 `reshape` 候选命令。C++ 不拥有、不修改 OCCT 文档或 Swift 模型。
- 共享路径只接一个选中边；若文档含圆弧、圆、重启边、其他约束或多选，适配器返回 `nil` 并回退既有 Swift `SketchMotion`。`--legacy-sketch-drag` 可无条件关闭共享路径，保证只有一个提交者。

### 固定量、可变量、拓扑与退化

- 端点拖动固定另一端；共享层的移动集合含选中端点、坐标完全相同的顶点，以及经水平/竖直/重合约束按轴传播的顶点。整边平移同时移动选中边两端，并传播相同关系，不把整段相邻边误当成刚性整体。
- 当水平或竖直传播到达固定端点时，移除该轴的移动与吸附自由度；顶点只按仍允许的轴移动。重合约束和数值完全相同的顶点只施加一次位移。
- 预览和提交都拒绝零长边（`1e-7 mm` 阈值）和无效（非有限）坐标；无法继续得到有效候选时保留最后有效预览，不提交无效状态。
- 临时吸附只改变本次提交后的几何位置，不自动创建持久约束；拓扑共享和已存在的 H/V/重合约束保持在共享层传播，最终候选仍由核心检查。

### 预览、取消、提交、撤销与版本

- 预览只写 Swift 的 `movingSketch` 覆盖层，不改 `draft`、正式文档、撤销栈或磁盘；取消（包括系统取消调用入口）丢弃预览并释放 C++ 句柄。
- 抬笔提交使用最后预览生成一条 `reshape`；`ContentView.editActiveSketch` 捕获按下后的 `committed.revision`，通过 `PlateSession.applySketch(_:baseRevision:)` 经 `rad3d_sketch_next` 校验 revision、约束和关联实体，成功后只产生一次历史记录。
- `rad_drag_feed_v1` 的 revision 与按下时不一致即返回中止；`applySketch` 的旧 revision 同样被核心拒绝，均不产生写入。取消、低于阈值、回到原位、零长边退化或几何无变化不产生提交。
- 一次拖动结束后选择状态保留；没有有效的候选、冲突或版本不符时界面显示错误且不破坏最后稳定草图。文件格式没有变化。

### 平台部分与能力缺失路径

- iPhone/iPad UIKit 继续只把被捕获的 Apple Pencil `UITouch` 送给拖动入口；指触仍只用于原有导航/尺寸数字操作。未迁移路径仍由 `SketchMotion` 处理。
- 输入适配器当前对一次捕获的触摸使用固定 pointer id=1，由 `SketchSurface` 的触摸捕获保证单笔；没有 Apple Pencil 压感/倾角/悬停的依赖，也不使用这些字段。
- 该阶段没有 Android 代码；后续 M2 已补 CMake 共享构建、JNI、密度换算、Activity/JNI 生命周期和模拟器文件验证，见 [Android M2 报告](m2-android.md)。真实掌触过滤、实体触笔和延迟仍待验证。

## 自动回放与验证

### 1. 主机无 UI 回放

[examples/sketch-drag-v1.json](../examples/sketch-drag-v1.json) 由 `rad3d_replay` 直接读取。每个 case 从同一初始快照开始；既逐条输入，也把事件作为单批输入，并断言两种分批方式结果一致；重复 feed 与错误返回被拒绝。最后一个 move 的吸附点、意图、提交次数、几何和未选中轮廓都核对，坐标容差 `1e-6 mm`。

- 首个三例：`shared-endpoint`（跨轮廓共享顶点）、`translate-edge`（整边平移）、`cancel`（取消不写）。
- 本轮新增六例：`hysteresis`（吸附滞回）、`release`（退出吸附范围）、`move-start`（移动起点）、`sub-threshold`（低于阈值不写）、`return-to-origin`（回到原位无变化）、`no-collapse`（吸附成零长边时回退自由移动）。
- C++ 边界用例另外覆盖：第二指针忽略、指触不能启动、H/V 传播、关闭吸附、时间倒退、旋转视图、相同坐标顶点/重合链接一起移动且不拖动无关远端、轻点状态、零长边拒绝、非有限输入、错误阶段与错误 ABI、空批次和空句柄。

实际运行：

```sh
cmake --build build/interaction -j 4
ctest --test-dir build/interaction --output-on-failure
./build/interaction/rad3d_replay docs/examples/sketch-drag-v1.json
```

结果：`interaction.replay` **1/1 通过**，CTest 报告 0.42 秒；`rad3d_replay` 输出九个 case 的 `PASS` 与 `PASS boundary cases`。

### 2. iPad Swift 对照与事务验证

`verifyKernel` 先运行 `verifySharedReplay`，再运行原有 `verifySketchDrags`、`verifyEndpointDrags`、`verifyLinePlacement` 等自检。`DragReplay.compare` 对每个 JSON case 同时执行旧 `SketchMotion` 与共享路径（复用 `SketchSurface` 的 `dragTarget` / `moveGeometry` / `cancel`，不向 UIKit 注入 `UITouch`），比较预览序列、吸附点、命令剖面和选择集，按 `1e-6 mm` 容差比较坐标。

- JSON 九个 case 全部通过；最后画布草图和事务测试断言最终几何、吸附点、提交次数和撤销次数。
- `verifySharedReplay` 通过 `PlateSession.applySketch` 走 C ABI：提交后核对目标新增草图的剖面；保存、重新打开后核对完整草图快照；撤销一次返回原草图。它按新增草图 id 定位目标，避免把同时创建的建模底稿误当成回放草图。
- 先用旧 revision 调用 `applySketch` 必须被拒绝，再用正确 revision 提交成功；这验证了版本失效没有写入，且后续提交没有被错误消费。
- 适配器专项还用 `DragReplay.verifyAdapter` 构造了五个非 JSON 用例：跨轮廓等高顶点一起移动且不吸附（`equal-vertices`）、闭合轮廓水平/竖直约束只沿允许轴移动（`axis-constraints`）、轻点端点追加顶点选择不产生命令（`tap-selection`）、旋转 90° 且视图点/mm 为 10 的坐标换算（`rotated-view`）、含圆时共享路径拒绝捕获而旧路径可用（`fallback`）。

### 3. 既有 iPad 回归

- macOS 核心构建：`cmake --build build/mac --target rad3d_verify -j 4` 后 `ctest --test-dir build/mac --output-on-failure`，**28/28 通过**（新增 `interaction.replay`；总时长约 4.96 秒）。原有 `geometry.*` 全数通过。
- 模拟器：`./scripts/test-ipad.sh` 通过内核与 Metal 拾取、工程重开、STEP/STL 回读、`ui-flow`；内核报告包含 `replay=ok`，仍通过原有 10 轮建模、端点/草图拖动、多选、约束、尺寸和重建检查。
- 强制旧路径：在模拟器上以 `--verify-kernel --legacy-sketch-drag` 运行同一内核报告并通过；因此功能开关可切回旧路径，回放对照则始终同时运行两路径。
- 主机 C++ 严格警告编译（`-Wall -Wextra -Wpedantic`）对 `drag.cpp` 无警告；`git diff --check` 无空白错误。RapidJSON 头文件自身在严格模式下的弃用警告不计入本项目代码。

### 4. 真机部署与自动自检

本轮通过 [`scripts/build-ipad.sh`](../../scripts/build-ipad.sh) 生成 `iphoneos` Release 构建，并由 [`scripts/test-ipad-device.sh`](../../scripts/test-ipad-device.sh) 使用已配置的签名和已解锁配对的 iPad Air 11 英寸（M4）重新编译 Debug、安装、重启并运行内核、Metal 拾取、工程重开、STEP/STL 回读和 UI-flow 自检。实际输出为：

- kernel：`PASS sessions=10 bodies=1 volume_mm3=23482.407105255374 ... drag=ok groupMove=ok endpointSnap=ok replay=ok ... sketch=ok`
- pick：`PASS faces=[2, 5, 6, 7, 1, 10] rims=12,22 距离 74.000 mm 间距 6.000 mm ... projection=true`
- reopen：`PASS reopen STEP STL`
- ui-flow：`PASS ui-flow sketches=2 objects=copy/rename/visibility/delete constraints=4 dimension=100->120 rebuild=ok undo=ok viewCube=ok`

设备首次安装时处于熄屏锁定状态，系统以 `Locked` 拒绝安装；解锁并保持亮屏后重新安装、启动和四组自检全部通过。脚本结束会重新启动正常的 Debug 应用。

> 真机报告与实际部署的输出记录在本地 `build/ipad-device/`，不提交签名材料、设备标识、用户工程或原始笔迹。

## 未验证项与后续

- **Android（M2）在该阶段未开始。** 后续 M2 的模拟器首轮见 [Android M2 报告](m2-android.md)；仍没有 Android 实体触笔设备或跨端互读数据，iPad 自检不能作为 Android 验收。
- **共享覆盖有意保持很小。** 圆弧/圆/样条、多选、笔迹识别、数值意图、参数标注锚点、任意约束求解、二维/三维手柄系统仍走旧 Swift 路径或尚未实现。
- **真实硬件交互待人工验收。** 本轮回放调用拖动代码路径，真机自动自检没有注入真实 `UITouch`/Apple Pencil 硬件事件；抬笔抖动、掌触、压力/倾角、悬停、误采纳、延迟和手感需要真人持笔记录。设备连接、安装和系统测试通过不等于这些项目通过。
- **性能未测。** 未记录拖动预览/提交延迟分位数、帧率、内存峰值或 Android 工作量；不以通过率推算日历工期。
- **回退办法。** 本轮没有持久化格式变化。共享路径有问题时用 `--legacy-sketch-drag`，或移除 `SketchModel.dragTarget` 的共享分支即可回退到旧 Swift 路径；不迁移、不损坏已有工程。

当时下一步按规则第 9 节进入 M2：在 Android 上用同一 CMake 源构建交互库，接原生输入和最小二维画布，完成一次真实提交与重开，再比较 Android 独有工作量；M1 的共享范围之外先保留旧路径，不扩大一次性迁移范围。该 M2 模拟器首轮已见 [Android M2 报告](m2-android.md)，实体触笔设备仍待验证。
