# 草图样式 token

本文说明 iPad 草图画布的设计 token、状态色规则和数据级构造线。**唯一实现来源是 [`apps/ipad/Rad3D/DesignSystem/SketchStyle.swift`](../apps/ipad/Rad3D/DesignSystem/SketchStyle.swift)**；绘制代码不得在调用点另写颜色、线宽、虚线节距或点半径。开发规则见 [`06-interaction-rules.md`](06-interaction-rules.md#草图样式-token)。

本轮约束**草图画布**（包括退出草图后投影在三维视图里的草图轮廓、三维世界里的平面/轴线/拾取序号叠加层）以及**贴在手柄、选边或选中样条旁的画布浮动小图标与数值徽标**（`Overlay3D`、`PickBadge`、`FloatingBadge`、`SplitPreview`）。左侧工具栏底色、菜单面板背景等界面 chrome 不在这个 token 文件里，但其按钮尺寸/状态规则遵循 [基础手势与非模态编辑](06-interaction-rules.md#基础手势与非模态编辑)。根视图解析实际外观后写入 `SketchStyle.appearance`；下列颜色均提供暗色与亮色值。线宽、命中半径和定义状态含义不随外观改变。普通文字对比度目标 4.5:1，关键图形对画布 3:1。

## 1. 分工

| 视觉维度 | 只表达 |
| --- | --- |
| 颜色 | 几何定义状态：欠定义蓝、完全定义绿、选中橙、错误红；辅助/标注使用中性暖白与紫色 |
| 线型 | 图元角色：普通几何实线，构造几何同色虚线 |
| 粗细 | 图层级：普通几何 2.0pt，预览/辅助/标注 1.0–1.5pt，网格 0.6pt |
| 点 | 可操作的顶点/圆心/节点；辅助手柄与吸附反馈不得使用定义状态色 |

同一个含义全画布只用同一 token。反例：上一版用绿色表示“落在坐标轴上”，与完全定义的绿冲突；用紫色同时表示构造预览、多边形辅助圆、样条手柄、控制多边形和边中点。这些都已在 [SketchStyle.swift](../apps/ipad/Rad3D/DesignSystem/SketchStyle.swift) 收口。

## 2. 定义状态色

[`Draft.definitionState`](../apps/ipad/Rad3D/Editor/Tools/Sketch/SketchModel.swift) 和 [`SketchSnapshot.definitionState`](../apps/ipad/Rad3D/Editor/Tools/Sketch/SketchModel.swift) 使用核心 `constraints::analyze()` 的读数。`rad3d_sketches_json` 在每份草图快照中附带派生的只读字段 `remainingDof`、`overConstrained` 和 `analysisFailed`；它们**不写进 `.rad3d`**，核心每次重新计算。`analysisFailed == true` 表示约束分析未能给出有效秩/残差结论，必须显式报错，不得退化成欠定义蓝。

| 状态 | 判定（自上而下） | 暗色 | 亮色 |
| --- | --- | --- | --- |
| `error` | `analysisFailed == true` 或 `overConstrained == true`（分析失败、冗余或未满足约束） | `systemRed` | `#C41E1E` |
| `fullyDefined` | `remainingDof == 2` 且没有错误（非 `nil`） | `#40D685` | `#0C7A3E` |
| `underDefined` | 其它情况（含 `remainingDof` 为 `1` 或 `nil` 的旧快照） | `#57C2FF` | `#0A6A9E` |

**完全定义的当前口径**：核心现有全部约束都是平移不变的，非空草图不可约地保留 2 个整体平移自由度（没有固定原点/锁定约束）。因此“形状完全定义、可整体平移”用 `remainingDof == 2` 判定为绿。这不是 Shapr3D 的零自由度含义；以后加入固定原点、锁定或锚定约束后，应把阈值收紧回 `remainingDof == 0`。该口径在规则文档里同步登记，不能由绘制代码各自判断。

**椭圆的求解变量**：椭圆在 `constraints::analyze` 中占 5 个变量（中心 `u,v` 2 个 + 半轴 `x,y` 与弧度转角 `angle` 3 个），椭圆 `vertex 0` 仍指中心。纯位置类约束（如中心 `Coincident`）只固定中心，不约束半轴与转角：裸椭圆 `remainingDof == 5`，仅把中心 `Coincident` 到其它几何时仍至少保留 3 个形状自由度（通常 `remainingDof == 3` 或更多），因此不会被误判为完全定义绿。椭圆半轴修改不走 `editDimension`（返回明确的椭圆提示），仍由椭圆轴手柄/参数入口修改。

状态色的优先级：**选中橙 > 错误红 > 完全定义绿 > 欠定义蓝**。几何线、圆/椭圆点、顶点、样条节点使用状态色；选中的点、边和轮廓仍使用 `Geometry.selected = systemOrange`。辅助手柄用 `Line.helper`，吸附反馈用 `Snap.color`。因此不能再用轴上线、吸附或中点去借用状态色。

## 3. Token 表

### 3.1 画布与参考

| Token | 暗色 | 亮色 | 用途 |
| --- | --- | --- | --- |
| `Surface.canvas` | `white 7.5%`（约 `#131313`） | `#F4F2EC` | 画布与标注遮罩底色 |
| `Surface.grid` | `white 7.5%` | `black 10%` | 单级网格 |
| `Surface.gridWidth` | `0.6pt` | `0.6pt` | 网格 |
| `Surface.reference` | `white 78%`，alpha 0.30 | `black 18%`，alpha 0.38 | 实体投影参考轮廓 |
| `Surface.referenceWidth` | `0.8pt` | `0.8pt` | 实体参考轮廓 |

网格间距仍按既有 `Draft.gridInterval` 的 1-2-5 序列与 8pt 最小值计算，不在 token 文件里重复。

### 3.2 几何与填充

| Token | 值 |
| --- | --- |
| `Geometry.width` | `2.0pt`，圆头、圆角 |
| `Geometry.underDefined` | 暗 `#57C2FF` / 亮 `#0A6A9E` |
| `Geometry.fullyDefined` | 暗 `#40D685` / 亮 `#0C7A3E` |
| `Geometry.selected` | 暗 `systemOrange` / 亮 `#A34700` |
| `Geometry.error` | 暗 `systemRed` / 亮 `#C41E1E` |
| `Geometry.fill` / `fillAlpha` | `#2EB3AD` / 0.10 |
| `Geometry.selectedFillAlpha` | 0.26 |
| `Geometry.constructionAlpha` | 0.64（构造线用状态色降透明度） |

普通几何与尺寸的比例取国标机械图样的 **粗:细 = 2:1**：轮廓 2.0pt，尺寸/辅助细线 1.0pt。几何线宽不因状态变化；选中不改宽，避免抗锯齿叠线导致同一线看起来更重。

### 3.3 辅助线

| Token | 值 | 用途 |
| --- | --- | --- |
| `Line.previewWidth` | `1.5pt` | 实时笔划/圆弧预览（几何状态色）；构造、投影、识别辅助预览（辅助紫）；不再比最终轮廓粗 |
| `Line.guideWidth` | `1.0pt` | 辅助圆、样条控制臂、控制多边形、角度弧 |
| `Line.axisWidth` / `axisAlpha` | `1.0pt` / 0.42 | 草图 X/Y 轴 |
| `Line.axisX` / `axisY` | `#FF6B5E` / `#42D185` | 沿用 X 红、Y 绿的三维坐标惯例，但压暗 |
| `Line.helper` / `helperAlpha` | `#B096FF` / 0.86 | 唯一辅助紫；多边形辅助圆、样条手柄、中点、圆弧辅助 |
| `Line.handleGuideAlpha` | 0.85 | 选中椭圆的轴虚线 |
| `Line.angleArcWidth` | `1.5pt` | 识别圆弧的角度弧 |
| `Line.dashHelper` | `[5, 4]` | 辅助线/手柄虚线 |
| `Line.dashConstruction` | `[6, 4]` | 构造线虚线（同几何色） |
| `Line.dashTransform` | `[9, 5]` | 变换手柄镜像轴 |

GB/T 4457.4 的“细虚线”在机械图样中是**不可见轮廓**，不能拿来当构造线语义；这里按 Shapr3D 的 Make construction 采用“同几何色、虚线、不产面”的约定。国标的细点画线（轴线/对称中心线）留给以后独立的中轴线类型，不与构造线混用。

### 3.4 点、吸附

| Token | 值 | 用途 |
| --- | --- | --- |
| `Point.vertexRadius` | `3.2pt` | 未选中的顶点/节点（原 4.5） |
| `Point.selectedVertexRadius` | `5.0pt` | 选中的点（原 6.5） |
| `Point.vertexRingWidth` | `1.0pt` | 点的白色描边 |
| `Point.centerRadius` | `2.4pt` | 圆心、圆弧圆心 |
| `Point.ellipsePointRadius` | `4.0pt` | 椭圆中心和象限点 |
| `Point.midpointRadius` | `2.2pt` | 边中点（辅助紫） |
| `Point.previewEndpointRadius` | `4.0pt` | 实时直线端点（选中橙） |
| `Point.handleRadius` | `3.8pt` | 样条/圆弧辅助点 |
| `Point.helper` | `= Line.helper`（`#B096FF`） | 测读检查器中的中点、圆心等辅助点；不得借用状态蓝/绿/橙 |
| `Point.activeRadius` / `activeRingWidth` | `8.0pt` / `1.5pt` | 开放轮廓当前端点的环 |
| `Point.rotationKnobRadius` | `10.0pt` | 椭圆/多边形旋转手柄 |
| `Snap.color` | `#33E0BF` | 吸附环、光晕、中心点（独立于状态绿） |
| `Snap.haloAlpha` / `haloRadius` / `ringRadius` / `ringWidth` / `dotRadius` | 0.22 / 19 / 11 / 2.5 / 4 | 吸附反馈的半径与粗细 |

### 3.5 尺寸标注

长方形、椭圆、多边形和变换工具的画布数值共用 `Dimension` 的字体、暖白前景、背景和圆角。触控命中区可大于文字背景。角度保留度数符号，画布毫米后缀统一通过 `SketchStyle.canvasSuffix` 控制。浮动计算器保留输入单位。隐藏的自由测量不得响应点按。

手柄外圈使用 `Point.ring`，旋转图标笔画使用 `Point.knobInk`。变换柄内外半径分别使用 `Point.transformRadius`（7 pt）和 `Point.transformRingRadius`（9 pt）。所有二维草图入口均须通过 `python3 scripts/check-sketch-style.py` 的源码检查和设备自检。

尺寸沿用 GB/T 4458.4-2003 的**结构**，颜色不照搬黑白印刷图：尺寸细线与尺寸界线用中性暖白 `#EBE6D9`，不与状态橙争抢。术语对应：尺寸线 dimension line、尺寸界线 extension line、箭头 arrowhead、尺寸数字 dimension text。

| Token | 值 | 规则 |
| --- | --- | --- |
| `Dimension.color` / `lineWidth` | 暗 `#EBE6D9` / 亮 `#2A2824`，`1.0pt` | 尺寸线与尺寸界线同为细实线，2:1 对轮廓 |
| `Dimension.offset` | `36pt` | 为可点按尺寸留出操作空间，不随缩放漂移 |
| `Dimension.extensionGap` / `extensionOvershoot` | 2pt / 5pt | 界线离轮廓留 2pt，超出尺寸线 5pt |
| `Dimension.arrowLength` / `arrowHalfWidth` | 7pt / 3.5pt | 实心箭头，长:半宽 = 2:1 |
| `Dimension.fontSize` | 基准 17pt | 按动态字体和窗口短边调整，数值 16–26pt，半粗等宽数字 |
| `Dimension.cornerRadius` / `padding` | 8pt / 10×5pt | 文字按实测宽度留白 |
| `Dimension.Metrics` / `Grid` | 单行至少 48pt，双行至少 60pt，间距 10pt | 预留工具栏宽度，按最长数值和标题排布，放不下时分行 |
| `Dimension.backdrop` | 当前外观 `canvas 94%` | 仅用于让数字和网格/图线断开，视觉上融入画布 |

**单位统一**：画布上的线性与半径标注按 GB/T 4458.4 省略 `mm`（`R` 前缀保留，角度显示 `°`）；左侧检查器、浮动计算器仍保留单位输入提示。实时预览的长度数字同样不再带 `mm`，多边形/手柄拖动的数值读盘也走同一规则。

**显示统一**（`Draft.showAllMeasurements` 默认 `false`）：带驱动约束的尺寸始终随 `showDimensions` 显示；未加约束的自由测读（每条直边/圆的数字）只在**选中该图元**、或用户打开“显示全部测量”时出现。选中图元的检查层（白色 1pt 引线、字段标签）仍负责显示长度、弧长、半径、圆心角、方向角。

选中、常显和拖动预览统一由 `DimensionDrawing` 按当前标注框绘制。直线尺寸两端的箭头随尺寸线移动，界线保留图元端点，短尺寸将箭头外置。半径箭头落在圆或圆弧上，圆心角的标注弧随拖动改变半径。画布常显尺寸的点击区域与绘制矩形相同。

**旋转画布下的水平文字与命中一致性**：画布旋转只作用于几何层（围绕 `pivot` 旋转的 CTM）。约束符号徽标、驱动尺寸数字、选中/常显自由测量、实时直线长度预览和手柄数值徽标统一在 `ctx.restoreGState()` 之后的未旋转视图坐标系中绘制（`drawBadge` / `drawMeasureBadge`），文字与圆角底框不随画布倾斜；自检 `SketchSurface.verifyLabels()` 在多个非零 `draft.rotation` 下断言 `maxBadgeTilt == 0`（文字水平）、驱动尺寸 `anchor` 与旋转后几何中点误差 `< 1e-6`、`mark(at:)` 命中绘制框中心且并集外点不命中，并断言自由测读在未选中且 `showAllMeasurements == false` 时 `marks` 为空且 `mark(at:)` 不命中；选中单个图元时不向 `marks` 重复添加标签、由 `SketchInspector` 在画布内给出检查层标签位置；开启“显示全部测量”后未选中图元写入 `marks` 且 `mark(at:)` 命中框中心；取消选中并关闭常显后恢复隐藏。`Draft.verify`/`ui-flow` 另通过 `SketchSurface.verifySplineModeConversion()` 验证拟合/控制样条互换保持曲线与端点，且激活样条工具、转换选中样条模式不清空 `picks`。尺寸界线、尺寸线、箭头与半径引线仍在视图坐标系中连到旋转后的图元端点或圆心，使标注结构贴合旋转后的几何。`marks` 保存视图空间锚点与 `drawBadge` 返回的实际绘制矩形，命中测试（`mark(at:)`、`clearsSelection(at:)`、`dimensionPick(at:)`）与像素绘制矩形完全一致。

**标注偏移与拖动的视图状态语义**：`Draft.labelOffsets` 存物理偏移向量，`Draft.labelVector` 与 `Draft.labelPoint` 互逆，把视图空间位移换算成 mm、再按当前旋转还原到视图目标点。`labelOffsets` 只写入 `Draft` 视图状态（同步 `lastStableDraft`），不进几何命令、不触发 `onStroke`、不写文档撤销栈。拖动预览只更新 `labelDrag` 内存中心点，松手位移超过 5pt 才一次性写入偏移；小于 5pt 的点按回调 `onDimensionTap` 打开尺寸编辑且不改动草稿。空画布点按（手指或 Pencil）清除 `picks` 与区域选中，不重置 `firstTap` / `constructionBase` 等未提交绘图输入，不退出草图，不写历史；选择 Pencil 的 3D 预览态拾取不受 `previewBuffers` 抑制（`PlateView.handlePencilTap`），选择清除回调不再顺带取消 `edit` 命令；叠加层尺寸标签 `LabelInput` 只接收 Apple Pencil 触摸（手指忽略）。

### 3.6 约束徽标

| Token | 值 |
| --- | --- |
| `Badge.background` | `white 16%`，alpha 0.96（中性，不再有青色块） |
| `Badge.foreground` | `#EBE6D9` |
| `Badge.fontSize` | 11pt，等宽数字、半粗 |
| `Badge.cornerRadius` / `padding` | 4pt / 5×2pt |
| `Badge.offset` | 13pt（约束边法向偏移） |

约束符号仍是已有 `SketchConstraintKind.symbol` 的文本；替换成矢量图标是后续工作，但颜色和尺寸已统一到 token。约束符号徽标在画布旋转时同样以水平文字绘制（先算 base 法向偏移锚点，再映射到视图坐标），不随几何 CTM 倾斜。

### 3.7 三维叠加、拾取序号与画布浮动控件

三维世界叠加层（`SketchOverlay`）和画布浮动确认/参数小图标使用下列 token，不在调用点写 `Color.blue`、`UIColor.white`、`lineWidth: 1.5` 等字面量：

| Token 组 | Token 与值 | 用途 |
| --- | --- | --- |
| `Overlay3D` | `planeActiveFill`（`systemBlue` 0.38）、`planeIdleFill`（white 7.5%）、`planeActiveStroke` / `planeActiveText`（`cyan`）、`planeIdleStroke`（white 0.50）、`planeIdleText`（white 0.85） | 三维草图平面拾取的激活/常态填充、描边、文字 |
| `Overlay3D` | `planeActiveWidth` 2.8 / `planeIdleWidth` 1.3；`planeActiveFontSize` 15 / `planeIdleFontSize` 12 | 平面框线宽与字号（仅平面拾取态，不是普通几何轮廓） |
| `Overlay3D` | `axisX` / `axisY` / `axisZ`、`axisAlpha` 0.95、`axisWidth` 2.0 | 三维原点轴向指示线 |
| `PickBadge` | `first`（蓝）/ `second`（橙）、`ring`（white）、`ringWidth` 2.0、`radius` 14、`fontSize` 15、`text`（white） | 放样/扫掠成对拾取的 1/2 顺序圆徽（顺序色，不表示定义状态） |
| `PickBadge` | `extrudeArrow`（蓝）、`extrudeArrowHalo`（white）、`extrudeArrowHaloAlpha` 0.88、`extrudeArrowOuterWidth` 8、`extrudeArrowWidth` 5 | 推拉/拉伸方向箭头与描边光晕 |
| `FloatingBadge` | `iconSize` 36、`iconFontSize` 15、`iconBackground`（暗 `#21252B` 0.94 / 亮 `#F9F8F5` 0.96）、`iconForeground`（暗 white 95% / 亮 `#242424`） | 画布浮动小图标常态（圆形胶囊，配轻投影） |
| `FloatingBadge` | `activeBackground`（`systemBlue`）、`activeForeground`（white）、`disabledBackground`（暗 white 0.34 / 亮 white 0.68） | 激活态与禁用态（禁用仍由 `.disabled` 阻止点击） |
| `FloatingBadge` | `stroke`（暗 white / 亮 `#1F1F1F`）/ `strokeAlpha` 0.22 / `strokeWidth` 1.0、`cornerRadius` 10 | 小图标外圈描边 |
| `FloatingBadge` | `capsuleStrokeAlpha` 0.16、`capsuleStrokeWidth` 0.6 | 成对拾取胶囊外描边 |
| `FloatingBadge` | `labelBackground`（暗 `#1B1F25` 0.95 / 亮 `#FDFDFC` 0.97）、`labelForeground`（暗 white / 亮 `#171717`）、`labelTitleForeground`、`labelUnitForeground` | 三维手柄数值胶囊底色与分层字色（标题、等宽数字、单位） |
| `FloatingBadge` | `labelFontSize` 15、`labelTitleFontSize` 12、`labelUnitFontSize` 11.5、`labelHeight` 36、`labelMinWidth` 68、`labelMaxWidth` 156、`labelHorizontalPadding` 12、`labelContentSpacing` 6、`labelUnitSpacing` 1.5、`accentDotSize` 6、`idleDotAlpha` 0.78 | 三维手柄数值胶囊排版、圆点与内边距（`FloatingDimensionPill` 与 UIKit `dimension` 共用） |
| `FloatingBadge` | `stretchBorder`（蓝）/ `cutBorder`（橙）/ `idleBorder`（中性描边）/ `errorBorder`（红）、`borderWidth` 1.25、`shadowColor` / `shadowOpacity`（暗 0.32 / 亮 0.14）/ `shadowRadius` 8 / `shadowY` 3 | 拉伸/圆角、切除/倒角、0mm 待拖态与错误态语义描边及柔和投影 |
| `SplitPreview` | `plane`（蓝）/ `error`（红）、`fillAlpha` 0.15、`width` 1.5 | 分割实体平面预览（超出实体半宽或失败时转红） |

**浮动控件规则**：确认、取消、成型类型、圆角/倒角模式、样条拟合/控制转换、变换/直接编辑数值参数全部使用贴在当前手柄、选边中点、选中样条或实体手柄旁的 `FloatingBadge` 小图标 + 就近 `Menu`，或打开就近的 `DimensionPad`。禁止把确认框放回屏幕角落、侧栏、底栏或独立面板；位置每次根据当前相机投影、`edit`/`draft` 与 `canvasSize` 计算，避开左右工具栏及其外侧文字标签（每侧 `128pt` 栏 + `8pt` 边距，共 `136pt`）与顶部/底部边缘。二维草图画布数值文字继续经 `SketchStyle.canvasSuffix` 省略 `mm`（保留 `R` 与 `°`）；三维手柄数值胶囊（拉伸、推拉、圆角、倒角、分割、移动等）统一复用 `FloatingDimensionPill` / `SketchStyle.FloatingBadge.formatDimension` 显示带紧凑单位（如 `0mm`、`3mm`、`2.5mm`），未拖动前也在蓝色箭头旁直接显示 `0mm`（点按可就近打开 `DimensionPad`）。`DimensionPad` 内部保留 `unit: "mm"`。

### 3.8 计算器、基准面翻入与 Chrome 辅助 token

#### DimensionPad（`SketchStyle.Pad`）

`DimensionPad` 及其纯状态机分别在 `DesignSystem/DimensionPad.swift` 和 `DesignSystem/SketchFloatingLayout.swift`（`SketchPadModel` / `SketchPadRule`），支持标准四则优先级（先乘除后加减、同级左结合）、一次 `✓`（`OK`）求值并提交、除零/溢出中文错误恢复、正负号与目标切换缓冲重置。计算器视图固定总高 `296pt`，错误提示行预留固定 `20pt` 高度，避免错误出现/消失造成手柄旁浮窗跳动；无效输入通过 `.disabled` 和 `okBackground` 降不透明度共同禁止确认。

| Token | 值 | 用途 |
| --- | --- | --- |
| `Pad.background` | 暗 `white 14%` / 亮 `#F7F5F0` | 计算器底框，跟随当前外观 |
| `Pad.keyBackground` / `keyForeground` | 暗 `white 9%` / `white`；亮 `black 8%` / `#1C1C1C` | 普通数字与运算按键底色与字色 |
| `Pad.okBackground` / `okForeground` | `= FloatingBadge.activeBackground` / `activeForeground` | 确认键 `✓` 激活底色与字色；不可提交时乘 `Pad.disabledOpacity` |
| `Pad.entryBackground` / `readoutForeground` / `titleForeground` | `white 16%` / `Badge.foreground` / `Badge.foreground` | 顶部只读读盘中性高亮与暖白文字（不再误用状态蓝） |
| `Pad.borderColor` / `strokeWidth` | `white 22%` / `1pt` | 计算器外框描边 |
| `Pad.error` | `= Geometry.error`（`systemRed`） | 本地算式或外部预览错误提示色（读屏 `accessibilityLabel("数值输入提示")`） |
| `Pad.width` / `height` / `positionEnvelope` | `296` / `296` / `296×240` | 实际固定宽高；`positionEnvelope` 仅供旧静态 `position` 定位兼容包络 |
| `Pad.keyHeight` / `headerHeight` / `errorHeight` | `44` / `44` / `20` | 按键最小触控行高（≥44pt）、头行高与固定错误槽高 |
| `Pad.spacing` / `contentSpacing` / `horizontalPadding` / `verticalPadding` | `5` / `6` / `10` / `10` | 按键网格与整体留白间距 |
| `Pad.cornerRadius` / `keyCornerRadius` / `disabledOpacity` / `fontSize` | `16` / `8` / `0.45` / `21` | 外框/按键圆角、无效确认键不透明度与按键字号 |

#### 基准面翻入叠加（`SketchStyle.Overlay3D` plane-turn 字段）

进入基准面草图的一次性翻入/展开动画是平面进入反馈，不是二维欠定义几何色；颜色与线宽仍收口到 token：

| Token | 值 | 用途 |
| --- | --- | --- |
| `Overlay3D.planeTurnFill` | `UIColor.systemBlue`（视图按进度 `opacity(fill)`） | 基准面翻入四边形填充 |
| `Overlay3D.planeTurnGridColor` | `UIColor.white`（视图按进度 `opacity(grid)`） | 翻入参考网格线 |
| `Overlay3D.planeTurnStrokeColor` | `UIColor.cyan`（视图按进度降 alpha） | 翻入边框强调色 |
| `Overlay3D.planeTurnGridWidth` | `0.75pt` | 翻入参考网格线宽 |
| `Overlay3D.planeTurnRevealWidth` | `1.6pt` | 展开阶段边框峰值线宽与 alpha 归一基准 |
| `Overlay3D.planeTurnFlipStartWidth` / `planeTurnFlipWidthDrop` | `2.8pt` / `1.2pt` | 翻入阶段边框起始线宽与线性收减量 |

#### 左侧一级工具 Chrome（`SketchStyle.Chrome`）

左侧工具栏底色与菜单 chrome 背景不表示几何定义状态；一级工具项前景、激活底、二级三角与禁用透明度使用中性 `Chrome` token，不借用几何状态蓝/绿/橙/红。

| Token | 值 | 用途 |
| --- | --- | --- |
| `Chrome.railBackground` / `railStroke` | 暗 `white 17%` / `white 13%`；亮 `#E8E6E1` / `black 14%` | 左右工具栏底与描边 |
| `Chrome.railActiveForeground` / `railIdleForeground` | 暗黑/白；亮白/ `#1C1C1C` | 激活/常态一级工具图标前景；外侧标签使用常态前景 |
| `Chrome.railActiveBackground` / `railIdleBackground` | 暗白 / 透明；亮 `#1F1F1F` / 透明 | 激活/常态工具底框 |
| `Chrome.railTriangleActive` / `railTriangleIdle` | `black 60%` / `white 85%` | 有二级菜单时右下角实心三角（激活黑、常态白） |
| `Chrome.railDetailForeground` | 暗 `white 72%` / 亮 `#404040` | 工具名旁的状态副行文字 |
| `Chrome.disabledOpacity` | `0.45` | 工具未满足条件时的禁用不透明度（配合 `.disabled`） |
| `Chrome.iconFontSize` / `iconSize` / `iconBox` | `18pt` / `20pt` / `36pt` | 系统图标字号、A2 图标尺寸与激活底板尺寸 |
| `Chrome.titleFontSize` / `detailFontSize` | `13pt` / `10pt` | 工具栏外侧 ≤2 字标题与状态副行字号 |
| `Chrome.railWidth` / `railSpacing` / `railLabelWidth` / `railItemWidth` | `44pt` / `7pt` / `74pt` / `125pt` | 图标栏宽度、图标与文字间距、标签列宽及整行宽度 |
| `Chrome.railPanelWidth` / `railOuterPadding` | `128pt` / `8pt` | 左右工具栏布局宽度（含内边距）与画布边距；浮窗避让整条 `136pt` |
| `Chrome.topBarHeight` / `topBarClearance` | `40pt` / `56pt` | 沉浸式画布顶部悬浮导航胶囊高度与左右工具栏顶部避让距离 |
| `Chrome.itemWidth` / `itemHeight` / `cornerRadius` / `triangleSize` | `44pt` / `44pt` / `8pt` / `8pt` | 一级工具图标占位与三角尺寸 |
| `Chrome.shadowColor` / `shadowOpacity` | `UIColor.black` / `0.12` | 手柄旁模式小图标投影 |

**一级工具标签与无障碍规则**：`ToolRailItem` 是“44pt 图标栏 + 外侧文字列”的横排结构（左侧工具栏文字在图标栏右边，右侧工具栏文字在图标栏左边，均不塞进 44pt 底框）：图标栏保持 44×44pt 占位（36pt 激活底板、有二级选项时右下角三角），最多两个汉字的 13pt 短标题放在 44pt 工具栏外侧的 74pt 列里（可带 10pt 状态副行），不得塞回按钮下或挤压成竖排。完整业务名称放在 `.accessibilityLabel` 或 `.accessibilityHint`；读屏值用 `.accessibilityValue` 播报“有二级选项 / 已选中”，不重复追加按钮 trait。一级工具短标题超过两字时必须由调用方改为两字短词（长业务说明保留在 hint），不靠缩小字号硬塞。浮窗定位统一调用纯几何 `SketchFloatingLayout.padCenter` / `controlCenter`：候选夹取在 `SketchLayoutInsets` 安全区内，按障碍矩形交叠面积（权重 `1e6`）+ anchor `56×56pt` 保护区交叠面积（权重 `1e7`）+ 到 anchor 距离打分，并接收调用方传入的实际左右手工具栏障碍 rect，不写死左右手方向。

## 4. 数据级构造线

构造线不是纯视觉虚线，而是 `SketchProfile.construction: Bool?`（Swift）／`Profile::construction: bool`（C++）的数据字段。

| 层 | 行为 |
| --- | --- |
| 持久化 | C ABI 草图形状 JSON 读写 `construction`；`.rad3d` 使用 **schema v21**，`requiredFeatures` 首位为 `sketch-construction-v1`。缺省/旧文件按 false 读，旧 v20 仍可打开。 |
| 区域语义 | `regions::analyze` 跳过构造轮廓：不成面、不作孔/岛、不进入 containment 父级；`parents[i] == -3` 保留在原索引上，约束与引用不重排。`cell()` 对构造轮廓返回空。 |
| 成型 | `rad3d_sketch_form_region` 对构造轮廓拒绝；同草图里的普通轮廓照常成型，体积不受构造线影响。 |
| 约束与吸附 | 构造线仍可被选中作为尺寸/约束对象，仍参与吸附与顶点共享；它们和普通几何一起计入求解器变量，因此会反映在 `remainingDof` 中。 |
| 编辑 | 左侧“构造线 / 普通线”按钮按选中边或圆的所在轮廓整体切换；`SketchCommand` 用 `reshape` 提交，一次切换是一步撤销。多选时若并非全为构造线，则全部设为构造线；全部为构造线时全部恢复普通。 |
| 绘制 | 同状态色、`Geometry.constructionAlpha`、线宽 `Geometry.width`、`Line.dashConstruction`；不画闭合填充。退出草图后的三维草图叠加层也跳过填充，仍用虚线绘制。 |

**范围边界**：`Profile` 是当前数据与区域的最小单元，所以构造标志是“整轮廓”级，不是“单条边”级。选择闭合矩形的一条边会把整个轮廓切换为构造线；这与当前一个轮廓一个 region 的模型一致。若以后需要 Shapr3D 式逐边构造（一条矩形边变构造后打断区域），必须先把轮廓拆成边级区域数据，并重做 region 索引语义；本轮不伪装支持。

**多边形辅助圆（`guideIsIncircle`）与 schema v22**：`guideIsIncircle` 为 `std::optional<bool>`（`true` 内切圆显示、`false` 外接圆显示、缺省不写出），只要 `.has_value()`（含显式 `false`）保存 `.rad3d` 即升为 **schema v22**，`requiredFeatures` 首位为 `"sketch-guide-v1"`，其后仍按固定前缀顺序排列 `sketch-construction-v1` → `sketch-ellipse-v1` → `sketch-point-v1` → `sketch-relations-v1` → `sketch-spline-v1` → `sketch-spline-modes-v1` → `control-bspline-v1` → 其余实体/特征旗标。不含 `guideIsIncircle` 的工程按原有最高特性写 v21 或更低版本，旧客户端仍可打开。`files::open` 同时执行字段级版本门禁：`guideIsIncircle` 要求 `schema >= 22`，`spline` 要求 `schema >= 15`，`splineKind`（`fit`/`control`）与 `splineHandles` 要求 `schema >= 16`，`control4` 要求 `schema >= 17`；降级伪装版本号的文件会被明确拒绝而不是静默丢字段。

## 5. 变更摘要（与上一版对比）

- 普通轮廓 2.1pt → 2.0pt；`#57C2FF` 保留为欠定义色。
- 绿色不再表示“落在坐标轴上”；轴上边回到普通几何色（若要提示，应靠 H/V 约束徽标）。
- 新增绿 `#40D685`（完全定义）与红 `systemRed`（错误），由核心派生 DOF 驱动。
- 紫色统一为辅助色；多边形辅助圆、样条控制臂、中点由 1.25–1.3pt 收到 1.0pt；虚线段统一为 `[5,4]`。
- 实时笔划/圆弧预览 2.4–2.6pt → 1.5pt（几何状态色）；构造/投影/识别辅助预览仍为辅助紫，虚线由 `[5,3]` 统一为 `[5,4]`，线宽 1.8 → 1.5pt。
- 点缩小：顶点 4.5 → 3.2pt，选中 6.5 → 5.0pt；中点 2.5 → 2.2pt，圆心 3.0 → 2.4pt；白环 1.2 → 1.0pt。
- 坐标轴 75% → 42% 不透明度，线宽 1.2 → 1.0pt；网格 `separator` → white 7.5% 0.6pt。
- 尺寸由琥珀色深胶囊改为中性暖白 + 画布色遮罩；界线起点从轮廓外 5pt 收到 2pt，超出尺寸线 5pt；箭头、数字、线宽都走 token。
- 自由测量默认只在选中时出现，新增“显示全部测量”开关；画布上的 `mm` 后缀统一去掉，单位留在检查器/计算器。
- 新增持久构造线：数据字段、C ABI、`.rad3d` v21、区域排除、成型拒绝、工具栏切换、一步撤销。

## 6. 验证与未覆盖

- `python3 scripts/check-sketch-style.py`：扫描 `Sketch*.swift`（含设计系统中的 `SketchFloatingLayout.swift` 与 `DimensionPad.swift`、不含 `SketchStyle.swift`）以及 `WorkspaceControls.swift` 的检查器/三维叠加/基准面翻入/拉伸徽标与手柄参数控件/工具栏条目区间与 `Rad3DApp.swift` 的测量叠层、手柄数值、成对拾取与画布浮动控件区间（`RailLabel` 至 `ViewCube` 的左侧菜单 chrome 背景区间不扫），并扫描 `Viewport/Viewport.swift` 的 UIKit 拉伸/切除引导箭头与 `FloatingBadge` 徽标区间（复用同一 label 底框/描边/字号与画布去 `mm` 口径）。检查颜色字面量（含 `Color.black`/`Color.white` 与 `.foregroundStyle(.white)` 等颜色位置的裸 `.black`/`.white`，不匹配字体 `.weight(.black)`）、非 `SketchStyle` 线宽表达式、虚线字面量与画布 `" mm"` 后缀；注释剥离只在字符串外识别 `//`，起止标记缺失时报告明确错误而非抛异常崩溃。`scripts/test-ipad.sh` 与 `scripts/test-ipad-device.sh` 均先跑此检查（真机脚本先校验命令行参数再跑检查）。
- `geometry.sketch_style`（`rad3d_verify sketch_style`）：构造轮廓被区域分析/成型排除、索引保留；完全尺寸矩形 `remainingDof == 2`；C ABI JSON 保留 `construction` 并输出派生字段；`.rad3d` schema v21 保存重开保留构造位。
- iPad 模拟器自检会继续跑既有 kernel、ui-flow 与全部建模回归；样条像素自检已从旧的 `systemBlue` 更新为按 `source.definitionState` 的颜色；`verifySketchStyleRules` 断言带尺寸约束矩形在 `remainingDof == 2` 时完全定义绿、`remainingDof == 1` 为欠定义蓝、`analysisFailed == true` 为错误红。`verifyAppearance` 核对偏好解析、明暗对比度和画布底色切换；ui-flow 在计算器输入与 R3 圆角预览中切换外观，断言相机、选择、草稿、输入值和撤销深度不变。`verifyBetaPreviewAndHistory` 同时回放 `SketchPadModel` 的优先级/左结合/正负号/退格/除零恢复/不完整算式/非法数量和结果范围，结果带 `calculatorModel=1`；`violated` 约束 ID 经 `SketchModel` 解码到 `Draft` 和求解预览，约束面板只对核心报告的冲突 ID 标红并保留删除入口。
- 本次未做：真机 Apple Pencil 手感、Android/Windows 草图 UI 样式迁移、角度尺寸弧、φ 直径、小尺寸箭头外置、矢量约束图标、逐边构造线、固定原点/锁定约束后的 `remainingDof == 0` 完全定义口径。不要把 C++ 或模拟器验证当作这些项的产品验收。
