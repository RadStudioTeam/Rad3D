# 草图样式 token

本文说明 iPad 草图画布的设计 token、状态色规则和数据级构造线。**唯一实现来源是 [`apps/ipad/Rad3D/SketchStyle.swift`](../apps/ipad/Rad3D/SketchStyle.swift)**；绘制代码不得在调用点另写颜色、线宽、虚线节距或点半径。开发规则见 [`06-interaction-rules.md`](06-interaction-rules.md#草图样式-token)。

本轮只约束**草图画布**（包括退出草图后投影在三维视图里的草图轮廓）。左侧工具栏、计算器、面板等界面 chrome 不在这个 token 文件里。草图画布在 iPad 上强制深色（`overrideUserInterfaceStyle = .dark`），所以颜色以深色画布上的一次可读性为准。

## 1. 分工

| 视觉维度 | 只表达 |
| --- | --- |
| 颜色 | 几何定义状态：欠定义蓝、完全定义绿、选中橙、错误红；辅助/标注使用中性暖白与紫色 |
| 线型 | 图元角色：普通几何实线，构造几何同色虚线 |
| 粗细 | 图层级：普通几何 2.0pt，预览/辅助/标注 1.0–1.5pt，网格 0.6pt |
| 点 | 可操作的顶点/圆心/节点；辅助手柄与吸附反馈不得使用定义状态色 |

同一个含义全画布只用同一 token。反例：上一版用绿色表示“落在坐标轴上”，与完全定义的绿冲突；用紫色同时表示构造预览、多边形辅助圆、样条手柄、控制多边形和边中点。这些都已在 [SketchStyle.swift](../apps/ipad/Rad3D/SketchStyle.swift) 收口。

## 2. 定义状态色

[`Draft.definitionState`](../apps/ipad/Rad3D/SketchModel.swift) 和 [`SketchSnapshot.definitionState`](../apps/ipad/Rad3D/SketchModel.swift) 使用核心 `constraints::analyze()` 的读数。`rad3d_sketches_json` 在每份草图快照中附带派生的只读字段 `remainingDof` 和 `overConstrained`；它们**不写进 `.rad3d`**，核心每次重新计算。

| 状态 | 判定（自上而下） | 颜色 |
| --- | --- | --- |
| `error` | `overConstrained == true`（冗余或未满足约束） | `Geometry.error = systemRed` |
| `fullyDefined` | `remainingDof <= 2` 且没有错误 | `Geometry.fullyDefined = #40D685` |
| `underDefined` | 其它情况（含旧快照没有分析字段） | `Geometry.underDefined = #57C2FF` |

**完全定义的当前口径**：核心现有全部约束都是平移不变的，非空草图不可约地保留 2 个整体平移自由度（没有固定原点/锁定约束）。因此“形状完全定义、可整体平移”用 `remainingDof == 2` 判定为绿。这不是 Shapr3D 的零自由度含义；以后加入固定原点、锁定或锚定约束后，应把阈值收紧回 `remainingDof == 0`。该口径在规则文档里同步登记，不能由绘制代码各自判断。

状态色的优先级：**选中橙 > 错误红 > 完全定义绿 > 欠定义蓝**。几何线、圆/椭圆点、顶点、样条节点使用状态色；选中的点、边和轮廓仍使用 `Geometry.selected = systemOrange`。辅助手柄用 `Line.helper`，吸附反馈用 `Snap.color`。因此不能再用轴上线、吸附或中点去借用状态色。

## 3. Token 表

### 3.1 画布与参考

| Token | 值 | 用途 |
| --- | --- | --- |
| `Surface.canvas` | `UIColor(white: 0.075, alpha: 1)`（约 `#131313`） | 画布与标注遮罩底色 |
| `Surface.grid` | `white 7.5%` | 单级网格 |
| `Surface.gridWidth` | `0.6pt` | 网格 |
| `Surface.reference` | `white 78%`，alpha 0.30 | 实体投影参考轮廓 |
| `Surface.referenceWidth` | `0.8pt` | 实体参考轮廓 |

网格间距仍按既有 `Draft.gridInterval` 的 1-2-5 序列与 14pt 最小值计算，不在 token 文件里重复。

### 3.2 几何与填充

| Token | 值 |
| --- | --- |
| `Geometry.width` | `2.0pt`，圆头、圆角 |
| `Geometry.underDefined` | `#57C2FF`（原普通轮廓蓝，保留） |
| `Geometry.fullyDefined` | `#40D685` |
| `Geometry.selected` | `UIColor.systemOrange` |
| `Geometry.error` | `UIColor.systemRed` |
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
| `Dimension.color` / `lineWidth` | `#EBE6D9` / `1.0pt` | 尺寸线与尺寸界线同为细实线，2:1 对轮廓 |
| `Dimension.offset` | `36pt` | 为可点按尺寸留出操作空间，不随缩放漂移 |
| `Dimension.extensionGap` / `extensionOvershoot` | 2pt / 5pt | 界线离轮廓留 2pt，超出尺寸线 5pt |
| `Dimension.arrowLength` / `arrowHalfWidth` | 7pt / 3.5pt | 实心箭头，长:半宽 = 2:1 |
| `Dimension.fontSize` | 基准 17pt | 按动态字体和窗口短边调整，数值 16–26pt，半粗等宽数字 |
| `Dimension.cornerRadius` / `padding` | 8pt / 10×5pt | 文字按实测宽度留白 |
| `Dimension.Metrics` / `Grid` | 单行至少 48pt，双行至少 60pt，间距 10pt | 预留工具栏宽度，按最长数值和标题排布，放不下时分行 |
| `Dimension.backdrop` | `canvas 94%` | 仅用于让数字和网格/图线断开，视觉上融入画布 |

**单位统一**：画布上的线性与半径标注按 GB/T 4458.4 省略 `mm`（`R` 前缀保留，角度显示 `°`）；左侧检查器、浮动计算器仍保留单位输入提示。实时预览的长度数字同样不再带 `mm`，多边形/手柄拖动的数值读盘也走同一规则。

**显示统一**（`Draft.showAllMeasurements` 默认 `false`）：带驱动约束的尺寸始终随 `showDimensions` 显示；未加约束的自由测读（每条直边/圆的数字）只在**选中该图元**、或用户打开“显示全部测量”时出现。选中图元的检查层（白色 1pt 引线、字段标签）仍负责显示长度、弧长、半径、圆心角、方向角。

选中、常显和拖动预览统一由 `DimensionDrawing` 按当前标注框绘制。直线尺寸两端的箭头随尺寸线移动，界线保留图元端点，短尺寸将箭头外置。半径箭头落在圆或圆弧上，圆心角的标注弧随拖动改变半径。画布常显尺寸的点击区域与绘制矩形相同。

### 3.6 约束徽标

| Token | 值 |
| --- | --- |
| `Badge.background` | `white 16%`，alpha 0.96（中性，不再有青色块） |
| `Badge.foreground` | `#EBE6D9` |
| `Badge.fontSize` | 11pt，等宽数字、半粗 |
| `Badge.cornerRadius` / `padding` | 4pt / 5×2pt |
| `Badge.offset` | 13pt（约束边法向偏移） |

约束符号仍是已有 `SketchConstraintKind.symbol` 的文本；替换成矢量图标是后续工作，但颜色和尺寸已统一到 token。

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

- `geometry.sketch_style`（`rad3d_verify sketch_style`）：构造轮廓被区域分析/成型排除、索引保留；完全尺寸矩形 `remainingDof == 2`；C ABI JSON 保留 `construction` 并输出派生字段；`.rad3d` schema v21 保存重开保留构造位。
- iPad 模拟器自检会继续跑既有 kernel、ui-flow 与全部建模回归；样条像素自检已从旧的 `systemBlue` 更新为按 `source.definitionState` 的颜色。
- 本次未做：真机 Apple Pencil 手感、Android/Windows 草图 UI 样式迁移、角度尺寸弧、φ 直径、小尺寸箭头外置、矢量约束图标、逐边构造线、固定原点/锁定约束后的 `remainingDof == 0` 完全定义口径。不要把 C++ 或模拟器验证当作这些项的产品验收。
