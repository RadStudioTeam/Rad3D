# Shapr3D 交互逻辑调查与 Rad3D 对照

2026-12-23 · 响应用户要求：在三维界面未建模时应显示空白世界坐标；完成草图后不应进入“继续编辑”的中间界面；应先系统调查 Shapr3D 的交互逻辑。

## 调查来源

以下均为公开的 Shapr3D 支持文档、教程页或官方社区帖子（检索日期 2026-12-23）：

- [Tool/Action gestures, shortcuts and hotkeys](https://support.shapr3d.com/hc/en-us/articles/10810100237724)：触摸/笔手势表；**Start sketch = use your pen to start drawing；Finish sketch = tap on an empty area of the grid；Select whole/full object = tap twice with the pen / double-click**；Adaptive User Interface 按选择显示工具；Sketch 工具可从世界平面或平面/面开始。
- [Grid and sketch settings](https://support.shapr3d.com/hc/en-us/articles/13079113458332-Grid-and-sketch-settings)：新项目进入 modeling space 后 grid always on，有世界 X/Y/Z 轴；可控制网格所在平面。
- [Create sketches](https://support.shapr3d.com/hc/en-us/articles/12469688911516-Create-sketches)：在世界网格、构造平面或实体平面上创建草图；退出草图回到 3D 视图；可在 3D 选中草图再编辑。
- [Extrude](https://support.shapr3d.com/hc/en-us/articles/7874453786908-Extrude)：Extrude 从 face(s) 或 **closed sketch profile(s)** 创建/添加/切除/求交几何；选择后在 gizmo 输入距离；结果类型自动建议且可改。
- [Tools menu: Extrude tool](https://support.shapr3d.com/hc/en-us/articles/7874453786908-Tools-menu-Extrude-tool)：先 Tools > Extrude（或 adaptive 工具），再选择 sketch profiles / planar faces；支持 direction、extent、start、draft、Boolean。
- [Bracket Mount: Modeling Basics in Shapr3D](https://support.shapr3d.com/hc/en-us/articles/12470669638300-Bracket-Mount-Modeling-Basics-in-Shapr3D)：教程明确“closed sketch has a fill color. This indicates that you can turn it into a 3D body. Select the sketch profile and pull it... To get out to 3D view...”以及从顶面进入草图。
- [Sketching made simple Chapter 7 – Close a sketch profile](https://app.shapr3d.com/learn/videos/sketching-made-simple-in-shapr3d-chapter-7-close-a-sketch-profile)：闭合轮廓在 3D 中可选中；开放轮廓不可选；双击一条线选中整个连通 profile；闭合后才能拉伸。
- [Full design walkthrough](https://support.shapr3d.com/hc/en-us/articles/26650023443228-Full-design-walkthrough)：“go into a 3D view, exit sketch. Then I will select these two sketch profiles, go to Extrude... cut this out”。
- [Keyboard shortcuts, gestures, and hotkeys](https://support.shapr3d.com/hc/en-us/articles/7873906073884-Keyboard-shortcuts-gestures-and-hotkeys)：键盘/触笔选择、全选、选择过滤器、双击选整对象、Shift 多选等；过滤器是可选的快捷切换，不是必须先选模式的步骤。
- [Shapr3D Community: How to combine sketches/lines together to extrude?](https://discourse.shapr3d.com/t/how-to-combine-sketches-lines-together-to-extrude/38639/10)：社区明确“in sketching mode... To extrude you need to be in 3d mode”；闭合面/闭合形状可拉伸，多个闭合面可分别拉伸。
- [Shapr3D Community: Exit sketching](https://discourse.shapr3d.com/t/exit-sketching/28323)：iPad 上通过点背景退出草图，用户反馈曾因 bug 不生效；说明其期望的一步退出方式。
- [Shapr3D Community: Can't extrude a spline sketch](https://discourse.shapr3d.com/t/cant-extrude-a-spline-sketch/38734/2)：开放/未闭合 profile 不能拉伸，闭合后出现可点击的区域和拉伸箭头。

## 归纳出的交互模型

1. **新工程即 3D 建模空间**：不是默认进入 XY 草图；工作区始终显示世界网格与世界坐标轴（X/Y/Z），可旋转/缩放。
2. **进入草图**：用笔直接在网格/平面/面上起笔，或点 Sketch 工具后选择世界构造平面/实体平面。在面上草图是 Sketch 工具后点面，不是双击面。
3. **草图模式**：绘制时是 2D 平面编辑；完成草图是一步：触摸/点击空白网格（笔手势）或 Exit Sketching。**不会**再出现“继续编辑/完成”的暂停屏幕。
4. **完成后留在 3D 并保留草图**：刚完成的草图在 3D 中仍可见；闭合轮廓有填充色、代表可选/可拉伸；开放轮廓不可选。点选闭合 profile → 自适应工具（如 Extrude）或 Tools > Extrude → gizmo/数值 → 确认。草图内没有拉伸入口（Extrude 属于 3D 模式）。
5. **选择自动、按对象类型给工具**：单点选面/边/点或 profile；双击面/整对象选实体（触笔 tap twice）；选择后左侧出现适配工具；多选/过滤器是可选的，不是模式选择器的前置条件。
6. **编辑草图**：在 3D 中选 profile/草图或通过对象/History 重新进入草图；退出后仍回到 3D。
7. **Extrude 的上下文**：新 profile → 自动建议新实体；在已有实体上选面/轮廓 → 自动建议合并、切除或求交（可改）；带 gizmo/数值确认。

## Rad3D 本轮对照改动

### 1) 空白世界（新工程 3D 网格）

- 新工程/新建工程/加载无实体工程不再自动进入 XY 草图，初始状态是 3D 工作区（`draft = nil`）。
- [Viewport.swift](../../apps/ipad/Viewport/Viewport.swift) 支持空场景：`SceneMesh(center:radius:)`、`PlateView.loadMesh` 允许无 vertices/faces/segments；`encode` 在无网格时仍绘制 grid shader；世界网格用 `center/radius` 定位。
- [Rad3DApp.swift](../../apps/ipad/Rad3D/App/Rad3DApp.swift) `worldMesh` 在没有可见实体时提供空白世界中心/尺度（无草图时原点半径 50 mm；有草图时按草图包围盒适配）；`Viewport` 始终渲染，草图画布/投影不再依赖有实体。
- 截图：`build/m45-blank-world.png`（空白网格 + 红/绿轴 + 左侧“草图”工具）。

### 2) 完成草图一步回 3D，不再有“继续编辑”中间屏

- `exitSketch()` 现在直接 `completeSketch()`：关掉草图编辑、回到 3D，**不设置 paused**；不再出现“继续编辑/完成”暂停界面。
- 草图中可直接点 **“完成草图”**（原“退出草图”）；另外新增**点空白网格**完成草图，与 Shapr3D 的“Finish sketch: tap on an empty area of the grid”对齐：手指走 `finishTap`；**Pencil 轻点空白网格**在 `touchesEnded` 的短按分支判断未命中几何/尺寸后调用 `onFinish`（点在边/点/尺寸上仍是选择/改尺寸，不会误完成）。
- 完成后刚退出的草图成为 3D 区域候选（`regionSketchID`），并显示闭合轮廓与填充；底部提示“已退出草图 · 点选 3D 中的闭合草图区域，再选择拉伸/成型”。
- 移除“草图内拉伸/成型”：编辑草图时不显示成型按钮；3D 选中区域后才显示“拉伸/成型/取消区域”。

### 3) 3D 闭合轮廓填充与选择

- [WorkspaceControls.swift](../../apps/ipad/Rad3D/Editor/WorkspaceControls.swift) `SketchOverlay`：所有闭合 profile 在 3D 中有淡蓝填充（表示可选），选中区域变橙色填充/描边；开放轮廓仍仅描边、不可选。
- [Viewport.swift](../../apps/ipad/Viewport/Viewport.swift) `hitSketchRegion` 将候选草图的闭合轮廓按当前相机投影做命中；命中后 [Rad3DApp.swift](../../apps/ipad/Rad3D/App/Rad3DApp.swift) 设置 `regionSketch`，显示自适应区域工具。
- **无实体时的第一段拉伸**也走这条 3D 路线：`beginRegion(.extrude)` 允许 `body = 0`，创建第一个实体；有实体时提供合并拉伸/定深切除/贯穿切除；`--verify-general-modeling` 第一段拉伸已改为 `exitSketch → 选 3D 区域 → beginRegion(.extrude)`，之后顶面圆再次 `exitSketch → 贯区域 → beginRegion(.through)`。
- 截图：`build/m45-finished-sketch-world.png`（3D 网格上保留填充矩形）、`build/m45-selected-region-world.png`（选中橙色 + 拉伸/成型）。

### 4) 双击面选整个实体，不再占用“进入草图”

- `PlateView` 实现 Shapr3D 的手势：**双击面（手/笔）→ 选中整个实体**；长按 0.45 s 仍保留为辅助入口。`Selection.selectBody` 高亮整实体并显示尺寸/体积。
- 取消“双击平面进入草图”；在面上草图改走 **草图菜单 → 在所选面上绘制**（先点选面），与 Shapr3D “Sketch 工具后选面”的模型一致（当前用菜单入口而非独立 Sketch 模式 + 点面）。
- 顶部/视口 VoiceOver 提示同步为“点按自动选择面/边/顶点，双击或长按选择整个实体；从草图菜单可在所选面上绘制”。

### 5) 保持并增强既有内容

- 智能点选（近点/近边/否则面）、边多选、tool-first 圆角/倒角、长按/双击整实体、区域选择、工程管理（含回收站永久删除/清空）、数值图形（无笔）、VoiceOver 值/播报等继续保留。
- `--show-sketch-world` / `--show-sketch-world-selected` 仅用于截图验证“完成草图后 3D 世界 + 闭合轮廓 + 选区”状态。

## 用户第 3 轮补充（Z 轴、构造平面、自动拉伸与 Pencil 拖拽）

- **Z 轴**：`SketchOverlay` 增加世界坐标轴叠加；空白/无实体草图/构造平面模式画 X 红、Y 绿、Z 蓝。默认相机改为斜 3D 视角（`Camera()`），Z 轴可见；grid shader 的 X/Y 轴颜色改为 X 红、Y 绿。**有实体且非构造平面模式时为避免 Canvas 逐帧开销暂只显示 shader 的 X/Y 网格轴**（设备 `memoryProbe=60.2 FPS`；如必须所有视图都有 Z 轴，下一步把 Z 轴移入 Metal shader）。截图 `build/m45-blank-world.png`。
- **三个构造平面**：点击“草图”进入平面选择；在原点绘制三个半透明灰白矩形（XY/XZ/YZ）并标注；Pencil/手指点矩形进入对应平面草图；点一个面可进入该面草图；可取消。重叠处用反投影射线与平面求交取最近交点。截图 `build/m47-planes.png`；自动探针 `planeHit=true planeKinds=0,1,2`。
- **点击闭合轮廓自动激活拉伸 + Pencil 拖拽**：点区域不再只显示“可选拉伸”，而是自动进入 `.extrude` 编辑（默认 6 mm），区域保持橙色，显示蓝色箭头/`6 mm` 标签，顶部编辑条出现“类型：拉伸”下拉（可改合并/定深/贯穿/旋转）；Pencil 在 3D 中上下拖动经 `FaceDrag` 换算为法线方向 mm 并实时预览。截图 `build/m47-extrude-arrow.png`。
- **Pencil 空白世界起笔**：Pencil 在空白 3D 世界按下会开始 XY 草图（首次笔画不自动绘制，抬起后可继续画）；没有 Pencil 时从“草图”选平面或数值图形。
- 自动验证：`planeHit=true`、`region3d=true`；`generalModeling` 仍从空白世界 `exitSketch→3D区域→beginRegion` 完成拉伸/贯穿；真机 `B4493C66…`、模拟器 `AB70A021…` 套件通过。**拖拽箭头/点平面/空白点按的真实触感仍需人工复测**。

## 与 Shapr3D 的差距（未假装完全一致）

- **Pencil 空白世界起笔**：Pencil 按下可进入 XY 草图，但首次移动笔画不自动绘制（需再画）；世界平面选择也可用“草图”按钮或数值图形。
- **拉伸拖拽**：已有自动激活的拉伸编辑、蓝色箭头/数值和 Pencil 上下拖动；仍不是完整三轴 gizmo/多方向手柄，且拖拽只沿平面法线方向；其他方向可改类型/反向。
- **Z 轴显示范围**：空白/无实体草图/构造平面模式显示 Z 轴；有实体视图为性能暂只显示网格 X/Y 轴。
- **一次只支持单轮廓区域**：多轮廓草图仍拒绝按单个区域成型；Shapr3D 支持多闭合面/多选。
- **未做区域/框选、Shift 多选、选择过滤器快捷键**；我们移除了面/边/点模式 Picker，用智能点选 + 双击整实体替代，但不支持鼠标式 Shift 多选（键盘外设）。
- **工具适配顺序/菜单形式不同**：选中面出现推拉/抽壳、选中边出现圆角/倒角、选中区域出现拉伸/成型；不是 Shapr3D 完整自适应工具集；无“先 Tools > Extrude 再选 profile”的 tool-first 拉伸（当前是选中区域后拉伸；圆角/倒角已 tool-first）。
- **草图编辑入口**：通过左侧“对象”列表编辑；未做在 3D 中双击/长按 profile 进入草图，也未做 History/设计历史编辑。
- **面草图入口**：当前需先单点选面，再“草图 → 在所选面上绘制”；未做独立 Sketch 模式后点面或悬停 + Space。
- **世界坐标轴/网格**：网格 shader 绘制轴线和 10 mm 网格；网格中心为当前场景中心（无草图时世界原点），不是每个对象各自原点；没有可自定义网格平面/间距 UI。

## 验证

- 模拟器完整套件通过（最终样本 `build/ipad-samples/AB70A021-573E-40EE-BF3B-9B4D949E7790`）：
  - `generalModeling freeBlank=1 extrude=1 faceSketch=1 through=1 ... volume=23482.407105255377`，第一段拉伸与贯穿都走新的 3D region 路径；
  - `faces=... edgeMulti=true body=true smartPick=true region3d=true planeHit=true planeKinds=0,1,2`；
  - `ui-flow ... numericShapes=ok`；
  - `fileDelivery ... deleteTrash=1 emptyTrash=1`。
- 真机完整套件通过：`build/ipad-device/B4493C66-F444-468B-99C9-CCDF2D478D5A/`（autoSave 0.040 s，frameRate 176 次/58.4 FPS，memoryProbe 181 次/59.9 FPS）。
- 截图：`build/m45-blank-world.png`、`build/m45-finished-sketch-world.png`、`build/m45-selected-region-world.png`。
- 仍**未人工复测**：新空白世界、点空白/完成草图的真实手指、3D 区域选中、无实体拉伸、双击整实体、面草图菜单；自动项验证状态/命令/点击命中数学，不替代真实 Pencil/手指。

## 下一步

1. 请用户按 Shapr3D 流程复测：新工程空白世界 → 左侧草图 → 画/数值矩形 → 完成草图或点空白 → 3D 中闭合轮廓填充 → 点区域 → 拉伸/成型 → 顶面草图 → 完成 → 3D 圆区域 → 贯穿。
2. 若仍要更接近 Shapr3D：补 Pencil 在空白世界直接起笔、gizmo/拖动拉伸预览、多轮廓/多选、区域框选；再做面草图独立 Sketch 模式。
3. 继续人工项：A4 tool-first、A5 双击整实体、A8 项目管理、B/C、系统 picker、Q05、Q06。
