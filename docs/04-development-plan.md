# Rad3D 开发执行计划

[下一轮与长期规划](#移动端交付与长期发展) · [永久免费的范围](vision.md) · [English roadmap](#long-term-roadmap)

[移动端完成度复核与下一阶段交付计划](07-mobile-delivery-plan.md) · 优先完成 iPad 人工建模、文件交付和恢复验收，同步规划 Android 真实工程编辑。

[产品需求](01-product.md) · [技术架构](02-architecture.md) · [原始里程碑与样件](03-roadmap.md)

本表按现有代码重新排期，作为后续迭代的进度记录。原路线图保留初始估算。角色 G 负责几何和数据，V 负责视口和交互，A、I 分别负责 Android 与 iPad，QA 负责验收。角色可兼任。以下为工程工作量估算，单位人周，不含商店审核、设备采购及访谈等待。每阶段结束用实测替换估算。

## 设计待办

- [x] **A2 全套 144 枚图标设计定稿。** 已合入 038 偏移面、039 分割、051 对齐、066 重合、082 间距的精修稿。以[完整图册](references/a2-144/README.md)为准，原 24 枚稿件保留作历史参考。
- [ ] **将 A2 图标接入应用。** 对照[现有图标清单](reports/rad3d-icon-inventory.csv)核对按钮用途、拆分矢量资产，先接入 iPad，再核对跨端对应项。标有「+」的扩展建议单独评估。
  - 一级工具栏图标统一为 **20 pt**，保留 44 × 44 pt 按钮、工具栏外侧的 13 pt 两字以内短标题（可带 10 pt 状态副行）、二级菜单三角、无障碍标签和现有交互。同步更新 SketchStyle 与样式规范。浮动按钮及二级菜单尺寸不随本项调整。
  - 运行 `python3 scripts/check-sketch-style.py` 和 `scripts/test-ipad.sh`，用模拟器截图核对常态、选中反白、禁用态及五枚精修图标的辨识度，检查图标、文字与菜单三角是否重叠。

## 当前基线

2026-12-21 起优先推进 [iPad 0.1 专项计划](05-ipad-plan.md)。下文 Windows 版本号仅用于追溯开发基线，产品状态以 [STATUS](../STATUS.md) 为准。

| 范围 | 状态及证据 | 尚未覆盖 |
|---|---|---|
| Windows 工具链、OCCT、OpenGL | 已有原型，[M0 报告](reports/m0-windows.md) | 真机工具链、可复现发布构建 |
| 创建、选择、布尔、修饰、阵列、撤销 | Windows 可用，geometry.modeling、geometry.tools、viewer.windows | 手势、布尔/保存后台化、复杂形状回归 |
| 草图约束、多轮廓、合并与贯穿 | Windows 0.0.7 可用，geometry.constraints/constraints_r17/constraints_io、geometry.regions、geometry.s3、viewer.windows；[S3 报告](reports/s3-windows.md)、[S6 报告](reports/s6-windows.md) | 大草图性能、更多约束/锚定、移动端 |
| 特征历史、参数重建与稳定引用 | Windows 0.0.8 可用，geometry.features/features_io/features_projects、viewer.windows；[S7 报告](reports/s7-windows.md) | 特征删除/重排/抑制、布尔/基元特征化、Shell 面引用、大历史性能、移动端 |
| 放样、扫掠与高级成型 | Windows 0.0.9 可用，geometry.advanced、viewer.windows；[S8 报告](reports/s8-windows.md) | 多截面/多路径、扭转控制、自交检测、后台异步预览、作为参数特征、移动端 |
| 对象颜色/材质与 3MF | Windows 0.0.9 可用，geometry.appearance_io、geometry.threemf、viewer.windows；[S8 报告](reports/s8-windows.md) | 3MF 缩略图/压缩、第三方切片器实测、贴图/PBR、STEP 颜色、移动端 |
| 工程缩略图 | Windows 0.1.0 可用，geometry.projects、viewer.windows（240×160 BMP sidecar、复制/重命名/回收站/恢复携带、项目页预览）；[S9 阶段报告](reports/s9-prelim.md) | 可见桌面人工点验、GDI 压力/泄漏、恢复候选缩略图、移动端 |
| 受限插件 API 原型 | Windows 0.1.0 开发环境原型，geometry.plugins 696 项断言、示例支架插件 DLL；[插件 README](../plugins/example/README.md) | 安全沙箱/签名/商店/UI 入口/插件间依赖、崩溃隔离、移动端 |
| 中英文国际化 | Windows 1.0.0 完成：588 唯一 UI 键/600 条目、core i18n 234 项、viewer.i18n 20 项（8 状态/113 控件/0 残留）、中文 smoke 238 回归；[S9 报告](reports/s9-windows.md) | 运行时即时切换、繁体/其他语言、逐屏英文布局人工走查、旧数据/底层英文诊断本地化 |
| 1.0.0 发布工程 | Windows x64：1.0.0 版本同步、CHANGELOG/发布说明、便携 zip（OCCT 运行库+示例插件+样例+文档）、SHA256；[发布说明](releases/1.0.0.md) | Android/iPad 双端 1.0、许可证/签名/安装器评审、移动端性能与分发 |
| 项目列表、自动保存与恢复 | Windows 0.0.5/0.1.0 可用，geometry.s4、geometry.projects、geometry.recovery、viewer.windows；[S4 报告](reports/s4-windows.md)、[S9 阶段报告](reports/s9-prelim.md)（缩略图） | 清空回收站、异步保存、多实例并发、移动端 |
| 历史预算、异步预览、精确测量与隔离 | Windows 0.0.6 可用，geometry.s5、geometry.preview、viewer.windows；[S5 报告](reports/s5-windows.md) | 更多测量对象、可抢占/多工作线程调度、性能基线、移动端 |
| 工程、STEP、STL、3MF | Windows 可用，[文件报告](reports/windows-files.md)、[S3 报告](reports/s3-windows.md)、[S6 报告](reports/s6-windows.md)、[S7 报告](reports/s7-windows.md)、[S8 报告](reports/s8-windows.md)；v1–v6 只读入另存，v7 保存 11 种约束、特征历史、基础快照、bodies 颜色/材质、稳定边引用；受保护保存、`.bak` 与恢复候选；3MF 可见体+颜色/材质，STORE-only 子集 | 工程缩略图、异步保存、独立切片器安装实测、真实磁盘配额与多实例故障注入 |
| 移动产品及验证 | 未验收 | 用户访谈、双端真机、性能、许可、分发 |

已有 Windows 功能只计入对应平台。M0 至 M4 的双端验收仍执行原路线图的要求。

## S1 · 从平面轮廓生成实体

状态：Windows x64 **1.0.0 发布完成**（S9 阶段 A + B：R20 缩略图、R21 中英文界面/受限插件原型、1.0.0 发布工程）。全量 CTest 28/28、中文/英文窗口验证通过。**Android/iPad 无构建与真机环境，未验证、未发布，双端 1.0 未达成**；第三方切片器实测、许可证/签名/安装器人工评审等见 [1.0.0 发布说明](releases/1.0.0.md) 与 [S9 最终报告](reports/s9-windows.md)。

1. G 建立局部平面和精确单轮廓，支持矩形、圆、直线链和三点弧；拒绝退化、开口、自交。
2. V 接入基准面、实体平面、点击定位、坐标输入、吸附与视口反馈。
3. G/V 实现有符号拉伸、切除、绕局部轴旋转及提交前预览。确认一次入栈，取消或失败不写文档。
4. QA 验证尺寸体积、非法轮廓、鼠标操作、撤销和工程重开。Windows x64 Release 全量测试后更新本页。

S1 以生成可继续编辑的精确实体为交付边界。独立可保存的二维草图和联动参数在 S2、S3 及 S10 交付。

## 从原型到 1.0

| 阶段 / 估算 | 前置与责任 | 交付范围 | 放行条件 |
|---|---|---|---|
| S1 · 2–4 | Windows 基线，G/V | R04、R06、R07 单轮廓成型 | 上述四项通过 |
| S2 · 已验收（原估 3–5） | S1，G/V | R04、R11、R13、R14 独立草图对象、编辑、删除、局部坐标基、格式迁移 | 旧工程只读入不覆盖；新工程重开仍可改图元，撤销不串对象 |
| S3 · 4–7 | S2，G/V | R05–R07 重合、水平、竖直、固定长度、冲突诊断、内孔多区域、合并和贯穿 | 同心环、多岛、相切冲突、开口定位；从空白完成样件 A |
| P1 · 3–6 | 立即并行，A/I/G | 补齐 M0/M1，6 人访谈、Android NDK、Xcode、C ABI、ARM64 内核及依赖清单 | 每端真机运行 A，读入英寸样件 B，记录设备、工具链、授权风险 |
| P2 · 5–9 | P1，V/A/I | R02、R03、Q01、Q02，独立场景、网格缓存、拾取、Metal/Vulkan 选型、触笔和无笔导航 | 10 万三角形场景、遮挡与屏幕旋转、手势中断对照测试；锁定后端 |
| S4 · 3–5 | S2，G/QA | R01、R14、Q04 自动保存、备份、项目列表、回收站、版本迁移 | 5 秒内启动保存，样件 C，模拟磁盘满、强杀、坏包、并发旧版本写入 |
| S5 · 3–6 | S3，G/V | R08–R12 历史内存预算、异步预览、逻辑取消、两点与平行面测量、对象隔离 | 快速拖动、切换文档和撤销不应用过期结果；几何失败保留原件 |
| S6 · 2–4 | S3/S4，G/QA | R15、R16、Q03 STEP 单位和部分失败报告、网格闭合检查、导出预估 | A/B 经独立 CAD 和切片器复查，单位、尺寸和实体数满足 PRD |
| S7 · 7–12 | P2/S3–S6，A/I/V | 0.5 Alpha 双端接入 R01–R16，尺寸键盘、手势、文件服务和离线操作 | 两端公开界面完成 A/B/C 与双向互读，4 人试用后冻结功能 |
| S8 · 4–7 | S7，QA/全员 | 0.5 Beta，Q01–Q06 四档设备、30 分钟稳定性、可达性、隐私、10 人试用 | 按 PRD 逐项记录 P95；每端至少 4/5 人限时完成任务，无数据损坏和尺寸错误 |
| S9 · 2–4 | S8，A/I/G | 开源及 0.5 发布，依赖和许可证复核、替换 OCCT 重建演练、签名、教程、回退 | 独立环境复现、发布包全量回归、支持矩阵和各渠道审核记录齐备 |
| S10 · 10–18 | S9，G/V | R17–R18 完整约束、依赖图、稳定引用、上游尺寸重建 | A 改尺寸成功，面分裂合并、多解和删除宿主均不静默错选 |
| S11 · 6–10 | S9，G/V | R19–R20 放样、扫掠、材质、缩略图、3MF | 方向与断路径用例通过，独立切片器验证 |
| S12 · 4–8 | S10/S11，全员 | R21 中英文、受限开发扩展、1.0 迁移及发布 | 旧工程可回退，扩展示例可复现，重新执行 S8/S9；高风险功能留实验版 |

## 迭代规则

- 每轮记录变更、实测结果、遗留限制及下一项。合并前执行核心测试，涉及窗口时启用 RAD3D_VIEWER_TEST。样件保存在构建目录，回归输入应可由源码重建。
- 若无 macOS、签名或真机，标明具体缺项并继续共享核心工作；不能以模拟器或桌面性能替代真机数据。并行任务表示依赖允许，不代表已分配人员。
- 工程丢失、错误单位、静默替换实体、可复现崩溃阻断发布。几何异常先保留样件与命令序列，再修复并全量复验。版本号和工期在 P1、S7、S9 后重估。
- 1.0 后按反馈评估装配、工程图、云协作、AI 和插件分发，不计入首版承诺。

## 执行记录

- S1 开始前：现有七项 CTest 覆盖基础几何、文件、工具及视口；待新增草图核心与窗口验收。
- S1 完成：Windows x64 Release，OCCT 8.0.2。开启 RAD3D_VIEWER_TEST 后 CTest 8/8 通过，最后一次运行 10.93 秒。新版窗口从 Rad3D.cmd 启动并响应。旧窗口占用旧文件，改用 app/0.0.2/Release 目录并保留原进程。
- [核心测试](../tests/sketch.cpp) 通过三基准面、反向拉伸、圆弧加直线、90° 与 360° 旋转、切孔撤销及 .rad3d 回读。开口、退化、蝴蝶形自交和跨轴样件均被拒绝。
- [窗口测试](../apps/windows/sketch.cpp) 从空工程点击生成 80 × 50 mm 矩形，预览并确认 6 mm 拉伸。再从顶面按坐标输入半径 5 mm 圆，向下切 10 mm。体积符合 24000 − 150π mm³，撤销恢复。另验证返回草图、取消旋转、拒绝开口及圆弧闭合。已修正相机水平对齐与预览网格穿透。
- CTest 日志（本地产物 `build/windows-x64/Testing/Temporary/LastTest.log`） · 矩形（本地产物 `build/windows-x64/profile.png`） · 切孔（本地产物 `build/windows-x64/sketch-cut.png`） · 旋转体（本地产物 `build/windows-x64/sketch-revolve.png`）。这些本地构建产物会在复测时覆盖。
- 限制：当前草图是单次成型的临时输入，只存最终实体。吸附为 1 mm 网格、已画端点和直线中点；成型前检查几何，尚无冲突定位和完整约束求解。切除为定深，需自行输入足够的距离。未验收移动平台、第三方 CAD 或用户试用。

## S2 · 独立草图与 v2 工程（Windows 0.0.3 已完成）

- 独立 S 编号、局部平面、几何与显隐状态纳入文档快照。新建、复制、重命名、显隐、删除和编辑可单步撤销。成型与隐藏源草图一次提交。删除宿主实体后局部平面仍有效。
- 工程 v2 的清单加入 nextSketchId、sketches、requiredFeatures。sketches/<id>.json 保存原点、法向、右向和轮廓；空轮廓用 null，断开的边记录 restart，圆弧记录 through。拒绝未知必需特性、缺件和无效数据。
- [核心测试](../tests/sketch_objects.cpp) 验证 v1 空工程及[网格、布尔样件](../tests/fixtures/v1)另存迁移，原件字节不变，几何体积或三角形数一致。覆盖空草图、断开线链、圆弧、删除宿主、重做分支及坏包。
- 窗口测试（本地产物 `build/windows-x64/viewer.log`） 验证从列表重入、修改半径 12 → 17.5 mm、圆心 U 改为 4 mm、重开、取消、删除最后一个图元、矩形调长和删边。已检查图元高亮（本地产物 `build/windows-x64/element-edit.png`）及修改后的工程（本地产物 `build/windows-x64/修改尺寸.rad3d`）内部 ZIP 和 JSON。
- Windows x64 Release 编译成功，全量 CTest（本地产物 `build/windows-x64/Testing/Temporary/LastTest.log`） 9/9 通过，耗时 16.98 秒。启动器打开 0.0.3 窗口并确认响应。回归使用隐藏原生视口及程序化输入，未手动遍历系统文件对话框。测试输出会随复测覆盖。
- 限制：单轮廓成型，断口可保存但不能直接成型。编辑草图不重算已有实体，尺寸编辑尚未引入约束求解。v1 打开后需另存，v2 不向旧应用兼容。P1 移动端仍待验证。

## S3 · 几何约束、多轮廓与贯穿（Windows 0.0.4 已完成）

- G 实现重合、水平、竖直、固定长度约束：用顶点变量、KKT/阻尼 Gauss-Newton 和线搜索求解；拖动顶点优先跟位并最小调整其余几何，欠约束保留自由度。重复约束返回 Duplicate，冲突或退化返回 Conflict 并完整回滚且不消耗 id；开口链首尾重合封口后吸收为闭合拓扑。删除图元时清理引用该轮廓的约束并重映射轮廓索引。[核心测试](../tests/constraints.cpp) 293 项断言通过。
- G 实现多轮廓区域识别：支持圆、直线链、三点圆弧及混合；对开口、退化、自交、跨轮廓重叠/接触定位到轮廓和边；按包含层级生成外边界与直接内孔，覆盖同心环、多个分离区域、孔内多岛及四层嵌套；面积由 Green 公式解析计算（含优/劣弧）。[核心测试](../tests/regions.cpp) 155 项断言通过。
- G/V 接入“新增轮廓”“图元与约束”“封闭区域”多选列表与六种成型动作：可添加/删除约束、查看冲突/重复的中文定位、拖动顶点实时保持约束；区域列表默认全选并支持 Ctrl/Shift 选择不相交区域；多区域一次拉伸为一个多实体 Body。拉伸合并与隐藏源草图同事务；贯穿按目标沿法向的投影范围加余量计算，支持 −法向默认、勾选反向、底面反向、草图面穿过目标时两侧覆盖，以及未相交/方向错误的回滚。
- 工程升级到 v3：`sketches/<id>.json` 保存 `profiles` 与 `constraints`，读取 v1/v2 并保留原文件；应用打开旧版后要求另存。[v2 夹具](../tests/fixtures/v2) 与核心回归覆盖 v1/v2 迁移，窗口回归验证 v3 重开与继续约束编辑。
- QA 从空白工程完成 PRD 样件 A：80 × 50 × 6 mm 板 → 顶面圆心 (40,25) r=5 贯穿切除 → 四条 6 mm 竖边 3 mm 圆角。最终 1 个有效实体、包围盒 80 × 50 × 6 mm、体积 **23482.4071053 mm³**（解析基准 6×[4000−(4−π)×9−25π]）；保存重开一致；STEP 回读尺寸/体积达标；精细 STL 回读 524 个三角形。见样件 A 完成图（本地产物 `build/windows-x64/s3-sample-a.png`）、贯穿预览（本地产物 `build/windows-x64/s3-through.png`）、双内孔预览（本地产物 `build/windows-x64/s3-multi-hole.png`）。
- Windows x64 Release 全量编译成功且无警告。启用 `RAD3D_VIEWER_TEST` 后 CTest **12/12 通过，24.15 秒**（日志（本地产物 `build/windows-x64/ctest-0.0.4.txt`））；其中 `geometry.s3` 33 项、`viewer.windows` 112 项 PASS。经 [Rad3D.cmd](../Rad3D.cmd) 启动 0.0.4 窗口并确认标题、响应与正常关闭。完整证据、复现命令和已知限制见 [S3 Windows 验证报告](reports/s3-windows.md)。
- 限制：约束采用会话内索引引用，删除某轮廓的边会移除该轮廓上的约束；稳定引用/依赖图/重建归 S10。区域通过列表选择，尚未支持视口内点选高亮；多不相交区域拉伸成一个多实体 Body。首尾 Coincident 封口后不保留该条约束；固定长度仅支持直线段。贯穿为一次性切除，不保留特征历史。自动窗口测试不手动操作系统文件对话框；STL 闭合/切片器复核留待 S6，P1 移动端仍待验证。

## S4 · 自动保存、恢复与项目列表（Windows 0.0.5 已完成）

- G 将文档升级为 v4：Document 持有唯一 documentId 与单调 revision（提交/撤销/重做 +1）；`files::save` 在目标锁内校验期望 revision/documentId，支持 `mustNotExist`、同目录临时包原子替换、`.bak` 上一有效版本与明确的过期/损坏拒绝；`files::inspect`/`open` 支持 v1–v4，v1/v2/v3 读取后另存 v4 且原件字节不变。[S4 核心测试](../tests/s4.cpp) 28 项、[迁移回归](../tests/sketch_objects.cpp)通过。
- G 实现本地项目库 [projects.cpp](../core/storage/projects.cpp)：根目录工程列表、名称规范化与同名冲突、create/copy 独立身份、rename（`.bak` 跟随）、recycle/restore（trash + JSON sidecar）、损坏主文件回退有效 `.bak` 且不写原件；[核心测试](../tests/projects.cpp) 220 项通过。
- G 实现恢复存储 [recovery.cpp](../core/storage/recovery.cpp)：自动保存快照、sidecar、上一快照 `.bak`、list/load 回退、discard；[核心测试](../tests/recovery.cpp) 173 项通过，包含通过 `CreateProcessW` 启动自身子进程、写入 rev1/rev2 快照后 `TerminateProcess(...,77)` 的真实强杀恢复。
- V 增加项目页（`P` 或“文件 → 项目列表…”）：活动工程、回收站、恢复候选三列表；新建、打开、复制、重命名、移入回收站、恢复、刷新、恢复另存、打开上次手动版本、放弃恢复。自动保存由首次脏后 1 秒到期、200 ms 定时器轮询；窗口实测从首次脏到快照落盘 **1188 ms**，显示“有未保存的更改 / 正在自动保存 / 已自动保存（尚未写入工程文件） / 自动保存失败 / 保存中 / 保存失败 / 已保存”。手动保存失败与自动保存失败均给出明确状态且保留上一有效文件/修订。
- QA 验证：CTest **15/15 通过，35.45 秒**（日志（本地产物 `build/windows-x64/ctest-0.0.5.txt`））；`viewer.windows` 144 项 PASS，覆盖项目页全流程、复制/重命名/回收站/恢复、同名冲突、损坏工程备份载入为未命名副本且原件不变、旧写入拒绝并保留新盘上字节、写失败与重试、恢复候选另存后 STEP/STL 回读、自动保存失败提示；打开 S3 样件 A 后 1000 mm 大圆角被拒且模型/revision/撤销栈不变。经 [Rad3D.cmd](../Rad3D.cmd) 启动 0.0.5 窗口并确认标题、响应与正常关闭。完整矩阵与限制见 [S4 Windows 验证报告](reports/s4-windows.md)。
- 限制：项目页是左栏模式页而非启动首页；保存/自动保存仍同步在主线程；磁盘不足以阻塞备份路径/恢复根模拟，未耗尽真实配额；真实强杀子进程使用盒样件，样件 A 的失败回滚、自动保存、恢复与导出为分项组合验证；无缩略图/清空回收站/多实例并发；P1 移动端待验证。

## S5 · 历史预算、异步预览、精确测量与对象隔离（Windows 0.0.6 已完成）

- G 为撤销历史增加步数与字节双预算：`Solid::estimatedBytes()` 按拓扑/三角形数量给出保守估算，`Document` 记录每个快照估算值；默认 **50 步、128 MiB**，可 `setHistoryBudget()`；超出时从最旧快照裁剪并至少保留一步撤销/重做；新分支清空 redo 时同步扣减，undo/redo 后重新裁剪。[S5 核心测试](../tests/s5.cpp) 17 项通过；既有工具/布尔/草图/S3/S4 回归保持通过。
- G 新增 [execution.hpp](../core/include/rad3d/execution.hpp) 与 [preview_job.cpp](../core/execution/preview_job.cpp)：单后台工作线程、latest-wins 请求合并、`stop_token` 逻辑取消、过期/取消结果丢弃、`poll()` 一次消费、异常转错误、析构 join；[并发测试](../tests/preview.cpp) **133 项 PASS**，含真实多线程压力与 300 次提交。
- V 将工具预览与草图成型预览移至后台计算，结果经 `WM_TIMER 903` 回到 UI 线程；计算期间显示“正在计算预览…”，确认/返回与草图输入禁用，取消始终可用。发布前校验 sequence 与 `doc.revision()`：旧请求、旧修订结果丢弃；工具参数 `EN_CHANGE` 立即取消在途计算，不等 120 ms 防抖；取消/Esc、切换工具、关闭/重载草图或工程会取消在途工作；自动保存在预览在途时延后。窗口新增延迟注入用例验证 pending、最新请求获胜、旧修订丢弃、取消与延后自动保存。
- V 增加测量模式（`D` 或顶部“测量 D”）：两个可见精确实体顶点的空间距离、两平面平行距离（非平行保留面 A 并提示）、2/3/4 位显示精度（只改显示）、`mm` 单位与选中对象/坐标/法向详情、视口叠加标记；闭合圆边拾取显示**圆直径**（r=5 实测 10.000 mm），其他边继续显示边长。实测两点 20 mm、两顶面 4 mm。
- V 对象列表新增“隔离 / 隐藏 / 删除”三按钮：隔离所选实体或草图仅保留它可见，整次变更一步撤销；同一对象按钮变为“还原显示”，再次点击恢复隔离前集合；核心与窗口测试覆盖实体/草图隔离、还原、无效 ID、空可见列表与 undo/redo。
- QA 验证：CTest **17/17 通过，40.68 秒**（日志（本地产物 `build/windows-x64/ctest-0.0.6.txt`））；`viewer.windows` **174 项 PASS**（其中 S5 原生窗口断言 30 项）；`geometry.s5` 17 项、`geometry.preview` 133 项；S3 样件 A 保存/回滚、S4 项目页/恢复/损坏备份、v1–v3 迁移等既有回归保持通过。经 [Rad3D.cmd](../Rad3D.cmd) 启动 0.0.6 窗口并确认标题、响应与正常关闭。完整矩阵与限制见 [S5 Windows 验证报告](reports/s5-windows.md)。
- 限制：异步仅覆盖工具/草图预览，布尔执行、保存/自动保存、导入与测量仍同步；OCCT 内核调用不可抢占，逻辑取消阻止结果发布但需等当前内核调用返回；历史字节为保守估算且全在内存；测量仅顶点两点距离、平行面距离与闭合圆边直径等，未含角度/体积/参考网格；隔离仅单对象且无独立隔离模式/多选；未做真实 GUI 延迟与 Q01/Q02 性能基线；P1 移动端待验证。

## S6 · R17 约束扩展、剩余自由度与 v5 工程（Windows 0.0.7 已完成）

- G 扩展 `ConstraintKind` 至 11 种：新增 Parallel、Perpendicular、EqualLength、Concentric、Tangent、Angle、Radius；`Constraint.edgeB` 保存第二对象引用，`value` 对 Radius 为 mm、Angle 为度。为圆轮廓增加半径变量（2×顶点 + 圆数），解析雅可比求解新约束的初始投影、拖动/尺寸保持与失败回滚；update/erase/validate 支持全部新引用组合。[constraints_r17 核心测试](../tests/constraints_r17.cpp) **730 项 PASS**；既有 [constraints 测试](../tests/constraints.cpp) 293 项无回归。
- G 实现 `constraints::analyze()`：中心差分 Jacobian + 列均衡完全主元消元求秩，返回 variables/equations/rank/remainingDof/overConstrained/violated。约束全为平移不变，非空草图最小 DOF=2；一致但冗余（rank<equations）与残差违反均标 overConstrained。UI 标题持续显示“剩余自由度”与未满足约束 id。
- V 重排“图元与约束”面板：单对象（水平/竖直/固定长度/半径）、两点（重合）、双对象（平行/垂直/等长/角度/相切/同心）按钮；右侧输入框提供角度(°)或半径(mm)。双对象按提示点击两次；相切支持线-圆与两圆外切并自动规范化引用；圆上误用直线约束被拒并反馈。窗口新增 15 项 R17 断言（平行、垂直、等长、角度 90°、半径 10→12、同心、线-圆相切、DOF、列表、非法选择与返回）。
- G 工程格式升级为 **v5**：11 种约束完整 JSON 往返（kind/contour/contourB/edge/edgeB/value）；新 kind 仅允许 schema≥5，字段严格校验；v1–v4 保持可读、原件字节不变，项目库 `copy` 产出独立 v5，应用打开旧版走 legacy 提示并另存。新增 [v4 夹具](../tests/fixtures/v4)（sample-a/constrained）与 [constraints_io 测试](../tests/constraints_io.cpp) **100 项 PASS**；[projects 测试](../tests/projects.cpp) 229 项 PASS（含 v4 Library 迁移）。
- QA 验证：CTest **19/19 通过，41.71 秒**（日志（本地产物 `build/windows-x64/ctest-0.0.7.txt`））；`viewer.windows` **189 项 PASS**（S5 的 174 项全部回归 + R17 的 15 项）；`geometry.constraints` 293、`constraints_r17` 730、`constraints_io` 100、`projects` 229、`recovery` 173、`s5` 17、`preview` 133 全部通过。经 [Rad3D.cmd](../Rad3D.cmd) 启动 0.0.7 窗口并确认标题、响应与正常关闭。完整矩阵与限制见 [S6 Windows 验证报告](reports/s6-windows.md)。
- 限制：Radius 仅完整圆轮廓（不含三点弧）；Tangent 线-圆取无限支撑线距离、圆-圆仅外切；Angle 为无向 0–180°、弧度残差；约束引用仍是会话内索引，删除边直接移除受影响约束；无稳定命名/特征历史；无大草图性能基线；v5 旧应用不兼容；legacy 文件对话框路径未逐一窗口测试；P1 移动端待验证。

## S7 · R18 特征历史、参数重建与断引用重选（Windows 0.0.8 已完成）

- G 新增 [features.hpp](../core/include/rad3d/features.hpp) 与 Document 特征接口：`applySketchFeature` 记录新建/合并/定深切除/贯穿切除（Extrude/RevolveU/V）；`applyToolFeature` 记录 9 种工具；首个特征前捕获 base 快照，重放校验草图/结果体/数组 id；`updateFeature`/`rebuildFeatureHistory` 成功提交一个 undo 步，失败保留当前模型/revision 并把失败特征标 `broken`、写入错误；Snapshot 携带 FeatureHistory，undo/redo 完整恢复特征状态。
- G 稳定引用：`Solid::edgeFingerprint` + `captureEdgeReferences` 保存边中点/长度/起终点/直线标志；Fillet/Chamfer 重放按支撑线（直线，方向平行且参考点至候选线 ≤0.05 mm）或中点/长度（圆弧，≤0.05 mm）重映射；丢失/歧义明确失败。圆角半径/倒角距离可重放；竖直棱在上游拉伸高度改变后仍成功匹配；圆弧引用另行覆盖。[features 核心测试](../tests/features.cpp) **242 条 PASS**（241 checks 汇总）。
- G 格式升级 **v6**：v6 manifest 增加 `featureHistory`（base 元数据 + `feature-base/` 归档几何、特征列表、ToolParams、edgeRefs、broken/error、detached/needsRebuild、nextFeatureId）；v1–v5 只读迁移，v5 夹具回归；损坏/坏字段/未来 schema 拒绝且原文件不变。[features_io 测试](../tests/features_io.cpp) **363 项 PASS**；项目库复制保留特征历史并生成新身份/revision 0，副本独立重建不影响源工程（[features_projects 测试](../tests/features_projects.cpp) 5 项）。
- V 新增特征页（`E` 或“文件 → 特征历史…”）：列出特征/状态、基础快照；SketchForm 编辑拉伸距离/旋转角度，Fillet/Chamfer/Shell 编辑半径/距离/壁厚；应用参数并重建、重试重建；失败保留旧模型并显示原因；视口点击目标体/边缓存后“重选引用并重建”（圆角/倒角边引用与合并/切除目标）；成功/失败/待重建/分离状态反馈。草图 Apply 与工具 Apply 改为记录特征；直接建模按规则分离历史。
- QA 验证：CTest **22/22 通过，44.75 秒**（日志（本地产物 `build/windows-x64/ctest-0.0.8.txt`））；`viewer.windows` **202 项 PASS**（既有 189 项全部回归 + R18 的 13 项）；`geometry.features` 242、`features_io` 363、`features_projects` 5，其余 18 项全部通过。经 [Rad3D.cmd](../Rad3D.cmd) 启动 0.0.8 窗口并确认标题、响应与正常关闭。完整矩阵与限制见 [S7 Windows 验证报告](reports/s7-windows.md)。
- 限制：只覆盖 SketchForm 与 ToolApply 自动记录；直接布尔/基元添加/直接阵列等会分离历史；仅 Fillet/Chamfer 有稳定边引用（Shell 面引用、特征删除/重排/抑制未实现）；参数编辑限于拉伸/旋转、圆角/倒角/抽壳数值；重选限于边引用与 merge/cut 目标；未做大历史/大模型性能与移动端验证；v6 旧应用不兼容。

## S8 · R19 放样/扫掠与 R20 颜色/材质/3MF（Windows 0.0.9 核心已完成；缩略图顺延）

- G 新增 [advanced.hpp](../core/include/rad3d/advanced.hpp) / [advanced.cpp](../core/geometry/advanced.cpp)：`loft` 采用 `ThruSections`（ruled、兼容检查、单实体/正体积/包围盒校验），支持 circle–circle 与同边数闭合链–链（直线/圆弧、斜置、反向法向、垂直异面、旋转/反向对齐），共面/同心→Orientation、不同边数/多轮廓/内孔/自交→InvalidSection/EmptySketch；`sweep` 采用 `MakePipeShell` 固定副法向+RightCorner，截面刚体变换至路径起点垂直初切向，支持直线/折线/圆弧/闭合路径/偏心截面；路径 restart 优先返回 `PathDiscontinuous` 并给出 1-based `edge`（chain[i].restart→i+1），空/多轮廓/零长/共线弧→InvalidPath/EmptySketch；内核失败→KernelFailure。限制：重度自重叠闭合扫掠未独立检测（OCCT 可返回有效正体积），相交/共边垂直截面可能 KernelFailure，不规则截面点对应为启发式。[advanced 测试](../tests/advanced.cpp) **453 项 PASS**。
- V 新增放样/扫掠页（`L` 或文件菜单）：选择两种模式与两个已保存草图；同步“预览成型”在视口展示候选体与体积/包围盒，失败在反馈区定位“第 N 段边处断开”等且工程不变、应用禁用；“应用为新体”经 `Document::add` 写入、置脏并在工作区选中。挂接 `main.cpp` 键盘/命令/footer/关闭路由与 `files.cpp` 菜单；原生窗口 R19 8 项断言（放样体积 2333.333、扫掠体积 251.327、断开路径第 2 段、应用/返回）。限制：结果为直接实体，不记录为参数特征；若已有特征历史，应用会按 R18 规则分离；未复用后台异步预览。
- G Body 增加 `color`/`material` 与 `Document::setAppearance`（#RRGGBB 规范大写、材质 trim 后 1–64 UTF-8 字节且无控制符；无效拒绝，相同 no-op）；undo/redo、隔离/显隐/改名不分离特征历史，重建保留 live 元数据、base 保留捕获时元数据，项目库复制保留新身份。`Solid::meshTriangles` 支持精确体精细网格与参考网格三角读取。V 新增“对象外观”页（`C` 或文件菜单）：9 色/8 材质预设 + 自定义 hex/UTF-8 材质、应用/反馈/返回；视口按体色显示（非活动色与灰混合以区分），网格同样着色。限制：单基础色+单材质名，无贴图/PBR/透明/批量多选；导入 STEP 颜色仍不保留。
- G 新增 [threemf.hpp](../core/include/rad3d/threemf.hpp) / [threemf.cpp](../core/exchange/threemf.cpp)：`write3mf` 输出 STORE ZIP/OPC（Content_Types/rels/3dmodel.model），3MF Core 2015/02、unit=millimeter、basematerials 每对象一条（材质名+`#RRGGBBFF`）、对象含名称/pid/pindex、独立顶点表+0-based 非退化三角形、build items；仅 visible bodies（精确体精网格 + 参考网格），隐藏体不导出，空/全隐藏抛错；`export3mf` 经 `writeAtomic` 原子写且失败不破坏目标；`inspect3mf` 独立重读 ZIP/OPC/XML/模型并严格校验（CRC、STORE only、命名空间、unit、颜色/材质、索引、覆盖、零面积、UTF-8/实体/控制字符等）。UI 文件菜单“导出 3MF…”、`.3mf` 过滤器。外部 Python zipfile/ElementTree 验证样例（1876 三角形/3 对象）通过；**未安装第三方切片器，未做 slicer 导入实测**；3MF 为自产子集，不含 components/transform/缩略图/生产扩展。
- G 工程格式升 **v7**：对象与特征 base 对象写 `color`/`material`；v1–v6 默认外观，v6 夹具读 6→默认→重存 v7；v7 严格大写 hex、材质 trim/1–64 字节/合法 UTF-8、缺字段/坏值/旧版夹带新字段拒绝且原件不变；应用 legacy 阈值 `<7`。[features_io](../tests/features_io.cpp) 382、[appearance_io](../tests/appearance_io.cpp) 223、constraints_io 101、projects 229 等全部通过。
- QA 验证：CTest **25/25 通过，53.87 秒**（日志（本地产物 `build/windows-x64/ctest-0.0.9.txt`））；`viewer.windows` **218 项 PASS**（既有 202 项回归 + R19 8 + R20 8）；`advanced` 453、`threemf` 128 条 PASS（脚本汇总 127 项）、`appearance_io` 223，其余 22 项全过。经 Rad3D.cmd 启动 0.0.9 窗口确认标题/响应/正常关闭。完整矩阵与限制见 [S8 Windows 验证报告](reports/s8-windows.md)。
- 未完成/顺延：**工程缩略图**（视口截图生成、存储、项目列表/详情显示及复制/重命名/回收站/恢复一致性）未实现；3MF 缺缩略图/压缩与切片器实测；R21 国际化、插件 API、安装/发布 1.0 未开始；移动端 P1 未验证。

## S9 · R20 缩略图、R21 国际化/插件与 1.0 发布工程（Windows 1.0.0 已完成）

- **工程缩略图（R20，已完成）**：sidecar `<工程>.rad3d.thumb.bmp`（不嵌入归档/不改 schema）；固定 **240×160、24-bit BI_RGB BMP**（115254 B，BGR、bottom-up、4 字节行对齐，`ToPixMap` 离屏渲染不改相机）。`projects::thumbnailFor/writeThumbnail/hasThumbnail` 与 `Project/TrashEntry.hasThumbnail`；严格 BMP 结构校验；`Library::create/copy/rename/recycle/restore` 的携带/冲突/回滚与孤儿 sidecar 规则完善；`List`/`Trash` 填标记。`Panel::store` 成功后 best-effort 捕获（失败不阻止保存、保留旧图；自动保存不生成）；项目页显示 96×64 预览与“无缩略图”占位（选回收站/恢复候选显示占位），离开/析构释放 HBITMAP。窗口新增 20 项 R20 断言（生成/显示/复制/重命名/回收/恢复/失败保留旧图/损坏占位/相机不变/释放），核心 projects 315 PASS（原 229+86）。限制：备份回退沿用现有 sidecar；捕获失败无 UI 状态；未做可见桌面人工点验与 GDI 压力/泄漏计数。
- **受限插件 API 原型（R21，开发环境完成）**：新增 [plugins.hpp](../core/include/rad3d/plugins.hpp)、[plugins.cpp](../core/plugins/plugins.cpp)、[示例 DLL](../plugins/example/example_plugin.cpp)、[插件文档](../plugins/example/README.md) 与 [测试](../tests/plugins.cpp)。C ABI v1：`rad3d_plugin_abi_version`/`rad3d_plugin_info`/`rad3d_plugin_run` + `Rad3DPluginHost` 受限表（日志、bodyCount、暂存 `addBox/addCylinder/addSphere` 带 UTF-8 名称/`#RRGGBB`/材质）；不暴露 Document/OCCT/文件；ABI/structSize/元数据/能力/minHost 注入校验，缺失符号/坏 DLL/异常捕获；`PluginHost::inspect/scan/run`。事务：暂存副本，失败/异常/错误污染/超配额真实文档字节级不变；成功 move 提交保留原历史，**非单步原子撤销**（每基元 add+外观各一步，默认 3 基元 6 步；上限 16 基元）；活动特征历史成功运行会 detached、undo 后可恢复。示例 `com.rad3d.example.bracket` 支架三基元（底板/凸台/球顶）带颜色材质，测试钩子 FAIL/THROW/坏 ABI/坏元数据/超限/非法参数/日志截断等；**696 项断言 PASS**；`kHostVersion=0.1.0`，示例 `minHostVersion=0.0.9`。限制：进程内原生 DLL/可信开发者代码，**无沙箱/签名/权限隔离/商店**，无 UI 入口/默认插件目录/安装分发，崩溃/SEH/死循环可拖垮宿主；仅 Windows x64 同 MSVC 工具链；未做 ASan/模糊/泄漏压力。
- **国际化基础设施（R21，UI 未接线）**：新增 [i18n.hpp](../core/include/rad3d/i18n.hpp)、[i18n.cpp](../core/i18n/i18n.cpp)、[i18n 测试](../tests/i18n.cpp)（**234 PASS**）与 [术语表 299 条](../docs/i18n-glossary.md)。`Language {Chinese, English}`、`parseLanguage`/tag/name、`Entry` 注册表（跨 TU 静态注册、重复 last-wins、旧指针稳定）、`T()/tr()`（中文原样、英文查表、缺失回退并记录 missing）、`missingKeysForTest/clear`；启动语言优先 `RAD3D_LANG` > 保存文件（`RAD3D_LANGUAGE_FILE` 或 `%LOCALAPPDATA%\Rad3D\ui-language.txt`）> Chinese，warning 中英；`saveLanguage` 原子写；`initialize()`。**UI 文案尚未包裹 `T()`、无语言选择入口/英文窗口测试**——当前应用仍显示中文；下一轮完成。
- **阶段验证**：0.1.0 构建成功；CTest **27/27 通过，52.46 秒**（日志（本地产物 `build/windows-x64/ctest-0.1.0.txt`））；`viewer.windows` **238 项 PASS**（0.0.9 的 218 + 20 缩略图）；`projects` 315、`plugins` 696、`i18n` 234、其余全部回归；经 [Rad3D.cmd](../Rad3D.cmd) 启动 0.1.0 标题/响应/正常关闭通过。阶段报告见 [S9 阶段 A 报告](reports/s9-prelim.md)。

- **中英文界面（阶段 B，已完成）**：4 组 `core/i18n/strings_*.cpp`（core 167、sketch/tools 232、features/appearance/advanced 154、projects 47；共 600 条/588 唯一键）；`ui_text.hpp` 的 `ui::tr`/`ui::fmt`（运行时翻译 `std::vformat`）接入全部运行时 UI 文案/菜单/对话框/自绘 header/footer/动态数值模板；用户数据与 verify 测试数据不翻译。`initialize()` 强制注册四组目录（修复静态库未引用目标文件导致目录未注册的问题）；`--smoke` 强制中文、`--verify-i18n` 强制英文、普通启动按 `RAD3D_LANG` > 保存设置 > 中文；文件菜单增加“界面语言（中文 / English，重启生效）…”（保存+提示重启；`saveLanguage` 原子写）。英文模式按文案长度重排控件并加宽顶部工具按钮（`buttonWidth 96`，最小窗口宽 1152）。核心特征诊断 7 处中文括注改纯英文，UI 对错误 UTF-8 解码；`features`/`features_io` 断言同步。
- **英文窗口与回归（阶段 B）**：`viewer.i18n`（`--verify-i18n`）**20 项 PASS**：8 个 UI 状态（普通/草图/工具/测量/项目/特征/外观+非法颜色反馈/放样扫掠）、**113 条可见控件文本 0 CJK 残留**、每状态扫描控件数 >0、`missingKeys=0`；中文 `viewer.windows` **238 项**全部回归。`core/i18n/strings_*.cpp` 跨组审计 **0 冲突/0 缺键**（项目页“复制工程”=Duplicate 与工具“复制”=Copy 分键）。限制：语言切换重启生效；未逐屏截图检查英文裁切；菜单/对话框未自动弹出点击（静态键覆盖审计）；动态子状态/旧工程中文数据名/底层英文技术诊断保留；无繁体/其他语言。
- **1.0.0 发布完成**：版本同步 CMake/Rad3D.cmd/标题/插件 `kHostVersion="1.0.0"`（示例 minHost 0.0.9）；新增 [CHANGELOG](../CHANGELOG.md)、[发布说明](releases/1.0.0.md)、`scripts/release-windows.ps1` 与便携 zip `dist/Rad3D-1.0.0-windows-x64.zip`（EXE、OCCT DLL、示例插件、文档、样例 3MF/BMP/工程、SHA256SUMS）；全量 CTest **28/28 通过，55.07 秒**（日志（本地产物 `build/windows-x64/ctest-1.0.0.txt`））；中文/英文启动器标题、响应、关闭及解压便携包启动复验通过。窗口/文档/容器环境未提供 Android/iPad 工具链或真机，**明确未验证、未发布、不声称双端 1.0**；未安装第三方切片器、无许可证/签名/安装器/人工可见桌面走查，详见 [S9 最终报告](reports/s9-windows.md)。

## 移动端交付与长期发展

[下一个季度](#下一个季度) · [移动版发布](#移动版发布) · [商业化与生态](#商业化与生态) · [长期维护](#长期维护) · [English](#long-term-roadmap)

**下一次发布要证明用户能在平板上独立完成一个零件，并在另一台设备上继续修改。** 收费试验要等这条免费工作流稳定后再开始。已有 Windows S1–S9 记录保留作工程基线。下文沿用上方“从原型到 1.0”表中的移动端目标，S13 起为新增规划。Windows 1.0.0、移动端共享交互 M4 和移动产品 1.0 分别验收。

依据[移动开发状态](../STATUS.md)与[交付计划](07-mobile-delivery-plan.md)，iPad 已有自动建模和独立回读证据，Android 画布仅覆盖基础直线。两端均未发布。C ABI 文件互读、模拟器用例、真机自动测试和人工操作要分别记录。每轮验收时更新基线提交和测试矩阵。

**时间口径**　从团队启动本计划起滚动五年。首季度按双周迭代，第一年按季度复核，此后每半年调整。时间窗用于安排资源，具体放行取决于验收。沿用 G、V、A、I、QA 分工，另设产品和维护者职责，可由现有成员兼任。人手不足时先保数据安全与双端建模，顺延商业项目。

### 下一个季度

| 迭代 | 牵头 | 可独立验收的交付物 |
| --- | --- | --- |
| 第 1–2 周 | QA、产品 | 固定提交、工具链与最小支持设备，列出双端各两档设备及缺口。访谈 6 人，覆盖初学者、工程师、创意工作者。按[产品需求](01-product.md)建立 A 打印安装板、B 修改外部零件、C 失败恢复的逐步记录表 |
| 第 3–4 周 | I、V | iPad 人工持笔、无笔和左手操作逐项走查。验证误触、切后台、中途取消、撤销和系统文件选择器。未实现的无笔操作登记为阻断项，附最短复现步骤 |
| 第 5–6 周 | A、V | Android 画布接入共享选择、多选、端点编辑、圆弧和笔迹识别。用同一几何样例比较两端结果，并在实体触笔设备验证掌触和导航 |
| 第 7–8 周 | A、G | 接入尺寸输入、约束反馈、拉伸、拾取与推拉。在公开界面完成第一条从空白到打孔板的流程，验证失败不改文档，一次提交只撤销一次 |
| 第 9–10 周 | G、I、A | 补齐圆角、测量、保存重开和交换。两端各自创建、另一端修改、原端重开。记录单位、实体数、孔径、体积与误差，检查原件未被意外覆盖 |
| 第 11–12 周 | QA、全员 | 执行 C 的坏包、空间不足、写盘中断与恢复副本测试，组织 4 人试用。提交能力矩阵、缺陷清单和下一季度范围。任一关键步骤失败就保留为待办 |

每项交互任务按[共享交互规则](06-interaction-rules.md)先写操作、命中优先级、固定量、可变量、失败恢复和验收样例。复用共享几何与约束逻辑。回归记录标明提交、平台、系统、输入方式、结果与未测项，排除设备标识、签名、私人工程及原始笔迹。

### 移动版发布

| 目标窗口 | 对应阶段与负责人 | 放行要求 |
| --- | --- | --- |
| 第 1 年第 2 季度 | S7 · 0.5 Alpha，A/I/G/V | 补齐 R01–R16。两端通过公开界面完成 A/B/C、离线无笔路径、跨端往返。独立 CAD 与切片器回读合格。评审首轮 4 人试用后冻结范围 |
| 第 1 年第 3 季度 | S8 · 0.5 Beta，QA | 按 Q01–Q06 在四档设备记录实测。至少 10 人、每端至少 5 人，统一引导后 15 分钟独立完成 A，至少 8 人且每端至少 4 人成功。数据损坏或静默尺寸错误必须清零 |
| 第 1 年第 4 季度 | S9 · 0.5 社区版，维护者 | 从干净环境复现构建，核查 MPL 源码获取、第三方清单和 OCCT 替换重建，完成签名、隐私、渠道审核、支持矩阵、中英入门教程与回退演练。按端公布实测范围 |
| 第 2 年上半年 | S10–S11，G/V | 参数重建、断引用修复、放样扫掠、材质与 3MF 分批交付。上游改尺寸不得静默换面，失败保留原件。独立切片器比对单位、颜色与对象数量 |
| 第 2 年下半年 | S12 · 移动 1.0，全员 | 两端中英文界面与教程走查，迁移旧工程并从备份回退，公开文件兼容表。受限扩展示例可复现，重跑 S8/S9，未达标功能留在实验构建 |

性能报告沿用 PRD 场景。约 10 万三角形旋转 60 秒，帧间隔 P95 ≤ 20 ms。输入、拖动预览、切孔分别至少采样 100 次，P95 分别 ≤ 30、50、300 ms。连续 30 分钟真实混合编辑，核对内存趋势、至少 30 次撤销和前台提交后 5 秒内启动自动保存。小模型和合成事件数据单列。任何一项未测均不计通过。

### 商业化与生态

以下均为待验证的业务假设。产品负责人每次只选择一项新收费试验，先验证节省的时间、付费意愿和维护成本，再决定扩大、修改或停止。社区版发布前可接受自愿赞助，不给赞助者独占的基础建模权限。

| 阶段与窗口 | 负责人、前置条件与交付 | 继续投入的条件 |
| --- | --- | --- |
| S13 · 第 2 年，需求验证 | 产品、G。0.5 稳定后，访谈重复制作齿轮、外壳和批量导出的用户，挑一个高频任务。保留手工流程，制作离线原型 | 建议至少 10 人配对试用，交替安排两种操作顺序。完成时间中位数降低至少 30%，尺寸无误，至少 3 人愿意参加付费试点。否则换题或停止 |
| S14 · 第 3 年上半年，Pro 买断 | G、A、I。S12 和 S13 通过后，仅上线一个独立工具。公布支持平台、大版本更新范围和恢复购买流程。社区版无需加载商业模块即可构建 | 验证重装恢复、离线使用、退款、停更与跨版本重开。已购大版本持续可用。至少两个迭代无免费路径回归，核对实际退款和支持成本后再扩展 |
| S15 · 第 3 年下半年，资源与扩展 | 维护者、创作者。优先试售自有参数模板，明确来源、再利用权与兼容版本。先发布受限 SDK 和免费示例 | 错误版本、超限或取消均不污染工程，成功可一次撤销。完成权限隔离、撤销授权、签名及渠道评审前，不向移动用户开放第三方可执行插件 |
| S16 · 第 4 年，可选云同步 | 服务负责人、QA。仅在用户反复需要跨设备同步且能覆盖运维成本时启动。先做单人备份、版本恢复和批量下载，再试双向同步 | 两台设备离线修改同一工程时保留两份，断网可续传，删除可恢复。明确存储地区、保留期、停订取回期与删除流程，完成备份恢复演练后才开放订阅 |
| S17 · 第 4–5 年，团队与企业 | 产品、服务负责人。S16 稳定后与小团队试点共享库、角色权限、版本审阅和离职交接。按席位或合同收费 | 验证成员移除、跨团队隔离、审计与整库迁出。至少两个团队完整试用并确认续用意愿。私有部署须另有升级、备份和支持预算 |
| S18 · 第 5 年起，创作者市场 | 维护者、运营。S15 的资源格式至少跨两个稳定版本可读。小范围邀请作者，建立审核、分成、退款、下架和争议处理机制 | 试跑完整结算与下架流程，旧工程继续打开。若审核和支持不可持续，保留官方资源库，暂停开放市场 |

AI 辅助、实时多人编辑、大型装配与行业专用模块留作研究选项。进入正式计划前须提出具体任务、免费替代流程、数据边界、准确性验收和维护预算。未明确同意时不上传用户模型。

### 免费版回归与经营复核

每次新增授权检查、文件格式或付费工具时，QA 在无账号、离线、无付费模块的干净安装上执行以下用例。发布负责人对结果签字，任一失败即阻止该改动发布。

1. 从空白完成 A，修改上游尺寸、撤销、重开并导出 STEP/STL。与同版本付费构建比较单位、尺寸和导出设置，禁止水印、项目数和撤销次数的付费限制。
2. 打开含专业工具结果的工程。缺少扩展时保留可编辑的基础几何和未知参数，明确提示哪些专用参数无法重算。无法无损写回时只能另存副本，原件保持完整。
3. 模拟授权服务中断和订阅结束。本地建模、手动迁移、导出继续可用。到期前通知，取回期内可批量下载，并在另一台离线设备重开。
4. 用公开源码独立构建社区版，确认未依赖私有仓库、付费密钥或在线激活。检查 [MPL-2.0](https://github.com/RadStudioTeam/Rad3D/blob/main/LICENSE) 源码提供方式与第三方组件清单。

季度复核先看任务成功率、文件恢复成功率、尺寸错误和未关闭缺陷，再看试用转化、退款、支持工时及续用。每项指标记录分母、样本来源和时间窗。以自愿试用、支持记录和汇总账目为依据，默认不采集工程或笔迹。以实收扣除渠道费、退款、作者分成、基础设施和支持成本评估单项服务。连续两个季度无法覆盖持续成本时暂停扩张，先安排已购权益、数据取回和迁移。售价及分成比例另行试验。

### 长期维护

- **每两周**由维护者整理可复现问题，按数据丢失、错误几何、任务阻断、体验改进排序。为初次贡献者准备可独立验证的文档、翻译和回归任务。
- **每次发版**由 QA 保存跨版本样件与结果，执行上一稳定版升级、旧数据只读打开、备份恢复和故障回退。先小范围发布，发现数据损坏、静默尺寸偏差或授权阻断免费功能时停止分发，保全原件，发布双语说明和修复验证记录。
- **每季度**由产品负责人公布进度、未验证项和下一轮取舍，核对中英文 README、教程、支持设备与分支链接。变更范围时保留原目标和原因。
- **每年**由维护者复查内核依赖、许可证、系统支持范围、格式迁移和服务退出成本。淘汰平台或服务前提供公告、最后可用版本及迁移路径。第五年重新评估未来三年的资源投入。

每个阶段在本文件追加一条执行记录，链接到可公开的报告。使用“计划中、进行中、已验证、延期、停止”标记，缺少验收证据时保持未完成。

| 阶段 | 状态 | 负责人 | 证据与缺口 | 下一次决策 |
| --- | --- | --- | --- | --- |
| 首季度第 1 轮 | 计划中 | QA、产品 | 待确定四档设备和 6 名访谈对象 | 第 2 周评审设备缺口和 A/B/C 记录表 |

## Long-term roadmap

[中文完整计划](#移动端交付与长期发展) · [English homepage](https://github.com/RadStudioTeam/Rad3D/blob/main/README.en.md)

These are rolling planning windows from kickoff. Release decisions depend on test results. Windows 1.0.0 is a desktop baseline. Neither tablet app has shipped.

| Window | What we plan to deliver | What must be true before we proceed |
| --- | --- | --- |
| First quarter | Test real stylus and touch input, bring Android editing tools to the canvas, and exercise file recovery | Track hands-on tests separately from automated checks. Create a part on each tablet, edit it on the other, and reopen it on the original device. |
| Year 1 | Offline Community 0.5 for both platforms | Verify dimensions in independent tools, test recovery on four device tiers, and have at least 8 of 10 participants finish the plate within 15 minutes, with at least 4 successes per platform. |
| Year 2 | Mobile 1.0, editable feature history, bilingual UI, and migration tools | Rebuild without silently changing references. Test upgrades, rollback, and the full free workflow. |
| Year 3 | Pilot one optional, one-time purchase and a small template library | Measure time saved. Projects must stay usable without the paid tool, and the Community build must work without private code. |
| Years 4–5 | Explore optional sync, team workspaces, and a creator marketplace | Test offline conflicts, data retrieval after cancellation, access controls, and continued access to designs after an asset is delisted. Expand only when users need the service and support is sustainable. |

We review progress quarterly. File loss, incorrect geometry, or a paywall blocking basic modeling stops a release. Pricing and launch dates remain open. To help, [share a reproducible task](https://github.com/RadStudioTeam/Rad3D/issues) with your device type, input method, and expected result. Please leave out private designs and raw pen traces.
