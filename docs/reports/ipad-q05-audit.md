# Q05 首轮静态审计：离线/无上传、无笔、左手、主题与读屏

2026-12-22 · [执行计划](../engineering/plan.md) · [当前状态](../../STATUS.md) · [30 分钟长稳](ipad-soak-30min.md)

## 结论

Q05 覆盖“离线、默认无上传、无笔、左手、明暗主题和读屏”。本轮做了**静态审计、画布无障碍标签与浅色外观**；没有做飞行模式运行、抓包、VoiceOver 人工测试或真实用户测试，因此 **Q05 仍未通过**：浅色外观已可用，读屏/运行时离线/人工项仍缺。

```text
AUDIT q05 staticOnly=1 networkAPIs=0 networkFrameworkRefs=0
AUDIT q05 themeSchemeDeclarations=3 forcedDark=0 lightThemeToggle=1 appThemeRefs=4
AUDIT q05 leftHandRefs=5 pencilOnlyRefs=2 accessibilityLabelRefs=7
AUDIT q05 runtimeOfflineTest=0 voiceOverAudit=0 humanNoPen=0 humanLeftHand=0 humanTheme=0
```

### 已核实（静态）

- **离线 / 默认无上传**：在 `apps/ipad` 的 Swift/Objective-C++/头文件与 `build/iphoneos/Rad3D.xcodeproj/project.pbxproj` 中未发现 `URLSession`、`URLRequest`、`NWConnection`、`CFSocket`、`WebSocket` 或 `http://`/`https://`，也未发现 `Network.framework`、`CFNetwork`、`NSAppTransportSecurity`、`NSLocalNetworkUsageDescription`。导入/导出/保存/打开走本地 URL 与 `UIDocumentPicker`/`fileImporter`/`fileExporter`；没有上传或遥测代码路径。
  - 但这只是静态证据：**没有**在飞行模式/断网下运行完整导入导出、没有抓包证明零网络请求，也没有 QA 的离线签收。
- **无笔入口**：界面有数值 `TextField`/滑块/按钮，三维选择另有 `pencilOnly` 开关（2 处引用）；现有自动测试用状态方法而不是真实触控，**没有**人工无笔完成 A/B 的记录。
- **左手布局**：`leftHand` 有 5 处引用，用于左右工具栏/工具区对齐与设置开关；**没有**左手人工操作、握持或误触记录，也没有截图对照。

### 部分改进与仍缺

- **明暗主题（已加浅色外观开关）**：`Rad3DApp.swift` 增加 `@AppStorage("appTheme")`（默认 `dark`，保持原有深色）与 `preferredScheme`；3 处 `.preferredColorScheme(.dark)` 全部改为 `.preferredColorScheme(preferredScheme)`，设置菜单新增“浅色外观”开关。
  - 模拟器截图验证：浅色时状态栏/导航/文件-输入文字与标题/副标题切为浅色 chrome（`build/m28-theme-light.png`）；深色保持黑底（`build/m28-theme-dark.png`）。草图网格、三维视口、视角立方体与浮动工具条仍为深色建模表面；这是**浅色 chrome + 深色画布**，不是整套浅色配色。
  - 未做对比度/WCAG 检查、未做真实设备手动切换与持久化验收、未检查所有 sheet/弹窗，因此只能记为“浅色外观首轮实现”，不把 Q05 主题项签收。
- **读屏**：本轮给自定义画布补了两处可访问入口（`SketchSurface` 标签/提示 + `allowsDirectInteraction`；`PlateView` 标签/提示 + `allowsDirectInteraction`），全项目 `accessibilityLabel` 从 5 增至 7 处（另有视角立方体面标签和坐标轴）；其余控件主要依赖文字标签/系统语义。仍没有 VoiceOver 遍历、焦点顺序、草图/推拉状态播报与对比度审计，**Q05 的“读屏”未达成**；新增两处标签也只在模拟器常规套件中验证不破坏交互，未做真实 VoiceOver 验证。
- **运行时与人工**：运行时空闲 10 次 socket 采样为 0 行（`idleOnly=1`，非飞行模式/抓包）；`runtimeOfflineTest=0`、`voiceOverAudit=0`、`humanNoPen=0`、`humanLeftHand=0`、`humanTheme=0`。

