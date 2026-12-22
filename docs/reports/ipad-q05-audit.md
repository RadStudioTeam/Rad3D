# Q05 首轮静态审计：离线/无上传、无笔、左手、主题与读屏

2026-12-22 · [移动端交付计划](../07-mobile-delivery-plan.md) · [当前状态](../../STATUS.md) · [30 分钟长稳](ipad-soak-30min.md)

## 结论

Q05 覆盖“离线、默认无上传、无笔、左手、明暗主题和读屏”。本轮只做**静态审计与代码清点**，没有做飞行模式运行、抓包、VoiceOver 人工测试或真实用户测试，因此 **Q05 未通过**，且已发现两项明确缺口：

```text
AUDIT q05 staticOnly=1 networkAPIs=0 networkFrameworkRefs=0
AUDIT q05 themeSchemeDeclarations=3 forcedDark=3 lightTheme=0
AUDIT q05 leftHandRefs=5 pencilOnlyRefs=2 accessibilityLabelRefs=7
AUDIT q05 runtimeOfflineTest=0 voiceOverAudit=0 humanNoPen=0 humanLeftHand=0 humanTheme=0
GAP q05 forced dark theme (light theme not supported)
```

### 已核实（静态）

- **离线 / 默认无上传**：在 `apps/ipad` 的 Swift/Objective-C++/头文件与 `build/iphoneos/Rad3D.xcodeproj/project.pbxproj` 中未发现 `URLSession`、`URLRequest`、`NWConnection`、`CFSocket`、`WebSocket` 或 `http://`/`https://`，也未发现 `Network.framework`、`CFNetwork`、`NSAppTransportSecurity`、`NSLocalNetworkUsageDescription`。导入/导出/保存/打开走本地 URL 与 `UIDocumentPicker`/`fileImporter`/`fileExporter`；没有上传或遥测代码路径。
  - 但这只是静态证据：**没有**在飞行模式/断网下运行完整导入导出、没有抓包证明零网络请求，也没有 QA 的离线签收。
- **无笔入口**：界面有数值 `TextField`/滑块/按钮，三维选择另有 `pencilOnly` 开关（2 处引用）；现有自动测试用状态方法而不是真实触控，**没有**人工无笔完成 A/B 的记录。
- **左手布局**：`leftHand` 有 5 处引用，用于左右工具栏/工具区对齐与设置开关；**没有**左手人工操作、握持或误触记录，也没有截图对照。

### 明确缺口

- **明暗主题**：`Rad3DApp.swift` 有 3 处 `.preferredColorScheme(.dark)`，始终强制深色；产品目前**不支持浅色主题**。视口/草图还有硬编码深色背景与颜色，不能只删掉强制 dark 就宣称支持浅色。Q05 的“明暗主题”未达成。
- **读屏**：本轮给自定义画布补了两处可访问入口（`SketchSurface` 标签/提示 + `allowsDirectInteraction`；`PlateView` 标签/提示 + `allowsDirectInteraction`），全项目 `accessibilityLabel` 从 5 增至 7 处（另有视角立方体面标签和坐标轴）；其余控件主要依赖文字标签/系统语义。仍没有 VoiceOver 遍历、焦点顺序、草图/推拉状态播报与对比度审计，**Q05 的“读屏”未达成**；新增两处标签也只在模拟器常规套件中验证不破坏交互，未做真实 VoiceOver 验证。
- **运行时与人工**：`runtimeOfflineTest=0`、`voiceOverAudit=0`、`humanNoPen=0`、`humanLeftHand=0`、`humanTheme=0`。

## 实现

- [audit-ipad-q05.sh](../../scripts/audit-ipad-q05.sh)：只读 grep 清点网络 API、网络框架/ATS 引用、强制主题、左手/仅 Pencil 开关、accessibilityLabel 数量；输出明确的 `staticOnly=1`/`GAP`/`NOTE`，即使网络为 0 也不会输出 Q05 通过。
- 第二轮只在 [SketchModel.swift](../../apps/ipad/Rad3D/SketchModel.swift) 的 `SketchSurface` 与 [Viewport.swift](../../apps/ipad/Viewport/Viewport.swift) 的 `PlateView` 添加画布级无障碍标签/提示与 `allowsDirectInteraction`；不改主题默认值，避免用删掉深色偏好来假装通过浅色验收。
- 模拟器完整套件在加标签后通过（samples `build/ipad-samples/38D5FB02-D587-4058-817D-AA0C36ED9015`）；真机完整套件也通过（`build/ipad-device/2D92C653-08CA-4A84-BA7D-AA25BAE13CEC/`，frameRate 181 次/60.1 FPS、memoryProbe 181 次/60.1 FPS）；审计输出 `build/m25-q05-audit.log`。

## 证据

- 首轮静态审计输出：`build/m24-q05-audit.log`；加标签后的审计：`build/m25-q05-audit.log`；命令 `./scripts/audit-ipad-q05.sh`。
- 代码位置：`apps/ipad/Rad3D/Rad3DApp.swift`（`preferredColorScheme`、`leftHand`、`pencilOnly`、`fileImporter`/`UIDocumentPicker`）、`apps/ipad/Rad3D/WorkspaceControls.swift`（视角立方体无障碍标签）、`apps/ipad/Viewport/Viewport.swift`（坐标轴标签）。

## 下一步

1. 明暗主题：定义可切换/跟随系统的主题 token，替换视口 clear color、网格/草图/标注/工具条的硬编码颜色，增加浅色截图与对比度检查。
2. 读屏：为无文字图标按钮、草图工具、尺寸/约束/推拉预览与错误提示补可访问标签、值与播报；做 VoiceOver 全流程人工测试。
3. 运行时离线：飞行模式/断网下完成打开、编辑、自动保存、恢复、STEP/STL 导出、系统 picker 取消；用抓包/网络日志佐证无上传。
4. 人工无笔、左手布局、明暗主题、读屏四组任务记录；Q06 10 人可用性测试仍独立待做。
