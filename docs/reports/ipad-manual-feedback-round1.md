# 人工验收反馈第 1 轮与修复记录

2026-12-22 · [人工验收清单](ipad-manual-acceptance-checklist.md) · [通用建模 A](ipad-general-modeling-a.md) · [移动端交付计划](../07-mobile-delivery-plan.md) · [当前状态](../../STATUS.md)

## 用户回传结果（实测，非自动推断）

| 项 | 结果 | 用户反馈 |
|---|---|---|
| A1 | 通过 | — |
| A2 | 通过但有交互问题 | 应在退出草图后**点击封闭平面/区域**再拉伸，不应在草图内拉伸（参考 Shapr3D） |
| A3 | 通过但有同样问题 | 与 A2 相同：退出草图后选区域再切孔/成型 |
| A4 | 不通过 | 无法多选边；操作方式也不对（参考 Shapr3D） |
| A5 | 不通过 | 无法选择整个实体 |
| A6 | 通过 | — |
| A7 | 基本通过 | — |
| A8 | 通过但缺项目管理 | 当前没有项目管理页面，无法查看/管理已保存工程 |
| A9 | 通过 | — |

**判定**：真实 Pencil 绘制、尺寸/拉伸/孔/圆角结果、撤销重做、保存重开、导出等主路径已得到人工确认（A1/A2/A3/A6/A7/A9）；但 A2/A3 的操作流程、A4 的多选/圆角操作、A5 的实体选择仍不合格，A8 缺项目管理页面。**里程碑仍不能签收**。

## 本轮已做修复（待用户复测）

### A4：边多选（部分修复）

- [Viewport.swift](../../apps/ipad/Viewport/Viewport.swift)：切换到“选边”时默认打开多选；点第二条边会追加，点已选边会取消；切回“选面”会关闭多选并清空边选择。显式初始化的多选状态（自动测试）保持原有语义。
- 已补 **tool-first**：未选边时左侧有“圆角/倒角”菜单；点“圆角…”进入边工具模式（橙色提示“圆角工具 · 点选边（可多选）”），逐条点边累计，再点“确认圆角/倒角” → 输入半径 → 确认；点“取消工具”退出。原有的“先选边再点圆角”仍保留作为兼容路径。边工具待确认时若点到面/顶点（选择类型不再是边），待确认工具会自动取消，避免误执行。
- 自动探针新增 `edgeMulti=true edgeReset=true`。

### A5：整个实体选择/测量（已实现）

- [Viewport.swift](../../apps/ipad/Viewport/Viewport.swift)：新增“实体”选择类型；在 3D 视口点任意面会把选择转成该 body（`PickID(body,0)`），高亮该实体所有面，并测量尺寸与体积：

```text
body=true bodyMeasure=尺寸 80.000 × 50.000 × 6.000 mm · 体积 23,483.161 mm³
```

  （这是测试网格的体积；精确 B-rep 体积仍由主界面体积/导出校验给出，例如 A 件 23,482.407 mm³。）
- 厚度 6 mm / 孔径 Ø10 mm 仍用面/边测量；整个实体现在可选中看尺寸/体积。

### A2/A3：完成草图后选封闭区域再成型（已按 Shapr3D 流程重构）
- [SketchModel.swift](../../apps/ipad/Rad3D/SketchModel.swift) / [Rad3DApp.swift](../../apps/ipad/Rad3D/Rad3DApp.swift) / [Viewport.swift](../../apps/ipad/Viewport/Viewport.swift) / [WorkspaceControls.swift](../../apps/ipad/Rad3D/WorkspaceControls.swift)：
  - 编辑草图时不显示“拉伸/成型/贯穿切除”按钮；只有“完成草图”（可点空白网格完成）。
  - **完成草图一步回 3D**：`exitSketch()` 直接 `completeSketch()`，不再进入“继续编辑”的暂停中间界面；刚完成的草图留在 3D 中，闭合轮廓带淡蓝填充（可拉伸），开放轮廓只有描边。
  - **无实体时**也能在 3D 里操作：空白世界有网格/世界坐标轴；点闭合轮廓 → 橙色高亮 → 左侧“拉伸/成型”；`beginRegion(.extrude)` 用 body 0 创建第一个实体，不再回到草图平面选区域。
  - **有实体时**：点 3D 中投影的闭合区域 → 橙色高亮 → **自动激活拉伸**（`edit.op = .extrude`，默认 6 mm）并显示蓝色箭头/数值；底部编辑条可切换“类型：拉伸/合并拉伸/定深切除/贯穿切除/旋转”；可用 **Apple Pencil 拖动蓝色箭头上下调整**（`extrudePan` + `FaceDrag`），也可输入数值；“取消”保留选区，确认后提交；刚退出的草图才是区域候选，旧草图不抢点选；点空白区域外会清除选区（候选保留，可再点）。
  - 底部提示：未选时“已退出草图 · 点选 3D 中的闭合草图区域，再选择拉伸/成型”；选中后“已选草图区域「…」· 选择拉伸/成型，或「取消区域」”；自动激活后“拉伸工具已激活 · 用 Apple Pencil 拖动蓝色箭头上下调整，或输入距离后确认”。
  - 当前**一次只支持单轮廓草图**，多轮廓草图仍提示拆分；3D 区域命中是屏幕投影多边形命中，不是 GPU 拾取。