## 运行时采样与左手布局截图（新增）

- 模拟器正常前台空闲 10 秒，每秒对模拟器应用进程执行一次 `lsof -nP -a -i -p <pid>`：

```text
AUDIT q05 runtime socketsSamples=10 socketRows=0 samplesWithSockets=0 idleOnly=1
AUDIT q05 runtime screenshots leftHand=build/m29-q05-runtime/left-hand.png rightHand=build/m29-q05-runtime/right-hand.png humanLeftHand=0
```

  只覆盖空闲采样，不是飞行模式、不是抓包、没有覆盖导入/导出/系统 picker 的每一刻；不能替代运行时离线验收。
- 左手开关设置为 true 后截图：视角立方体/约束面板在左、绘制工具条在右；恢复 false 后回到默认左右布局（`build/m29-q05-runtime/left-hand.png`、`right-hand.png`）。这是自动截图对照，**没有人工左手操作/握持/误触测试**，`humanLeftHand=0`。

## 实现

- [audit-ipad-q05.sh](../../scripts/audit-ipad-q05.sh)：只读 grep 清点网络 API、网络框架/ATS 引用、强制主题、左手/仅 Pencil 开关、accessibilityLabel 数量；输出明确的 `staticOnly=1`/`GAP`/`NOTE`，即使网络为 0 也不会输出 Q05 通过。
- 第二轮在 [SketchModel.swift](../../apps/ipad/Rad3D/Editor/Tools/Sketch/SketchModel.swift) 的 `SketchSurface` 与 [Viewport.swift](../../apps/ipad/Viewport/Viewport.swift) 的 `PlateView` 添加画布级无障碍标签/提示与 `allowsDirectInteraction`。
- 第三轮在 [Rad3DApp.swift](../../apps/ipad/Rad3D/App/Rad3DApp.swift) 增加 `appTheme`/`preferredScheme`/“浅色外观”开关（默认深色）；保持画布与视口深色。模拟器完整套件在加入开关后通过；`audit-ipad-q05.sh` 增加 `lightThemeToggle`/`appThemeRefs` 输出，`forcedDark` 从 3 变 0。
- 第四轮新增 [audit-ipad-q05-runtime.sh](../../scripts/audit-ipad-q05-runtime.sh)：模拟器空闲 10 次 socket 采样（0 行）、左手/右手布局截图；输出 `build/m29-q05-runtime.log` 与 `build/m29-q05-runtime/`。
- 第五轮（智能选择/项目管理后）补读屏语义：[WorkspaceControls.swift](../../apps/ipad/Rad3D/Editor/WorkspaceControls.swift) 的 `RailButton` 显式 `accessibilityLabel(title)` + 激活态 `isSelected` trait；[Viewport.swift](../../apps/ipad/Viewport/Viewport.swift) 的三维视口提示改为“点按自动选择面/边/顶点，长按选择整个实体，Apple Pencil 按住平面拖动推拉，双击平面进入草图”；工具栏数值/菜单/新建工程等仍依赖文字标签。`audit-ipad-q05.sh` 输出 `accessibilityLabelRefs=8`（另有 view cube 面标签/zoom 标签等）；`build/m40-q05-audit.log`。仍无 VoiceOver 真实遍历、焦点顺序、状态播报/对比度审计，Q05 未通过。
- 第六轮（无笔路径）新增“数值图形”入口：[Rad3DApp.swift](../../apps/ipad/Rad3D/App/Rad3DApp.swift) 草图工具条增加“矩形…”/“圆…”菜单与双字段数值弹窗，按草图原点插入宽×高矩形或直径圆（`numericShape` 纯函数 + `insertNumericShape` 提交）；不依赖 Pencil 即可开始精确建模，再配合手指智能选择、tool-first 圆角与 3D 区域贯穿。`ui-flow` 增加 `numericShapes=ok`（矩形 4 边/圆半径 5/非法尺寸拒绝）；模拟器 `build/ipad-samples/101459DB-037A-428D-8F60-049DA75A78B2`、真机 `build/ipad-device/13402442-B6AB-4032-9508-D664147A4A60/` 套件通过。弹窗/按钮的真实手指操作、无笔全流程仍待人工 Q5-3。
- 第七轮（读屏状态）补 VoiceOver 值/播报：[Viewport.swift](../../apps/ipad/Viewport/Viewport.swift) 在 `updateUIView` 设置三维视口 `accessibilityValue`（当前选择测量或“未选择”）；`PlateView` 点选/长按实体后用 `UIAccessibility.post(.announcement)` 播报测量（仅 VoiceOver 运行时）；[SketchModel.swift](../../apps/ipad/Rad3D/Editor/Tools/Sketch/SketchModel.swift) 给草图画布设置 `accessibilityValue`（名称、轮廓数、编辑中/区域选择）。模拟器 `build/ipad-samples/B9A2A213-2CBE-4606-8B79-4E6CCE7421ED`、真机 `build/ipad-device/AA672738-C67C-4317-89AA-481D395CD1D4/` 通过（自动项；**未做真实 VoiceOver 遍历**，Q05 仍未通过）。
- 模拟器完整套件在加标签后通过（首轮 samples `build/ipad-samples/38D5FB02-D587-4058-817D-AA0C36ED9015`）；真机完整套件也通过（首轮 `build/ipad-device/2D92C653-08CA-4A84-BA7D-AA25BAE13CEC/`）；第五轮后模拟器 `build/ipad-samples/997B730C-B25E-462E-8883-14BE3FF19DAE`、真机 `build/ipad-device/0C06D4D8-BFE3-4423-9268-A2BE4A9B343C/` 均通过；第六轮后模拟器 `101459DB-037A-428D-8F60-049DA75A78B2`、真机 `13402442-B6AB-4032-9508-D664147A4A60/` 通过（ui-flow 含 `numericShapes=ok`）；第七轮后模拟器 `B9A2A213-2CBE-4606-8B79-4E6CCE7421ED`、真机 `AA672738-C67C-4317-89AA-481D395CD1D4/` 通过；审计输出 `build/m40-q05-audit.log`。

