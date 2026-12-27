# Rad3D 平板输入、图元与约束开发规则

适用于开发者、评审者和 Agent。规则最初以 `f125c0d` 为基线。**M0/M1 的首轮实现与验收见 [交互回放与共享拖动](reports/m0-m1-interaction.md)；M2 的 Android 模拟器最小验证见 [Android M2 报告](reports/m2-android.md)，但 Android 实体触笔设备尚未验证；M3 共享交互迁移已完成，见 [M3 完成报告](reports/m3-shared-interaction.md)（含第一阶段 [共享命中/选择/锚点](https://github.com/RadStudioTeam/Rad3D/blob/19f3eafd7a1445d7b79fe63677cf67551197cbfd/docs/reports/m3-shared-hit-selection.md)）；M4 共享三维选择/面推拉与双端 C ABI 互读收尾见 [M4 报告](reports/m4-shared-picking-interop.md)，iPad Air 11-inch (M4) / iPadOS 27.2.1 真机自动验收见 [真机报告](reports/ipad-m4-device-acceptance.md)，但产品级移动验收（人工触笔、性能、Android 全工具 UI）未完成。** 当前共享交互覆盖选择/多选、直线/弧/圆/腰形槽的命中与测量、端点传播与成组拖动、弧变径、吸附、数值 intent、笔迹识别/实时弧跟踪、腰形槽轮廓生成，以及三维选择 tap/最近 ID 与面推拉投影取整；iPad 默认使用共享实现，Android 以原生 C ABI 探针复用同一组几何/命令。**Android 交互画布仍是 M2 最小直线演示，未接多选/弧/笔迹/数值/三维编辑 UI；Android 实体触笔、人工 Apple Pencil 触控、真机性能分位数和完整产品互读仍未验收。** 本文中的完整状态机、跨平台桥接与回放格式用于约定目标；当前 ABI 包括 [interaction.h](../core/include/rad3d/interaction.h) 的 `rad_drag_*_v1`、[selection.h](../core/include/rad3d/selection.h) 的 `rad_pick_v1`/`rad_selection_toggle_v1`/`rad_measure_*_v1`、[motion.h](../core/include/rad3d/motion.h) 的 `rad_motion_update_v1`、[sketch_edit.h](../core/include/rad3d/sketch_edit.h) 的 `rad_measure_edit_v1`、[recognition.h](../core/include/rad3d/recognition.h) 的识别/tracker、[slot.h](../core/include/rad3d/slot.h) 的腰形槽轮廓互操作，以及 [solid_interaction.h](../core/include/rad3d/solid_interaction.h) 的三维选择/面推拉 intent；回放/对拍样例由 [rad3d_replay](../tests/interaction/interaction_replay.cpp)、[interaction_selection.cpp](../tests/interaction/interaction_selection.cpp) 及 CTest 其余 `interaction.*` 用例和 iPad/Android 自检读取，跨端文件往返由 [test-interop.sh](../scripts/test-interop.sh) 执行。

## 基础手势与非模态编辑

此规则适用于现有及新增的草图、实体与变换工具。旧报告描述的手指选取、长按选体、点空白结束草图和可选的仅笔模式已废止。

- 画布几何选取、辅助拾取、绘制和拖动使用 Pencil。普通单点按顶点、边、面顺序择近命中。双击选整个实体，包括边缘命中，不串发单击或推拉。悬停只反馈。工具手柄和明确的选平面、选点等步骤先处理专用目标，未命中不得退回普通绘制。
- 进入草图前的「选择草图平面」步骤允许手指与 Pencil 点按基准面或实体平面，命中与悬停预览共用同一射线求交；进入草图画布后，几何选取、绘制和拖动仍使用 Pencil，手指只负责导航与空白清除。
- 手指负责导航。手指或笔单点空白均清除选择，包括多选和区域。已选草图从空白起笔时整次轻微抖动只清选择。空白不退出草图、不生成几何、不写历史。只有明确完成操作才离开草图。
- 尺寸、坐标、角度、约束数值和阵列数量用 Pencil 拖动或点标注打开画布内浮动计算器，保留手指导航。iPad 统一复用 DimensionPad，支持四则运算、正负号、退格、取消和确认。计算器锚定手柄或标注，创建数值图形时锚定草图原点，随视图变换并避开屏幕边缘。禁止独立编辑页、侧栏数字表单、系统键盘、alert、sheet 和系统 popover。名称等文本不受此限。
- 计算器按键先于画布命中，编辑时固定未选参数。取消不写入，切换目标不沿用临时值。无效输入不得提交，确认整个操作只产生一次撤销。回归用例包括矩形宽高分步输入后取消、偏移输入 12 ÷ 3、阵列拒绝小数数量、旋转视图和靠边标注定位。
- 左侧一级工具每项使用一个图标和最多两个字；两字短标题放在 44pt 工具栏的图标外侧，不塞到按钮下或工具栏底框内。相关变体共用入口，图标右下角显示三角，点按展开二级选项。缺少选择时禁用相应工具，窄屏可滚动。草图编辑期间左右工具栏常驻，浮动手柄和计算器尽量避开两侧。切换工具取消未提交预览，重复点当前工具保留输入。空草图或无选择时阵列保留灰色图标和文字，禁用菜单。线弧统一识别直线、圆弧和整圆。
- 「对象」等列表类入口使用贴在对应工具栏按钮旁的非打断式浮动 tooltip，不用 sheet、全屏面板或遮罩；打开时画布导航、Pencil 选取与其它工具保持可用，点空白不关闭，再点入口、「完成」或开始草图编辑/画布工具时收起。
- 所有草图编辑工具必须把应用、取消、模式和辅助操作做成手柄旁的独立小图标，禁止屏幕角落、侧栏、底栏和独立面板的确认框。模式选项从对应图标就近展开，数值标注仍打开浮动计算器。偏移跟随双箭头，旋转避开整圈拖动区域，修剪跟随点选位置或笔迹末端。图标命中优先于画布，未命中仍允许手指导航。视图平移、旋转、缩放及手柄拖动时更新位置，靠边翻转或内移。
- 验收时检查偏移整链与单边切换、复制、阵列两方向和解除关联、修剪末端定位。模式变化只更新预览，预览无效时禁用应用。取消不写入，一次有效应用只产生一次撤销。解除关联作为单独命令验收。
- 回归至少覆盖两种输入点空白、手指触碰几何、单击点边面、双击实体、专用工具抢占和轻抖。记录实际验证层级，真人触笔单列。

## 草图样式 token

草图画布的元素样式只维护一份：实现 token 在 [`SketchStyle.swift`](../apps/ipad/Rad3D/DesignSystem/SketchStyle.swift)，逐值说明与对标依据在 [`sketch-style-tokens.md`](sketch-style-tokens.md)。绘制代码不得在调用点另写颜色、线宽、虚线节距或点半径；新元素先归入已有角色，确实需要新角色时先补 token 和说明，再写绘制。

- **颜色只表达定义状态**：欠定义蓝 `#57C2FF`、完全定义绿 `#40D685`、选中橙 `systemOrange`、错误红 `systemRed`。优先级为选中 > 错误 > 完全定义 > 欠定义。绿色不得再借给“落在坐标轴上”或吸附；轴上提示由 H/V 约束徽标表达。辅助手柄用辅助紫，吸附用独立青色。
- **定义状态来自核心求解器**：`constraints::analyze()` 的 `remainingDof` / `overConstrained` 作为只读派生字段随草图快照给画布，不持久化。当前所有约束平移不变，非空草图至少保留 2 个整体平移自由度，所以“完全定义”暂按 `remainingDof == 2` 判定；新增固定原点、锁定或锚定约束后必须收紧到 `remainingDof == 0`。禁止平台端自行数自由度或改口径。
- **线宽和线型**：机械制图式粗:细 = 2:1，普通几何 2.0pt、尺寸/辅助细线 1.0pt、实时预览 1.5pt、网格 0.6pt。实时预览不得比最终轮廓更粗。普通几何实线；构造几何必须用数据字段而不是紫色/虚线装饰表示。
- **构造线**：`Profile.construction` / `SketchProfile.construction` 是持久数据。构造轮廓仍可吸附、选中和受约束，但不参与区域、孔岛、containment 或成型；区域分析保持原索引，构造父级为 -3。C ABI、`.rad3d` v21（`sketch-construction-v1`）、重开和撤销都必须保留该标记。构造样式采用几何状态色降透明度 0.64 + 虚线 `[6,4]`，不填充。当前粒度是整轮廓（选一条边切换所在 Profile）；不得在文档里宣称逐边构造。
- **尺寸统一口径**：尺寸线和尺寸界线同为细实线，线宽、偏移、界线超出量、箭头、字体全部用 `SketchStyle.Dimension`。画布上的毫米数值省略 `mm`，保留 `R` 前缀和 `°`；左侧检查器/计算器可以保留单位提示。只有带驱动约束的尺寸默认常显；自由测读仅在选中图元或用户打开“显示全部测量”时出现。检查层与实测数字共用同一几何来源。
- **点与辅助线做减法**：顶点、圆心、节点、中点、手柄、吸附环分别使用 `SketchStyle.Point` / `Snap`；中点等辅助点不得再用几何状态色。紫色只表示辅助，不得同时充当构造几何；构造几何与辅助都要用各自线型/颜色。
- **尺寸结构对标 GB/T 4458.4、线宽对标 GB/T 4457.4 / GB/T 17450**：国标是成图规则，不是触控深色界面的配色表。GB/T 18229 的按线型屏幕色只借“同类型同色”的原则，不照搬。当前未实现的 φ、角度弧、小箭头外置等不得用假标注补齐。
- **验收**：样式回归至少覆盖状态色映射（蓝/绿/橙/红）、完全尺寸矩形 `remainingDof == 2`、自由测量默认隐藏与“显示全部测量”、构造线区域排除与成型拒绝、C ABI 与 `.rad3d` v21 往返、切换构造一步撤销；iPad 自检还要跑既有 kernel、ui-flow 和建模套件。Android/Windows 草图 UI 和真人持笔手感不在本轮自动验证内，修改样式后明确登记未覆盖项。

## 1. 工程判断与决策

一次直线操作实际包含三件事。设备报告笔尖位置，工具判断用户想画线、选边还是改端点，文档决定哪些改动满足约束。三者的变化频率与测试方式不同。

从 `8ac9749` 到 `f125c0d` 的 10 次提交全部改动了应用入口文件，其中 9 次改动了同一个草图文件。可用 `git log -10 --format= --name-only f125c0d | sort | uniq -c` 复核。这说明改动集中，无法从提交次数推算合理工期。直线抖动与浅弧的区分、抬笔误差、掌触和延迟仍需人工调试。长按改为先选后拖是需求变化。跨文件重复判定、每次调参都要完整启动应用、第二端重写同一算法则是可减掉的成本。

**决策：原生输入与显示，共享 C++20 交互逻辑和草图求解。** 延续 [原架构](02-architecture.md) 与现有 C ABI。设备适配器只认识笔、手指、按键等能力。工具只认识输入样本、几何目标和编辑意图。图元只实现自身几何和允许的编辑。先迁移一条完整操作，避免先写通用框架、重写 UI 或更换几何内核。只有出现实际复用需求时才增加接口。

| 当前证据 | 已有能力与风险 | 后续归属 |
|---|---|---|
| [Modeling.swift](../apps/ipad/Rad3D/Editor/Modeling.swift) | M3 后只做 `CGPoint` → `rad_uv` 与 C 结果 → `PencilStroke` 的包装；识别与连续 tracker 已在 [recognition.cpp](../core/src/interaction/recognition.cpp)，旧 Swift 算法已删除 | 采样留在原生端；识别、拟合与抗抖只维护共享一份 |
| [SketchModel.swift](../apps/ipad/Rad3D/Editor/Tools/Sketch/SketchModel.swift) | SketchSurface 仍处理 UIKit、手势与绘制；M3 已把命中/选择、拖动的所有图元数学、弧变径、数值 intent 指向共享层。旧 `SketchMotion` 与 `EdgeMeasurements.legacyCommand` 仅作回退保留 | 继续分离事件归一与状态展示；旧回退在真机与文件样例验收后清理 |
| [WorkspaceControls.swift](../apps/ipad/Rad3D/Editor/WorkspaceControls.swift) 与 [Viewport.swift](../apps/ipad/Viewport/Viewport.swift) | 标注投影、UIKit 命中和三维操作各有坐标逻辑 | 共享变换与命中结果，平台负责文字布局、键盘、渲染及系统手势 |
| [Rad3DApp.swift](../apps/ipad/Rad3D/App/Rad3DApp.swift) | PlateSession、UI 状态及自检集中。当前有自动化几何样例；M0 回放由 [DragReplay.swift](../apps/ipad/Rad3D/Verification/DragReplay.swift) 与 [interaction_replay.cpp](../tests/interaction/interaction_replay.cpp) 读取同一合成样例。Android 已有 JNI/模拟器自检；尚未接共享 JSON 回放文件 | 留下会话调度和界面组合。可独立运行的几何断言迁到核心测试，保留桥接冒烟测试 |
| [C API 实现](../core/src/api/c_api.cpp)、[求解器](../core/include/rad3d/constraints.hpp) | 已有命令、约束检查、求解、候选会话和重建。Swift 的 reshape 路径检查候选，未自动求解任意拖动 | 复用现有实现，先验证能力缺口，再扩展批量编辑 |

## 2. 依赖边界与一次操作的数据流

下列目录为建议落点。新代码按职责组织，文件仍可随迁移调整。

| 层 | 接收与输出 | 不应承担 |
|---|---|---|
| iPad UIKit / Android 原生 View 适配器 | 原始事件、系统取消、屏幕密度、设备能力 → 有序样本批次 | 判断直线或圆弧、选择约束、计算半径 |
| `core/interaction`（M1/M3 共享层） | 样本、变换、选择集、工具状态、只读几何 → 命中、操作意图、标注锚点、预览反馈；M1 的 `rad_drag_*_v1` 直线拖动，M3 的 `rad_pick_*`/`rad_selection_toggle_v1`/`rad_measure_*`、`rad_motion_update_v1`、`rad_measure_edit_v1`、识别/tracker 与腰形槽生成 | 调用 UIKit、JNI、写工程或持有可变 OCCT 实体 |
| `core/sketch` 与 `core/geometry` | 几何查询、编辑意图、已有约束 → 候选几何、残差、冲突及引用变化 | 处理像素密度、手势时长或弹窗 |
| `core/document` 与 `core/api` | 版本化命令 → 校验、重建、候选快照、错误 | 接收每个笔尖采样点作为独立文档命令 |
| 原生展示与会话控制 | 反馈 → SwiftUI/UIKit/Metal 或 Android UI。确认后采纳候选会话 | 重新拟合、偷偷调整几何、直接改持久化数据 |

**调用顺序**。按下时从当前快照构建一次命中与连接信息。移动时复用它，从原始快照和当前输入计算预览。抬笔或数字键盘确认时提交最后有效候选。取消时释放临时状态。下一笔从新的正式快照开始。

- 共享输入层可在桌面无界面运行。基础向量、变换、命中、拟合及操作状态测试不依赖移动 SDK、GPU 或 OCCT 建模。需要真实求解、存储、实体重建的用例再链接完整内核。
- 跨平台桥接建议使用不透明交互会话句柄、版本号、结构大小、固定宽度字段及批次数组。输入缓冲仅在调用期间借用，异步使用须复制。输出注明所有权及释放方式，异常在 C 边界转换。不得跨 ABI 暴露 Swift、Kotlin、STL 对象或裸文档引用。
- 输入按批送达，移动反馈可按帧合并。识别所需的历史样本不能随渲染丢弃。避免逐点跨 JNI、整份草图 JSON 往返、刷整个页面或执行 OCCT 布尔运算。
- 一次只允许一条写入路径。预览结果带文档版本、手势编号、序号。丢弃过期、取消后或已切换草图的结果。新旧实现并行比对时，只有主路径可以写入。

## 3. 输入契约与手势仲裁

建议最小契约如下。字段可由原生类型适配，示例不是已发布 API。

| 值对象 | 必需信息 | 规则 |
|---|---|---|
| InputSample | pointerId、设备种类、阶段、单调时间 µs、视口 x/y、样本来源 | 种类含 pen、finger、mouse、unknown。阶段含 down、move、up、cancel、hover。区分实测、历史和预测 |
| Capabilities | 悬停、压力、倾角、按键、双击、轻捏等可用项 | 缺失值显式标记。手写笔基础画线和拖动不依赖压力或专用按键 |
| ViewTransform | 视口范围、方向、缩放、偏移、像素比、草图平面、变换版本 | 逻辑坐标以视口左上为原点，向右、向下为正。草图 UV 用 mm，内部角度用 rad，UI 与现有 Angle 约束用度，边界转换一次 |
| Hit / Intent | 对象引用、命中部位、距离、优先级、选择集、操作及固定量 | 记录按下时的目标，移动途中不得因路过其他线段而切工具 |
| Feedback | 临时图元、吸附候选与锁定状态、辅助线、标注值、选中项、错误码 | 反馈不进入工程。文字、图标、触感由原生端决定 |

iPad 以视口 point 为初始逻辑单位，Android 适配器将原生坐标按密度转换为配置的逻辑单位。两端按实机校准可触范围，不能假定相同数值对应相同物理距离。渲染像素、触摸容差与模型容差分开。几何命中先按投影距离筛选，再在草图平面求精确坐标。视图和标注共用同一正逆变换。旋转、窗口变化或失焦时，冻结当前笔划变换或明确取消，禁止半笔换坐标系。

按 pointerId 追踪一次接触，按时间合并真实与历史样本并去重。预测点只能用于显示，悬停不得写入。双击、轻捏、侧键映射为可选的语义快捷操作，并提供 UI 入口。设备缺少能力时保持基础操作。草图画布只允许笔绘图，指触用于导航，界面按钮可触控。笔正在编辑时锁定当前操作，误触不得改变相机或提交图元。

| 状态或输入 | 处理顺序和结果 |
|---|---|
| 空闲 → 按下 | 先过滤系统与 UI 控件，再判断已选端点、圆心、已选边、其他命中或空白。保留轻点与拖动两种可能 |
| 未越过移动阈值即抬笔 | 点图元切换选择，追加多选，点空白清空。点尺寸数字打开原位数字键盘。无文档写入 |
| 单选后移动 | 拖端点修改几何，拖直线或圆心平移，拖弧身改半径。无需长按。未选中的位置起笔按当前绘图工具处理 |
| 多选后移动 | 从已选边或圆心开始整组平移，优先于单边变径与端点编辑。所有选中项共用一个位移 |
| 绘制中 | 连续曲率证据充分才从直线转弧。识别与显示共用同一条候选曲线。抬笔不得用孤立尾点重新分类 |
| 编辑中 → 完成或取消 | 抬笔沿用最后有效预览，数字输入只在确认时提交。系统取消、版本失效、无有效候选时清理预览且不写历史 |

现有 iPad 拖动起始阈值约 4 pt，端点命中上限 13 pt，吸附进入 11 pt、退出约 16 pt。迁移时先保持基线，集中到可版本化的输入配置，调参要有改前、改后的样例。阈值不写入图元或文档。

## 4. 新图元如何接入

先判断需求改变了哪一层。新手势只增加操作意图或映射，新绘制方式优先生成已有图元，新约束单独定义数学关系。只有现有表示无法无损表达、且确实需要独立编辑或持久化时，才引入新几何类型。

**一个图元只提供一份解析定义。** 逐项实现或声明不支持下列能力。可采用普通 C++ 值类型与函数组合。无须按图元复制手势识别器、状态机、求解器或完整 UI。

| 能力 | 交付内容 |
|---|---|
| 定义与有效性 | 最小参数、单位、方向、退化条件、开闭性。渲染折线不能成为精确几何来源 |
| 查询 | 包围盒、最近点、投影距离、参数区间、长度、端点、切向。交点查询说明重合、相切、多解和有效区间 |
| 控制点与吸附 | 可拖部位、可吸附部位及优先级。显示点不一定可拖，圆心与普通端点应区分 |
| 编辑与标注 | 各部位产生的操作意图、固定量、驱动量、派生量、范围、标注锚点。拖动与数字输入共享参数逻辑，固定量不同时显式区分 |
| 关系与拓扑 | 支持哪些约束、对相邻对象的影响、闭环接缝、退化及引用重映射 |
| 持久化与成型 | 命令、快照、保存重开、旧版数据、撤销重做、轮廓提取、成型或明确拒绝。新增文件类型字段需有版本与迁移测试 |

**现有直线和圆弧的行为基线**

- 移动端点固定另一端。弧的中间通过点随弦做旋转与等比缩放，保持有向扫角及优弧、劣弧分支。不能把弧中点当作弦中点。拖弧身固定圆心与扫角，两个端点径向随动。
- 拖线身保持方向与长度，多选保持相对位置。从原始坐标计算位移，禁止逐帧累加。共享端点只更新一次，闭环的首尾副本同步。数字改弧长固定半径和起点，改直线方向角固定起点和长度。
- 对应点位编辑应明确锚定策略。目前数值改弧端点与拖端点走不同代码，前者保留原通过点、后者保留扫角。迁移时先记录差异，统一前由产品确认，不得顺手改变文件或交互语义。

**例一，增加腰形槽绘制。** 先用中心线两端和宽度生成两条直线与两段半圆弧，复用选择、标注、吸附、撤销与成型。宽度必须为正，中心距为零时明确拒绝或按产品定义转换。若要求改宽度时始终相切，再定义复合参数和依赖，验收重开后关系仍生效。基础轮廓不能宣称已具备永久相切能力。

**例二，增加线与圆弧相切。** 这是约束扩展。现有线圆相切不能直接当作线弧相切。定义切点是否必须落在有限弧和线段上、内外侧、端点相切、反解分支、退化与过约束。先在共享求解器测试，再接候选提示、确认、移除和文件回读。无需改 Pencil 事件采集。

## 5. 吸附、连接与约束

| 关系 | 生效时机 | 保存和解除 |
|---|---|---|
| 临时吸附 | 在屏幕容差内选候选，退出范围后释放 | 仅写入确认后的几何位置，不自动增加永久约束 |
| 拓扑共享 | 多条边引用同一顶点，或闭合链首尾表示同一点 | 修改一次传播到所有引用。断开需要明确的拆分操作 |
| 持久约束 | 显式添加，或产品定义且可见、可撤销的自动规则，例如水平和垂直 | 有类型、引用和编号，受求解器校验，可删除，保存重开后仍成立 |
| 临时编辑目标 | 拖动中固定另一端、保持扫角、维持多选相对位置 | 只在当前操作有效，不自动转成约束 |

**兼容风险**。当前 SketchMotion 还将数值完全相同的非圆端点视为连接，跨轮廓也可能随动。保留基线回放，另测“重叠但独立”。目标模型用明确的拓扑引用或 Coincident 表达关系。把旧工程改为新语义前要有迁移和回退方案，不能仅凭接近阈值焊接端点。

1. 先建立移动集合与相邻关系，再从静止候选中吸附。排除自身、组内对象、会形成零长边或无效弧的候选。组移动从所有可移动端点取最佳可行点对，全组只施加一次修正。禁用吸附时仍执行既有约束。网格默认仅作参考。
2. 排序依次考虑仍在退出范围内的已锁定目标、当前工具允许的候选类型、投影距离、稳定引用。距离相等必须可复现，不能依赖哈希容器遍历次序。无有效目标时保持自由预览或显示冲突。候选图标和提交目标取同一结果。
3. 现有草图引用由草图 ID、轮廓与边或顶点索引组成。操作期间附带基准版本。修剪、延伸、分割、删除或闭合引起索引变化时提供旧引用到新引用的映射，处理选择、标注、约束和特征引用。无法唯一恢复时返回诊断，不把旧索引套到另一条边。稳定子图元 ID 属于后续存储设计。
4. 共享求解器是持久约束的裁决者。优先使用 [constraints.hpp](../core/include/rad3d/constraints.hpp) 中的 add、editPoint、editDimension、check 和 analyze。check 验证候选，不能代替求解。当前长度只适用于直线，半径约束针对完整圆。圆弧的显示尺寸和永久驱动约束要分别验收。
5. 拖动多点时，保持既有约束和本次操作的不变量，再尽量接近笔尖位置。若无法满足，返回涉及的约束、原因或最近可行状态。不得偷偷删约束、改变弧分支或轮流提交单点来模拟组移动。若现有 editPoint 不能表达成组固定量，增加一次性多目标编辑并测试，不在平台端再造求解器。

## 6. 预览、提交和错误边界

现有 [rad3d_sketch_next](../core/include/rad3d/c_api.h) 接收源会话、基准版本和 JSON 命令，返回独立候选。实际动作见 [c_api.cpp](../core/src/api/c_api.cpp)。move 调用 editPoint，dimension 处理驱动尺寸，constraint 添加约束，reshape 接收整体草图并检查约束、重建关联实体。reshape 已在实现中使用，头文件动作列表仍待补齐。

- 按下记录基准版本、快照、选择集和变换。移动只算受影响的图元。精确求解可异步合并，旧结果不能覆盖新预览。数值输入、手势提交都走版本检查。
- 确认时校验目标、范围、拓扑、约束、引用和关联实体重建。成功才交换候选、记录一次历史并触发保存。无变化、取消、冲突或版本不符均不得改变正式文档、撤销栈或保存状态。保留当前工具与视角。
- 使用明确错误类别和可定位的对象引用。可行时展示冲突约束 ID。桥接层需验证错误能传达给 UI，不能只写日志。预览与最终求解超出允差时提示用户重新确认。
- 新增动作要同时更新头文件说明、实现、桥接、序列化样例和失败回归。高频交互接口与持久化命令分开演进。

## 7. 开发者与 Agent 工作单

开工前写出以下内容，随任务说明、提交说明或评审记录维护。修复问题时先保留可复现的失败输入。缺少真机时可以继续完成共享代码、回放与模拟器工作，明确待验收项。

```text
需求及不变行为
操作序列与冲突优先级
新增或复用的图元能力、编辑意图与核心接口
固定量 / 可变量 / 约束 / 吸附 / 退化条件
预览、取消、提交、撤销及旧版本处理
平台特有部分与无此设备能力时的路径
最小失败样例、期望几何、容差及历史变化
执行的验证、未覆盖项、回退办法
```

评审时逐项核对：

- [ ] 新增图元无需修改设备事件采集。新增设备无需复制图元数学。新增关系有独立的求解和保存测试。
- [ ] 工具不依赖 UI 文案或控件顺序。命中和标注使用相同的变换和几何版本。
- [ ] 拖动、数字输入、撤销重做、保存重开有一致的可解释结果。选择切换、指触导航、失焦、系统取消不会误提交。
- [ ] 交付物标明已实现、模拟验证、真机自动验证及人工待验收的范围。临时平台特例有原因、回放样例与移除条件。

## 8. 回放与验证

[合成输入样例](examples/sketch-drag-v1.json) 是首批回放规格；无 UI 的 C++ 程序 [rad3d_replay](../tests/interaction/interaction_replay.cpp) 与 iPad 自检 [DragReplay.swift](../apps/ipad/Rad3D/Verification/DragReplay.swift) 都直接读取它。当前包含三个原始样例和六个回归样例（吸附滞回、释放、移动起点、低于阈值、回到原位、吸附成零长边时回退自由移动）。每个 case 从同一初始快照开始。profiles 是折线顶点列表，索引从 0 开始。初始选中第一条边。事件按 columns 顺序排列。previewSnapUV 指最后一个 move 的吸附点。当前程序核对提交后的几何（1e-6 mm）、吸附点、提交与撤销次数，以及 C++ 的端点/整体平移意图；Swift 对照还比较两路径的预览序列、吸附点、命令剖面和选择集。该容差仅用于这组合成数据。

JSON 样例只覆盖直线拖动的首批操作。M1 还在 iPad 自检中构造了顶点重合、水平/竖直约束、点击选择、旋转并缩放视图以及不支持图元回退的合成用例，见 [报告](reports/m0-m1-interaction.md)。真实笔迹、系统取消和性能仍按第 8 节的分层验证记录。

以 shared-endpoint 为例，视口 (228,241) 逆变换得到 (25.6,11.8) mm，距目标 (25,12) 约 3.16 个逻辑单位。末尾 up 故意跳回起点附近，仍应提交最后预览。translate-edge 用同一吸附目标，首边两端都平移 (5,12) mm。cancel 在相同预览下保留原文档。

| 层级 | 最小验证 | 发现问题后的归属 |
|---|---|---|
| 纯几何 | 直线抖动、浅弧、顺逆时针、优弧、临近闭合、退化、解析圆心与端点 | 拟合、图元数学 |
| 事件回放 | 选中再拖、短按、两指插入、悬停、历史样本分批、取消、抬笔跳点、视口变换、吸附进入和退出、等距候选 | 输入映射或交互状态机 |
| 文档与 C ABI | H/V、重合、重复与冲突、分组平移、闭环共享、版本过期、一次撤销重做、特征重建失败回滚、保存重开 | 约束、引用、事务或桥接 |
| 平台集成 | 同一合成样本经各平台适配后比较语义。不同密度、旋转与缩放下换算到同一 UV。预测样本不能影响结果 | 平台适配与变换 |
| 真人持笔 | 短线、慢画、快速转弯、掌触、笔指切换、小目标、视差、断触。记录笔型、设备档位、刷新率及延迟分位值 | 设备调校与产品验收 |

真实笔迹只在用户授权下本地采集，优先提炼成匿名合成样本。测试输入附配置版本、基准几何、真实或预测来源、预期动作及结果。回放以事件时间推进，不依赖机器实际等待。分批方式不应改变同一批有序实测样本的语义。比较解析几何与约束残差，不要求两个 GPU 像素一致。

**现有可运行入口**。仅在对应环境已配置时执行。主机交互回放不依赖 OCCT；Android 入口需要 NDK、OCCT Android 构建和 Gradle/AVD，说明见 [apps/android/README.md](../apps/android/README.md)。

```sh
# 无 OCCT 的共享交互回放（主机）
cmake -S . -B build/interaction -DRAD3D_INTERACTION_ONLY=ON -DBUILD_TESTING=ON
cmake --build build/interaction -j 4
ctest --test-dir build/interaction --output-on-failure

# 已配置的 macOS 核心构建
cmake --build build/mac --target rad3d_verify -j 4
ctest --test-dir build/mac --output-on-failure

# Xcode 和已启动的 iPad 模拟器
./scripts/build-ipad.sh iphonesimulator
./scripts/test-ipad.sh

# 已配对、解锁、配置签名并保存当前工程的设备。会重装开发版并重启
./scripts/test-ipad-device.sh "$DEVICE_UDID" "$DEVELOPMENT_TEAM"

# Android M2：构建同一 CMake 交互层、OCCT arm64 和 Gradle APK，再验证
./scripts/build-android.sh interaction
./scripts/build-android.sh occt
./scripts/build-android.sh app
./scripts/test-android.sh
```

iPad 自检的 `verifyKernel` 先运行 `verifySharedReplay`（含 `verifyAdapter` 专项），再运行原有 `verifySketchDrags`、`verifyEndpointDrags` 和 `verifyLinePlacement`，以及 `verifySharedSelection`/`verifySharedMeasure`/`verifySharedSlot` 与旧路径对拍。默认共享路径下：`SketchSurface` 的命中/选择用 `SharedSelection`，单选中直线拖动用 `SharedDrag`，其余端点传播、多选成组、弧/圆拖动用 `SharedSketchMotion`，弧变径和数值 inspector 用 `rad_measure_edit_v1`，墨迹识别/实时弧用 `recognition.cpp`。`--legacy-sketch-drag` 强制旧 Swift 拖动路径，`--legacy-sketch-hit` 可关闭共享命中/选择；`verifySharedReplay` 始终同时对照旧路径与共享路径；`--show-slot` 以共享腰形槽生成器显示普通草图。改笔事件时仍须另列真人持笔用例。Android M2 自检验证 JNI 加载、预览不写、C ABI 提交/保存重开、撤销、取消、旧 revision 和合成 `TOOL_TYPE_STYLUS` View 事件；M3 新增 `PASS m3 selection=1 measure=1` 与 `PASS m3 motion=1 edit=1 recognition=1 slot=1` 是共享 C ABI 的原生探针，不是 Android UI 选择/编辑或实体笔验收。

M4 的 3D 验证：iPad `Viewport` 的 `Selection.tap`/`pick` 最近 ID/`FaceDrag` 投影调用 [solid_interaction.h](../core/include/rad3d/solid_interaction.h)，`verifyPicking` 继续检查六向命中、面/边/顶点和推拉投影；主机 `interaction.solid3d` 与 Android `PASS m4 solid3d=1` 覆盖同一数学。跨端文件验证用 `./scripts/test-interop.sh`（[M4 报告](reports/m4-shared-picking-interop.md)）：需要已启动的 iPad 模拟器、已构建的 `build/android/Rad3D-debug.apk`，Android 未运行时脚本冷启动 `rad3d-m2-api35` 并在退出时关闭。`--verify-interop` 和 Android `mode=interop` 是自动验证入口，不是产品 UI 的导入/导出按钮。

文件交付验证（[文件交付首轮报告](reports/ipad-file-delivery.md)、[工程管理首轮](reports/ipad-project-management.md)）：`test-ipad.sh` 与 `test-ipad-device.sh` 在既有阶段之外运行 `--verify-file-delivery`，检查 `exportProjectCopy`/`importProject` 使用的外部副本、回读、同名导入、复制/重命名/回收站/恢复、长中文名、非法文件、覆盖保护、过期 revision、只读目标、恢复副本和 STEP/STL 文件生成；输出前缀 `PASS fileDelivery `。这是 picker/工程菜单背后逻辑的自动夹具，不是系统文件选择器或工程菜单 UI 的人工验收。

通用建模路径验证（[通用建模 A 报告](reports/ipad-general-modeling-a.md)、[C 首轮](reports/ipad-general-modeling-c.md)、[跨进程恢复](reports/ipad-crash-resume.md)、[撤销深度](reports/ipad-undo-depth.md)）：`test-ipad.sh`、`test-ipad-device.sh` 运行 `--verify-general-modeling`，从空白 XY 草图和使用产品状态方法完成矩形→拉伸→顶面圆草图→贯穿→四边圆角→测量→撤销重做→保存重开→STEP/STL，并追加 `invalidFillet`/`historyUnchanged`/`autoSave`/`recovered`/`cExport`；随后脚本重启应用进程运行 `--verify-crash-resume`，经恢复副本同一 `loadProject` 路径读取 7 mm 状态并导出，输出前缀 `PASS crashResume `；`--verify-undo-depth` 再做 30 次推拉→30 次撤销→30 次重做并逐步核对体积，输出前缀 `PASS undoDepth `。不调用安装板向导/板件命令。该夹具是 ContentView 状态方法级，不是真实触摸/写盘中途强杀/30 分钟长稳/人工手感或独立 CAD 回读。

独立切片器验证（[独立切片器回读](reports/ipad-independent-readback.md)）：`scripts/test-independent-readback.sh` 在宿主 Mac 上用 Bambu Studio 02.09.01.70 `--info` 和 `--slice 0` 读取/切片 `test-ipad.sh`/`test-ipad-device.sh` 拉出的 `general-modeling-A.stl`；断言 `manifold=yes`、1 part、尺寸 80×50×6 mm、524 facets、网格体积 23482.912 mm³（精确值 23482.407，差约 0.002%）、gcode 30 层非空，输出 `PASS independentReadback ... slice=ok`。Bambu Studio 不能读 STEP；STEP 由下方 Gmsh 回读。

独立 STEP 回读（[独立 STEP 回读](reports/ipad-independent-step.md)）：`scripts/test-independent-step.sh` 用 Gmsh 4.15.2 Python API 导入导出的 STEP，断言实体数、包围盒与体积；通用 A 为 1 个实体、80×50×6 mm、23482.407105 mm³，B 仅新体为 1 个实体、60,0,0→110.8,25.4,6.35 mm、7558.532 mm³，输出 `PASS independentStepReadback engine=gmsh ...`。Gmsh 与 Rad3D 都基于 OpenCASCADE 生态，不是异构内核；未覆盖复杂装配/曲面 STEP。

Q05 静态审计（[报告](reports/ipad-q05-audit.md)）：无网络 API/框架/ATS 引用；但强制深色 3 处（无浅色主题）、accessibilityLabel 5 处，随后为草图/三维视口补两处标签与 `allowsDirectInteraction`（7 处）；再新增 `appTheme`/“浅色外观”开关（默认深色，chrome 可切浅色、画布仍深色，模拟器截图对照）；空闲 10 次 lsof 采样 0 socket、左手布局截图翻转（`humanLeftHand=0`）；仍无对比度/运行时离线抓包/VoiceOver/人工无笔/左手测试，Q05 未通过。

Q02 内部延迟探针（[报告](reports/ipad-input-latency.md)）：`--verify-input-latency` 100 条合成笔迹、6000 采样，`updateP95ms=0.01`、`recognizeP95ms=0.01`、`commitP95ms=0.17`；只测共享 CPU 路径，不含 UITouch/UIKit/SwiftUI/CA 绘制、真实触笔与切孔可见（`cutMeasured=0`），不是 Q02 验收。

Q01 大网格验证（[报告](reports/ipad-frame-rate-large.md)）：`--verify-frame-rate-large` 生成 100,000 面 UV 球 STL（渲染 99,750 面），60 秒合成相机旋转；真机 3601 次/60.0 FPS、P95 16.9 ms，模拟器 3465 次/57.8 FPS、P95 23.1 ms；真机单次达到数值目标，但不是真实手指旋转/完整 Q01，STL 导入仅探针路径。

帧时间验证（[帧率探针](reports/ipad-frame-rate.md)）：`--verify-frame-rate` 导入 524 面片英寸板并显示真实 3D 视口，约 120 Hz 合成相机 yaw 更新 3 秒，记录 `PlateView.draw` 中真实 MTKView 绘制时间戳；真机 181 次/3.00 s = 60.1 FPS，P50 16.7 ms、P95 16.9 ms（模拟器 180 次/3.00 s = 59.7 FPS、P95 18.5 ms），输出 `PASS frameRate ... smallModel=1`。这是 Q01 首轮小模型探针，不是 10 万面/60 秒/真实触摸的 Q01，也没有覆盖 Q02 输入延迟、Q04 长稳、Q05/Q06。

启动/打开验证（[启动/打开探针](reports/ipad-startup-open.md)）：`--verify-startup-probe` 在新进程从 `Rad3DApp.init` 计时到通用 A 小工程打开并验证，输出 `PASS startupProbe appInitSeconds=... openSeconds=... smallProject=1`；真机 0.16 s / 0.017 s，模拟器 0.71 s / 0.103 s（模拟器重装后另一次 3.11 s，冷启有波动）。不含 dyld/系统调度/首帧呈现；不是 100 MB 工程，也不是 Q05/Q06。

30 分钟长稳验证（[30 分钟长稳](reports/ipad-soak-30min.md)）：`--verify-soak`（`scripts/test-ipad-soak.sh <UDID> <TEAM> [SECONDS]`）在 12 实体场景前台连续 pushpull ±1；真机 1804.2 s/881 次无崩溃、最大自动保存 0.093 s、30 Undo/30 Redo 通过，输出 `PASS soak ... undo30=1 redo30=1`；但内存 113.7→149.7 MB 持续缓慢上升且未出现平台，不能作为内存无泄漏/完整 Q04 签收。复用后完整 30 分钟（`5C8B89C0…`）已补：881 edits 无崩溃、autoSave max 0.104 s、undo30/redo30 通过，resident 112.5→149.3 MB（+36.8）、phys_footprint 253.7 峰/198.2 结束、history 50 步/9.45 MB；仍不能称内存无泄漏，Instruments 待做。

视口复用（[报告](reports/ipad-viewport-reuse.md)）：`Viewport` 不再按每次提交 `.id` 重建，`PlateView.prepare` 仅首次建立管线/手势，后续 `loadMesh` 替换缓冲；真机常规套件通过（`frameRate` 182 次/60.3 FPS、`memoryProbe` 181 次/60.1 FPS）。5 分钟长稳：resident 112.4→120.5 MB、phys_footprint 峰值/结束 253.7/193.0 MB、history 50 步/9.45 MB；复用后完整 30 分钟已完成（5C8B89C0…，resident 112.5→149.3 MB，phys_footprint 253.7 峰/198.2 结束）；resident 慢增长未解决，详见 [视口复用报告](reports/ipad-viewport-reuse.md)。

长稳内存归因（[诊断](reports/ipad-soak-diagnostic.md)）：新增 `rad3d_history_stats` C ABI 与 `phys_footprint` 采样；5 分钟真机诊断显示 history 在 50 步/9.45 MB 封顶、phys_footprint 峰后回落至基线以下，resident 仍缓慢上升；30 分钟带诊断复跑与 Instruments 归因仍待办。

12 实体内存验证（[内存探针](reports/ipad-memory-12.md)）：`--verify-memory` 导入英寸板并做 11 次真实 copy 得 12 个实体（12×524 面），每步采样 `mach_task_basic_info.resident_size`，再跑 3 秒真实 MTKView draw 帧探针；真机基线 135.8→峰值 144.1 MB（+8.4 MB）、182 次/60.3 FPS/P95 22.4 ms，输出 `PASS memoryProbe ... smallMeshes=1`。不是 12 万面/60 秒/真实触摸的完整 Q04，也未覆盖 Q01/Q02/Q05/Q06。

STEP 导入验证（[B 首轮报告](reports/ipad-step-import-b.md)）：`--verify-step-import` 读取 Bundle 内 `inch-plate.step`（2×1×0.25 英寸），经 `rad3d_import_step` 转为 50.8×25.4×6.35 mm；自动复制、副本顶面 20×5 贯穿槽、隐藏原件、仅导出新体并回读为 1 个 7558.532 mm³ 实体，源文件字节不变；另读取 `inch-pair.step` 验证 2 个独立 body、体积和 10241.915 mm³；输出前缀 `PASS stepImport `。`geometry.step_import` 覆盖 C ABI 的单位、旧 revision/扩展名拒绝、双实体数量/体积/位置与保存重开。真实 Files picker/确认框、复杂第三方装配、人工 B 与独立 CAD 回读不在自动夹具内。

## 9. 迁移顺序与 Android 接入

依次按一条用户操作交付。每步保留可运行的 iPad，迁移结果等价后删掉对应旧实现。未迁移的模块继续沿用当前实现，紧急缺陷就地修复并留下可迁移样例。

| 顺序 | 工作与责任 | 完成条件 |
|---|---|---|
| M0 固定基线（已实现首轮） | QA 与 iPad 开发记录现有行为，补齐抬笔、误判、约束冲突样例。测改动到回归结果的时间 | 原始三个样例加六个回归样例能与现有 Swift 行为对照。明确差异、例外和误差范围 |
| M1 首个共享操作（已实现首轮） | 交互与核心开发建立无 UI 的 C++ 输入回放目标。先做选中直线的端点拖动、吸附、取消和一次撤销，iPad 通过桥接调用 | 桌面回放、Swift 对照、C ABI 提交及重开一致。当前只覆盖单个选中直线，其余情况回退旧路径；`--legacy-sketch-drag` 可强制旧路径 |
| M2 Android 最小验证（模拟器首轮已通过） | Android 开发用同一 CMake 源码构建交互库，接原生输入、JNI 批次、最小二维画布。并行验证 Android 端 OCCT 依赖、打包和一次真实文档提交 | **模拟器已完成**预览/提交/重开/撤销/取消/旧版本与合成触笔事件；**Android 触笔实机待验证**。区分输入、库加载、几何回读、取消与延迟。记录独有工作量 |
| M3 迁移共用工具（共享层已完成；iPad 默认接入，Android C ABI 探针通过） | 迁移选择、多选、端点传播、弧变径、笔迹识别、数值意图；提取通用命中与标注锚点 | 新增腰形槽无需新增设备事件分支（见 `--show-slot` 与 slot 共享生成器）；两端用同一 C ABI 几何用例和命令通过（Android 为原生探针；Android 全工具 UI、真机与跨端互读仍待后续）。见 [M3 完成报告](reports/m3-shared-interaction.md) |
| M4 扩展与收尾（共享层、自动互读与 iPad 真机自动验收已完成；完整移动验收未完成） | 三维选择 tap/最近 ID/面推拉投影进入共享层，GPU 渲染/手势仍留平台；新增双端 `.rad3d` C ABI 互读校验与回退证据 | 已达成：同一 C ABI 在 iPad/Android 完成新建、编辑、回存、重读与自由建模文件读/回存（自动脚本 A–G，见 [M4 报告](reports/m4-shared-picking-interop.md)）；iPad Air 11-inch (M4) 真机套件与真机互读通过（见 [真机报告](reports/ipad-m4-device-acceptance.md)）。**未达成**：Android 全工具 UI、人工 Apple Pencil 触控/手感、真机 Q01–Q06、60 FPS/P95 性能与长稳、UI 导入导出和跨端复杂工程互读；旧回退代码未删 |

**Android 仍有独立成本。** 原生触笔事件和取消、不同笔型与掌触、密度适配、JNI 生命周期、渲染、NDK 构建、文件系统、权限、发布与设备矩阵均须验证。无压感、无悬停、无专用按键时仍可画线、选择、拖动、编辑。系统只提供普通触摸时保持导航与数值入口，不把所有手指当笔。

2026-12-22 的 M2 首轮是 Android 15 arm64 模拟器验证：同一 `rad3d_interaction`、NDK 27/OCCT Android 构建、JNI 批次和最小 Java View 已通过，限制与数据见 [Android M2 报告](reports/m2-android.md)。实机读数、触笔手感、掌触、延迟分位数和跨端互读仍是未验收项；下一轮先在 Android 触笔设备上重跑同一操作，再考虑 M3 的跨端共用工具迁移。

2026-12-22 的 M3 第一阶段先完成共享命中/选择与测量锚点（[第一阶段报告](https://github.com/RadStudioTeam/Rad3D/blob/19f3eafd7a1445d7b79fe63677cf67551197cbfd/docs/reports/m3-shared-hit-selection.md)）；随后完成 M3 共享层迁移：`rad_motion_update_v1` 覆盖端点传播/成组平移/弧变径等拖动不变量，`rad_measure_edit_v1` 覆盖数值 reshape/dimension，`recognition.cpp` 覆盖笔迹识别与 tracker 并替换 Swift 算法，`rad_slot_profile_v1` 生成腰形槽并复用现有选择/测量/运动/数值路径。主机 6 个 interaction CTest、macOS 33 个 CTest、iPad 模拟器全套和 Android 模拟器 M3 探针均通过。**M3 交付时 Android 交互 UI 仍是 M2 最小直线草图，未接入上述全部工具；Android 实体触笔、iPad 真机复测和跨端互读当时未验收（iPad 真机自动验收与 C ABI 互读随后在 M4 补做，见 [M4 报告](reports/m4-shared-picking-interop.md) 与 [真机报告](reports/ipad-m4-device-acceptance.md)）。** 详细范围、证据和未覆盖项见 [M3 完成报告](reports/m3-shared-interaction.md)。

2026-12-22 的 M4 收尾完成共享三维选择和面推拉 intent（`rad_selection3d_tap_v1`/`rad_pick3d_nearest_v1`/`rad_face_drag_*`），并用 `test-interop.sh` 完成 iPad 与 Android 的 `.rad3d` 新建、板件编辑、回存、互读及自由建模文件读/回存（A–G 步骤，详见 [M4 报告](reports/m4-shared-picking-interop.md)）。另加 `interaction_bench` 主机共享数学微基准（量级基线，不能替代真机性能）。**iPad Air 11-inch (M4) / iPadOS 27.2.1 真机**已重建/安装 Debug 版并通过 kernel、pick、reopen、ui-flow 全套自动检查（`pushPull=ok`、`projection=true`）及真机互读新建/编辑/核验/回存，Android 模拟器验证了真机回存文件；详见 [真机验收报告](reports/ipad-m4-device-acceptance.md)。当前主机 interaction CTest **7/7**、macOS CTest **34/34**，iPad 模拟器全套、Android 模拟器 `PASS m4 solid3d=1` 和互读脚本通过。**M4 的产品级移动验收尚未完成**：没有人工 Apple Pencil 触控/手感、Android 实体触笔、真机性能 P95/长稳或 Q06；Android UI 仍是最小直线画布；互读是 C ABI/文件格式级别，不是 Android UI 导入导出。不要把真机自动验收当作 M4 全量验收。

**估时依据。** M0、M1、M2 分别记录实现工时、平台调试工时、最小失败样例到通过的耗时、每次改动涉及的平台文件、共享用例通过率和真人误操作次数。按相同用例量比较两个平台。完成 Android 的第一次真实提交与重开后，再分开估算共享工具迁移、Android 独有工作和真机调校。不要用提交数量或重复利用代码比例直接换算日历工期。