- 截图：`build/m45-finished-sketch-world.png`（完成草图后的 3D 网格 + 填充矩形）、`build/m45-selected-region-world.png`（选中橙色 + 拉伸/成型）、`build/m45-blank-world.png`（新工程空白世界）。
- 自动验证：`--verify-general-modeling` 第一段拉伸与贯穿均改为 `exitSketch → 选 3D 区域 → beginRegion(...)`；`ui-flow` 的退出语义更新；`region3d=true`。详见 [Shapr3D 交互调查与对照](shapr3d-interaction-research.md)。

### A8：项目管理页面（已完成）

- [Rad3DApp.swift](../../apps/ipad/Rad3D/Rad3DApp.swift)：新增 `projectBrowser` 项目管理页；「文件 → 项目管理…」打开：
  - 当前工程、已保存工程（名称/修改时间/大小，当前标记，打开/复制/重命名/移入回收站）；
  - 恢复副本（打开后另存）、回收站（恢复、更多 → 永久删除…、清空回收站…，均有二次确认）；
  - 新建工程、从「文件」导入工程、另存到「文件」；
  - 关闭/新建按钮，打开/重命名/回收站等切换后关闭页面再动作，避免弹窗被 sheet 遮住；复制/恢复在页内更新列表。
- 旧的“文件 → 打开本地工程”嵌套菜单被“项目管理…”页面替代（恢复副本菜单仍保留在文件菜单作为快捷入口）。移入回收站提示改为“可在「项目管理」的回收站恢复”。
- 模拟器项目管理页截图：`build/m37-projects.png`（`--show-free --show-projects`，模拟器 Projects 中放入“演示板件.rad3d”：页面显示已保存工程、打开/更多、恢复副本与新建工程；`build/m34-projects.png` 为早先空工程列表版本）。
- 追加回收站管理：`PlateSession.permanentlyDeleteTrash`（只允许删除 `.trash` 内 `.rad3d`）、`emptyTrash`；`--verify-file-delivery` 增加 `deleteTrash=1 emptyTrash=1`。页面内“永久删除…/清空回收站…”均弹确认框；仍保留“恢复”。

## 用户第 2 轮追加反馈（2026-12-23）：Shapr3D 交互

> “在三维界面，没有建模之前应该就展示空白的世界坐标，你这啥也没有是不是傻。完成草图后，退出来怎么就啥也没有了？为什么草图还要多加一个继续编辑的中间界面，这不是多此一举吗？你能不能系统性的调查一下 Shapr3D 的交互逻辑之后再完善，我强制要求你搜索所有有关 Shapr3D 的相关资料，了解清楚他的交互逻辑”

- 已完成公开资料调查，来源、归纳的 Shapr3D 交互模型、与 Rad3D 的逐项对照和仍存差距见 [Shapr3D 交互调查与对照](shapr3d-interaction-research.md)。
- 对应改动：
  1. **新工程/新建工程直接进入空白 3D 世界**：不再自动进入 XY 草图；网格 + 红/绿世界轴始终显示；`Viewport` 支持空场景（只有 grid），`worldMesh` 提供空白世界或草图包围盒相机中心。`m45-blank-world.png`。
  2. **完成草图一步回 3D，移除“继续编辑”暂停屏**：`exitSketch` 直接完成；新增“完成草图”按钮；手指或 **Apple Pencil 轻点空白网格**都可完成（Shapr3D 的 finish = tap empty grid；点在几何/尺寸上仍为选择/改尺寸）；完成后草图轮廓/填充留在 3D，不再“啥也没有”。`m45-finished-sketch-world.png`。
  3. **3D 闭合轮廓填充与选区**：闭合 profile 淡蓝填充（可选），点中橙色；无实体时直接选区域 → 拉伸/旋转（`body=0` 创建首实体）；有实体时区域 → 拉伸/成型。`m45-selected-region-world.png`。
  4. **双击面选整实体**（Shapr3D：tap twice with pen），长按保留；取消“双击平面进入草图”，面草图改走“草图 → 在所选面上绘制”。
