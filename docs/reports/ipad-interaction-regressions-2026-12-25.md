# iPad 交互回归修复：整实体选中导航、拉伸预览与工具栏标签（2026-12-25）

## 问题与根因

1. **选中整个实体后旋转/平移画布卡顿**
   - 选中实体时 `encode` 每帧把所有面 ID 展开进 `selected` 顶点缓冲；面数多时会重新分配 GPU 缓冲，顶点/边着色器还要对每个顶点线性扫描整张选中表。
   - `Viewport.updateUIView` 与顶部选择卡片每个 SwiftUI 刷新都会对整实体再做一次 O(三角面数) 的尺寸/体积测量。
   - 修复：整实体只传 `(body, 0)` 标记，面着色器按 body 通配（边仍保持原精确命中语义）；`SceneMesh.measurement` 按 mesh 值、选择与精度做有界 memo。回归断言位于 `verifyPicking` 的 `body` 标志中，同时检查整实体标记不再展开，以及重复测量命中缓存。

2. **拉伸拖动闪动、不跟手、不是实时预览**
   - `updateModelPreview` 每次 `edit` 变化都先清空 `preview` 并取消在途 OCCT 预计算。连续拖动时每次结果都来不及发布，画布便在已提交网格与空预览之间来回闪。
   - 修复：恢复单任务合并循环。同一目标的距离/向量变化不清空可见预览、不取消在途任务；任务完成后采样最新 `edit`，同目标结果可连续发布（只有精确等于当前编辑的预览才可确认），跨工具/目标、取消、无效参数仍由 generation、正式 revision、`previewedEdit` 校验清除。`generalModeling` 新增同目标拖动不清预览/不重启任务的断言；既有 50 次快速改参、取消、工具切换与坏预览守卫继续通过。

3. **左右工具栏文字跑到图标下方**
   - `ToolRailItem` 被改成了 44×44 内的 `VStack`（9pt 标题在图标下）。修复为 44pt 图标栏 + 外侧 74pt 文字列：左侧工具栏标签在右、右侧工具栏标签在左；13pt 短标题和 10pt 状态副行复用 `SketchStyle.Chrome` token。
   - 左手布局时整套工具栏交换位置，标签列与 44pt 底板一起镜像，始终留在画布一侧。画布浮动控件、约束面板与顶栏选择卡按 `railPanelWidth + railOuterPadding = 136pt` 避让两侧条形栏。
   - `docs/sketch-style-tokens.md`、`docs/06-interaction-rules.md`、当时的设计待办同步新规格。现行要求见[图标接入](../engineering/style.md#图标接入)。

## 验证

环境：iPad (A16) 模拟器 iOS 27.3；均为自动/合成输入，不是人工持笔。

- `python3 scripts/check-sketch-style.py` → `PASS sketch canvas style`
- `RAD3D_IPAD_CONFIG=Release scripts/build-ipad.sh iphonesimulator` → 成功
- `scripts/test-ipad.sh` → 全通过，含：
  - pick：`body=true`，`bodyMeasure=尺寸 80.000 × 50.000 × 6.000 mm · 体积 23,482.438 mm³`
  - generalModeling：`betaPreview50=1 previewCancel=1 toolSwitchPreview=1 confirmGuard=1 ...`
  - inputLatency：`dragPreviewN=100 dragPreviewP95Ms=15.940 dragP95Ok=1`
  - frameRate：`fps=60.4 p95ms=18.6`
  - ui-flow、documentRouting、独立 Bambu Studio / Gmsh 回读均通过

## 真机自动复验（2026-12-25）

环境：iPad Air 11-inch (M4)，iPadOS 27.3.1；Debug `RAD3D_DEVICE_TEST` 构建，经已配对真机和现有签名自动安装。命令：`RAD3D_REPORT_ATTEMPTS=240 ./scripts/test-ipad-device.sh <DEVICE_UDID> <DEVELOPMENT_TEAM>`。

- 安装后在真机跑通：kernel、pick（`body=true`、`bodyMeasure=尺寸 80.000 × 50.000 × 6.000 mm · 体积 23,482.438 mm³`）、reopen、fileDelivery、generalModeling（`betaPreview50=1 previewCancel=1 toolSwitchPreview=1`）、crashResume、undoDepth、inputLatency（`dragPreviewP95Ms=16.686`）、frameRate（`fps=60.3 p95ms=16.9`）、startupProbe、memoryProbe、stepImport、ui-flow、documentRouting。
- 真机导出的 STL 再次经 Bambu Studio 切片、STEP 经 Gmsh 回读，均通过。
- 套件结束后应用已正常自动重新启动并在真机前台运行。真机运行报告仅保存在本机 `build/ipad-device/`，不入库设备标识。
- 这是合成输入的真机自动验收，不是人工 Apple Pencil 触控/手感验收。

截图（由 Release 模拟器构建，`--show-constraints`）：

- `build/ipad-toolbar-rail/right-dark.png`
- `build/ipad-toolbar-rail/left-dark.png`
- `build/ipad-toolbar-rail/right-light.png`

截图目检：深浅色和左右手布局下，文字都在 44pt 图标栏外侧；图标激活底板、二级三角与按钮底框仍只在 44pt 栏内。

## 未验证

- 未做真人 Apple Pencil 触控延迟/手感、握持遮挡或长时间拖动体验验收。
- 未做真机 Release 包、签名 Archive / TestFlight 流程；本轮真机使用 Debug 自动测试构建。
- 跨端 `.rad3d` 文件格式未改动，Android 侧未重新互读。