## 证据

- 首轮静态审计输出：`build/m24-q05-audit.log`；加标签后：`build/m25-q05-audit.log`；浅色外观后：`build/m28-q05-audit.log`；命令 `./scripts/audit-ipad-q05.sh`。
- 浅色/深色模拟器截图：`build/m28-theme-light.png`、`build/m28-theme-dark.png`；浅色外观后的完整套件 samples：`build/ipad-samples/86C2BEEF-019A-42BB-A968-3F8C587AB9CD`；真机完整套件也通过（`build/ipad-device/ACCBBE45-8E83-40D9-AE61-E0A96761AD7A/`，frameRate 176 次/58.5 FPS、P95 17.0 ms，memoryProbe 181 次/60.1 FPS）。深色保持默认；真机的人工浅色切换未做。
- 运行时空闲 socket 采样/左右手截图：`build/m29-q05-runtime.log`、`build/m29-q05-runtime/`；`AUDIT ... socketsSamples=10 socketRows=0`、`humanLeftHand=0`。
- 代码位置：`apps/ipad/Rad3D/Rad3DApp.swift`（`preferredColorScheme`、`leftHand`、`pencilOnly`、`fileImporter`/`UIDocumentPicker`）、`apps/ipad/Rad3D/WorkspaceControls.swift`（视角立方体无障碍标签）、`apps/ipad/Viewport/Viewport.swift`（坐标轴标签）。

## 下一步

1. 明暗主题：已有 chrome 浅色开关与截图；仍需对比度/WCAG 检查、所有 sheet/弹窗检查、真实设备人工切换与持久化测试；若要完整浅色画布，再 token 化视口/网格/草图/标注颜色。
2. 读屏：为无文字图标按钮、草图工具、尺寸/约束/推拉预览与错误提示补可访问标签、值与播报；做 VoiceOver 全流程人工测试。
3. 运行时离线：飞行模式/断网下完成打开、编辑、自动保存、恢复、STEP/STL 导出、系统 picker 取消；用抓包/网络日志佐证无上传。当前只有空闲 `lsof` 10 次采样 0 行，仍需飞行模式/抓包与全流程。
4. 人工无笔、左手布局、明暗主题、读屏四组任务记录；Q06 10 人可用性测试仍独立待做。