- 仍与 Shapr3D 有差距（详见调查报告）：未做 Pencil 在空白世界直接起笔自动建草图（需点左侧“草图”；无笔可用数值图形）；无 gizmo/拖动拉伸预览；多轮廓/多选/框选未做；草图编辑走“对象”列表；自适应工具顺序不同。

## 用户第 3 轮追加反馈（2026-12-23）：Z 轴、构造平面、自动拉伸与 Pencil 拖拽

> “1.三维世界应该增加z轴 2.在点击草图按钮后，以原点为基准，根据xyz轴显示三个透明灰白色矩形代表xy/xz/yz平面，pencil点击后进入对应平面绘制草图 3.点击封闭轮廓面后，直接默认激活拉伸，并且允许通过pencil上拉下拉来向对应方向拉伸，参考图片”（附 Shapr3D 选中椭圆 + 拉伸箭头的截图）

- **Z 轴与世界坐标**：空白世界/无实体草图世界/构造平面模式显示 X 红、Y 绿、Z 蓝三轴；默认相机从顶视改为斜 3D 视角（`Camera()`），所以 Z 轴可见；世界坐标原点与网格 shader 的 X/Y 轴颜色改为 Shapr3D 对应（X 红、Y 绿）。增量 `SketchOverlay` 负责蓝色 Z 轴；为了保持有实体视图的 60 FPS，有实体且非平面选择时只保留 shader 的 X/Y 网格轴（此时不叠加 Canvas 轴，设备 `memoryProbe=60.2 FPS`、`frameRate=58.6 FPS`；模拟器本轮波动 57–59）。`m45-blank-world.png` 已更新为斜 3D 视角。
- **草图构造平面**：点击左侧“草图”（不再弹菜单）→ 3D 原点显示三个半透明灰白矩形（XY/XZ/YZ，`SketchOverlay showConstructionPlanes`）；Pencil/手指点平面 → 进入对应平面草图（`onSketchPlane`）；点到一个平面/面 → 在该面起草图（`onSketchFace` → `startFace`）；也可“取消平面”。三个平面在屏幕上重叠，命中用**反投影射线-平面求交取最近交点**（`hitConstructionPlane`），自动探针 `planeHit=true planeKinds=0,1,2`。截图 `build/m47-planes.png`。
- **自动激活拉伸 + Pencil 拖拽**：点闭合轮廓后不再只是“左侧可选拉伸”，而是直接 `beginRegion(.extrude)`（保留该区域为选中橙色高亮）：顶部进入预览/编辑条（默认 6 mm，body=0 时创建首实体），左侧显示“类型：拉伸”下拉可改合并/定深/贯穿/旋转；3D 中显示蓝色箭头与 `6 mm` 标签（`extrudeArrow…`）；**Apple Pencil 在 3D 中拖动**通过 `extrudePan` + `FaceDrag` 按平面法线投影把上下位移换算成 mm，实时更新 `edit.amount` 并预览；确认/取消仍沿用编辑条。截图 `build/m47-extrude-arrow.png`。
- **Pencil 在空白世界起笔**：`plateView` 识别空白世界的 Pencil 按下并 `onBlankPen → newSketch(plane: 0)`；当前是“按下即进入 XY 草图”，首次移动笔画不自动捕获（用户抬起后再画）；无笔可用“草图→平面/面”或“数值图形”。
- 自动验证：`planeHit=true`（三个构造平面各自命中），`region3d=true`；`generalModeling` 仍从空白世界经 `exitSketch → 3D 区域 → beginRegion` 完成拉伸/贯穿；真机 `B4493C66…`、模拟器 `AB70A021…` 套件通过。**Pencil 拖拽箭头、点构造平面、点空白完成草图的真实手感尚未人工复测**。

## 用户追加反馈（本轮）：不要“选面/选边/选点”选项，要智能选择

- 已移除 `selectionTools` 里的“选择类型”分段 Picker；不再要求用户先选面/边/点/实体模式。
- [Viewport.swift](../../apps/ipad/Viewport/Viewport.swift) 新增 `smartPick`：
  - 点选靠近顶点（12 px 内）→ 选顶点；
  - 否则靠近边（10 px 内）→ 选边；
  - 否则选点中的面；
  - **长按 0.45 秒**选中整个实体（显示整实体尺寸/体积）；
  - 选边时默认累计多选；点面会切回单面；显式“多选”按钮保留（用于选择两个面测距）；Pencil 双击/挤压快捷不再切换面/边模式，改为清空选择；
  - 顶部提示改为“点选面/边/点 · 长按选实体”。
- 自动 kernel 探针增加 `smartPick=true smartKinds=面,边,点`（顶视图点位）。
- 该交互仍需真实 Pencil 复测：靠近边/顶点的手感、长按选实体、点面与点多选之间的切换。

## 回归验证

- 模拟器完整套件通过（含 `generalModeling`、`ui-flow`、`frameRate`、`memoryProbe`、Bambu/Gmsh 独立回读）；samples `build/ipad-samples/AB70A021-573E-40EE-BF3B-9B4D949E7790`（Z 轴/构造平面/自动拉伸后）；项目管理页截图 `build/m37-projects.png`。
- 真机完整套件通过；报告 `build/ipad-device/B4493C66-F444-468B-99C9-CCDF2D478D5A/`；`generalModeling autoSaveSeconds=0.041`，`frameRate 181 次/60.2 FPS`，`memoryProbe 182 次/60.3 FPS`。
- 自动探针 `PASS faces=... edgeMulti=true edgeReset=true body=true smartPick=true smartKinds=面,边,点 region3d=true bodyMeasure=尺寸 80.000 × 50.000 × 6.000 mm · 体积 23,483.161 mm³`。
- `--verify-general-modeling` 的贯穿步骤已改为走真实新路径：顶面圆草图 → `exitSketch()` 进入 3D 区域候选 → 取回刚退出草图的圆区域 → `beginRegion(.through)` → `runModel`；模拟器/真机均 `through=1 ... volume=23482.407105255377`。这验证了状态/命令路径；手势点区域仍需人工复测。
- **未做**：真实 Apple Pencil 复测新的智能点选（近边/顶点容差手感、长按选实体、区域点击）、区域选择再成型与项目管理页实际使用；自动化主要验证状态与测量，手势 `smartPick`/`tapRegion` 仍需真机人工确认。

## 请复测的最短步骤

1. **新 3D 交互**：新建工程应看到斜 3D 网格 + X 红/Y 绿/Z 蓝世界轴 → 点“草图”应显示三个半透明灰白 XY/XZ/YZ 矩形 → Pencil 点一个平面进入草图 → 画矩形/数值矩形 → Pencil 点空白或“完成草图” → 3D 中矩形淡蓝填充 → 点矩形内部应**自动激活拉伸**并出现蓝色箭头/`6 mm` → 用 Pencil 上下拖动箭头看数值/预览变化 → 确认。顶面圆：点“草图”→ 点顶面（或先选面）→ 画圆/数值圆 → 完成 → 点圆区域 → 自动拉伸后把“类型”改为“贯穿切除”→ 确认。请记录：Z 轴是否可见、三个平面是否显示/可点、自动拉伸和拖拽是否生效、是否还有中间屏。
2. **A4**：进入三维，“选择类型”切“选边”（多选应自动打开）→ 依次点四条竖边（应累计 4 条）→ 点“圆角” → 输入 3 → 确认。请记录：是否能累计 4 条、是否容易误触、是否还想改成“先点圆角再选边”。
3. **A5**：“选择类型”切“实体” → 点板件 → 顶部测量卡应显示“尺寸 80.000 × 50.000 × 6.000 mm · 体积 …”；请确认是否满足“选择整个实体”的预期（若你要的是实体级样式/拖动而非测量，请说明）。
4. **A8**：“文件 → 项目管理…”检查已保存工程列表、打开/复制/重命名/移入回收站/恢复/新建/导入/另存到「文件」是否满足。

任何失败请按清单回传：步骤、实际现象、期望、截图/文件。
