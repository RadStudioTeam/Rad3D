# Rad3D 开发与操作指南

> **产品范围说明（2026-12-24）**：当前对外版本为 **Beta 0.0.1，即将上线**。Rad3D 仅面向 **iPad 与 Android 平板**，不提供桌面产品版本、安装包或下载入口。本文旧阶段工程记录仅作为仓库内历史归档，不构成产品发布或支持承诺。版本状态见 [CHANGELOG](CHANGELOG.md) 与 [STATUS](STATUS.md)，版权与第三方许可证见 [THIRD_PARTY_NOTICES](THIRD_PARTY_NOTICES.md)。

[返回项目首页](README.md)

[开发者与 Agent 入口](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/AGENTS.md) · [平板输入、图元与约束开发规则](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/06-interaction-rules.md)

面向平板的开源 CAD 项目。iPad 已接入 Apple Pencil 和 OCCT 8.0.2，画布中心工作区、视角立方体、草图约束、尺寸标注和独立草图对象已通过模拟器与 iPad Air M4 真机自检；实体笔手感与部分高级编辑待续，详见 [iPad 构建与开发计划](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/05-ipad-plan.md) 与 [本轮报告](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/reports/ipad-sketch-workspace.md)。Android 已完成 [M2 最小交互与文档的模拟器验证](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/reports/m2-android.md)（见 [Android 构建说明](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/apps/android/README.md)），实体触笔设备仍待验证。M3 共享交互迁移已完成（选择/多选、端点传播、弧变径、笔迹识别、数值意图、标注锚点与腰形槽），iPad 默认使用，Android 以原生 C ABI 探针通过。M4 共享收尾完成三维选择/面推拉共享与 iPad↔Android `.rad3d` 新建、板件编辑、回存互读（C ABI 级，自动脚本 A–G）；iPad Air 11-inch (M4) 真机自动验收与真机互读已通过（见 [真机报告](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/reports/ipad-m4-device-acceptance.md)）。当前里程碑是 **iPad 可独立完成真实建模与文件交付**：通用建模 A 路径（空白草图→矩形→拉伸→顶面圆→贯穿→四边圆角→测量→撤销重做→保存重开→导出）已在模拟器和真机通过；C 首轮追加过大圆角拒绝、自动检查点、恢复副本读取与恢复 STEP 导出，并以新应用进程验证检查点后重启恢复，另验证 30 次推拉编辑/30 次撤销/30 次重做（见 [通用建模 A](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/reports/ipad-general-modeling-a.md)、[通用建模 C](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/reports/ipad-general-modeling-c.md)、[跨进程恢复](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/reports/ipad-crash-resume.md)、[撤销深度](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/reports/ipad-undo-depth.md)）；首轮小模型真实 MTKView 绘制探针为 181 次/3.00 s = 60.1 FPS、P95 16.9 ms（见 [帧率探针](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/reports/ipad-frame-rate.md)，不是完整 Q01）；首轮启动/打开性能预探针真机 appInit 0.16 s、小工程 load 0.017 s（见 [启动/打开探针](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/reports/ipad-startup-open.md)，小工程，非 100 MB 工程）；12 实体（12×524 面）驻留增量峰值 +8.4 MB、旋转 60.3 FPS/P95 22.4 ms（见 [内存探针](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/reports/ipad-memory-12.md)，非 12 万面完整 Q04）；真机 30 分钟合成编辑 881 次无崩溃、最大自动保存 0.093 s、30 撤销/重做通过，但内存 113.7→149.7 MB 仍需归因（见 [30 分钟长稳](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/reports/ipad-soak-30min.md)，非真实混合操作/人工签收）；5 分钟诊断显示历史 50 步/9.45 MB 封顶、phys_footprint 峰后回落（见 [内存归因](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/reports/ipad-soak-diagnostic.md)）；通用 A 的 STL 已由独立切片器 Bambu Studio 回读为 manifold 单件 80×50×6 mm 并切出 G-code，A/B 的 STEP 已由独立 Gmsh 回读实体数、包围盒与体积（见 [独立切片器回读](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/reports/ipad-independent-readback.md)、[独立 STEP 回读](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/reports/ipad-independent-step.md)）；B 首轮新增 STEP 导入 C ABI/「导入 STEP 模型…」入口（导入前提示装配关系可能丢失），英寸板导入 50.8×25.4×6.35 mm，双实体英寸 STEP 展开为 2 个 body 且位置保持，自动完成副本切槽、隐藏原件、仅导出新体（见 [B 首轮](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/reports/ipad-step-import-b.md)）；另完成工程副本另存到「文件」、从「文件」导入工程、本地工程复制/重命名/回收站/恢复与文件交付/失败注入自动夹具（见 [文件交付报告](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/reports/ipad-file-delivery.md)、[工程管理首轮](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/reports/ipad-project-management.md) 与 [移动端交付计划](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/07-mobile-delivery-plan.md)）；人工 Apple Pencil、真实 UI 取消/写盘中途强杀、系统 picker/工程菜单人工操作、复杂第三方装配 STEP、异构 CAD 内核回读、完整 Q01–Q06/真实混合 30 分钟长稳和 Android 全工具 UI 仍未完成。Android 和 iPad 均未发布。

> Windows x64 的 1.0.0 仅为桌面开发基线记录。移动产品的版本与验收进度见 [STATUS.md](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/STATUS.md)。

[当前开发计划与验收进度](docs/04-development-plan.md) · [S9 最终报告](docs/reports/s9-windows.md) · [1.0.0 发布说明](docs/releases/1.0.0.md) · [S3](docs/reports/s3-windows.md) · [S4](docs/reports/s4-windows.md) · [S5](docs/reports/s5-windows.md) · [S6](docs/reports/s6-windows.md) · [S7](docs/reports/s7-windows.md) · [S8](docs/reports/s8-windows.md) · [S9 阶段 A](docs/reports/s9-prelim.md)

## iPad 自由建模工作区（开发中，未发布）

Rad3DiPad 的目标是 iPadOS 16+、仅 iPad 的 SwiftUI/UIKit/Metal 应用，经 Objective-C++ 桥接调用共享 C ABI 与 OCCT 8.0.2 内核。这是通用草图/实体建模工具：默认进入空白 XY 草图，**只有 Apple Pencil 可以绘制**，一笔自动识别直线、圆弧或整圆；手指单指旋转、双指平移/缩放。与 Shapr3D 参考图对应的本轮界面与功能：

- **左右浮动工具栏**：草图模式左侧为退出/平面/自动直线弧/尺寸/拉伸/成型/撤销/对象，右侧为视角立方体、六向视图、标注/吸附开关和约束面板；三维模式为草图/推拉/圆角/倒角/抽壳/变换/布尔/对象。设置中可切换左右手布局。
- **可点击视角立方体**：顶/底/前/后/左/右正视方向，点按可见面或使用「六个方向」；三维视口、网格和草图画布为统一深色主题。
- **草图约束与标注**：「直线/弧」默认按落笔点到当前点的两点直线绘制并实时显示长度（mm）；路径去抖后若明显偏离弦线，且圆弧拟合显著优于直线才识别为弧，闭合环才识别为圆。拟合弧直接使用同一圆上的起点、中点和终点，端点不做独立网格吸附（靠近已有顶点时整段平移），保证弧与手绘轨迹一致。吸附直线自动加水平/竖直约束，圆自动加半径约束；选中端点/边/圆后使用水平、竖直、重合、等长、平行、垂直、同心、相切；画布就地绘制长度/半径尺寸线，每条完成直线/圆都有可点按的尺寸标签，直接点按即可新增/修改约束并驱动几何。被拉伸特征引用的草图尺寸可在同一撤销步骤内重建实体；约束面板可查看并移除约束。
- **独立草图对象**：每个草图都有独立 id、名称、平面、轮廓和约束，可从「对象」面板编辑、复制、重命名、显隐、删除、新建；退出草图后可见线框保留叠加在三维画布上，已用于成型（拉伸/切除）的草图不能单独删除。核心 C ABI 新增 `rad3d_sketches_json`、`rad3d_sketch_next`、`rad3d_sketch_form`，由 `geometry.sketch_api` 与 iPad `--verify-ui-flow` 自检覆盖。
- 仍支持 Apple Pencil 平面推拉、六向拾取/测量、自由草图拉伸/切除/圆角等既有工具，以及本地保存、重开、恢复副本和 STEP/STL 导出。产品入口只有通用建模：新建工程从空白 XY 草图开始，可用草图/约束/尺寸、拉伸/合并/切除/贯穿/旋转、圆角/倒角/抽壳、推拉、变换/布尔、对象与特征历史；**安装板 A/B/C 只作验收样件，不是预置模板，安装板向导已从产品 UI 移除**（仅保留为自动测试夹具，见 [方向纠正报告](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/reports/ipad-general-modeling-direction.md)）。

复验命令（macOS 主机与已签名 iPad）：

```sh
cmake --build build/mac --target rad3d_verify -j 4
ctest --test-dir build/mac --output-on-failure   # M4 基线 34/34
./scripts/build-ipad.sh iphonesimulator
./scripts/build-ipad.sh iphoneos
./scripts/test-ipad.sh
./scripts/test-ipad-device.sh <设备 UDID> <开发团队 ID>
```

模拟器 Release 实测：内核 10 轮 23482.407 mm³、六向 Metal 拾取、板厚 6 mm、孔径 10 mm、74 mm 顶点距、中文工程重开/STEP/STL，以及独立草图约束/尺寸/对象管理和视角立方体状态均通过。iPad Air 11 英寸（M4，iPadOS 27.2.1）签名 Debug 版：同样全部通过；自检模型 100×50×6 mm＝30000 mm³，5 条约束与圆的半径约束，独立草图复制/重命名/显隐/删除、100→120 重建及撤销通过。实际真机画面：[约束草图](docs/references/device-constraints.png)、[三维工作区与草图叠加](docs/references/device-workspace.png)、[对象与历史](docs/references/device-library.png)。完整过程、限制和待人工验收项见 [阶段报告](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/reports/ipad-sketch-workspace.md) 与 [STATUS](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/STATUS.md)。

## Windows 三维工作窗口

完成下方构建后双击 [Rad3D.cmd](Rad3D.cmd)。启动器仅为子进程配置 OCCT DLL 路径。需要支持 OpenGL 的 Windows 桌面。程序以安装板样件启动，可用 Ctrl+N 建立空工程；按 P 或“文件 → 项目列表…”管理本地工程与恢复候选。

### 工程与交换文件

点击左上角“文件”打开菜单。标题栏的星号表示有未保存更改。新建、打开或关闭前可保存、放弃更改或取消操作。S4 起支持自动保存到恢复区、手动保存上一版 `.bak` 备份、过期写入保护、项目页与恢复候选；手动文件仍需 Ctrl+S 显式保存。

| 菜单 | 快捷键 | 行为 |
|---|---|---|
| 新建工程 | Ctrl+N | 清空工作区，建立未命名工程 |
| 打开工程 | Ctrl+O | 校验 .rad3d 包并替换当前文档，重置撤销历史 |
| 项目列表 | P / 文件菜单 | 打开本地项目页：新建、打开、复制、重命名、移入回收站、恢复及恢复候选 |
| 特征历史 | E / 文件菜单 | 查看参数特征，编辑数值/重选引用并重建，查看失败/待重建/分离状态 |
| 对象外观 | C / 文件菜单 | 为当前实体选择颜色/材质预设或输入自定义 `#RRGGBB`/UTF-8 材质 |
| 放样 / 扫掠 | L / 文件菜单 | 选择两个已保存草图进行两截面放样或单路径扫掠，预览后应用为新体 |
| 界面语言 | 文件菜单 | 切换中文 / English（保存设置，重启后生效；`RAD3D_LANG` 优先） |
| 保存 | Ctrl+S | 首次选路径，之后以当前磁盘 revision 校验后更新，并保留上一有效 `.bak` |
| 另存为 | Ctrl+Shift+S | 写入指定路径，成功后切换到该文件 |
| 导入 | Ctrl+I | 将 STEP 或 STL 追加到当前工程，一次撤销整个导入 |
| 导出 STEP / STL / 3MF | 文件菜单 | STEP/STL 选择全部可见对象或当前列表对象 A；3MF 导出全部可见对象及颜色/材质；不改变工程保存位置 |

- STEP（.stp / .step）按实体展开，保留精确形状，不保留装配关系、颜色、名称或非实体几何。导出范围包含参考网格时需先隐藏网格或单选精确实体。
- STL 可读取 ASCII 和二进制，导入时选择毫米或英寸。参考网格从列表管理，不参与精确布尔和面边测量。导出为二进制 STL，坐标按毫米。标准与精细模式的线性偏差分别为 0.1 和 0.03 mm，已有网格不重新细分。
- 3MF 仅导出可见对象（精确体精细网格化，参考网格复用三角剖分），写入对象名称、材质名和 sRGB 颜色（`basematerials`），单位毫米；隐藏/全隐藏不导出。包为 3MF Core 1.2 的 STORE-only 子集（无压缩/缩略图/切片器扩展），未做第三方切片器导入实测；`exchange::inspect3mf` 与独立 ZIP/XML 解析用于回读校验。
- [工程格式及验证记录](docs/reports/windows-files.md)、[S4 验证报告](docs/reports/s4-windows.md)、[S5 验证报告](docs/reports/s5-windows.md)、[S6 验证报告](docs/reports/s6-windows.md)、[S7 验证报告](docs/reports/s7-windows.md) 与 [S8 验证报告](docs/reports/s8-windows.md) 说明持久化范围、v7 外观/特征/约束格式、3MF/放样/扫掠限制、备份、恢复与兼容性。

### 草图与成型

点击顶部“草图”或在视口按 S。默认使用 XY，可选 XZ、YZ；若要在零件上画图，先用选面模式点击一个平面。U 向右，V 向上，实体平面的原点为世界原点在该平面的投影。切换平面会清空草图。

1. Ctrl+N 新建，在 XY 画矩形。依次输入 (-40, -25)、(40, 25)，每次点“输入点”，也可以在视口点击两个角。鼠标可吸附 1 mm 网格、端点和直线中点。
2. 选择拉伸，距离填 6，点击“预览成型”后确认。选择顶面再按 S，画圆时输入圆心 (0, 0) 和圆周点 (5, 0)，选择切除，距离填 -10，确认后得到通孔。负距离表示沿平面法向的反方向。
3. 旋转示例：新建，在 XZ 画对角点 (10, 0)、(14, 20) 的矩形，绕 V 轴旋转 360°。轮廓不可跨轴。
4. 连续直线与三点圆弧可接续绘制，圆弧依次指定起点、弧上点、终点。回到起点或点“直线闭合”。预览后可返回修改成型参数，Esc 放弃。每次确认只提交一个实体操作。

### 独立草图与尺寸编辑（Windows 1.0.0）

- 按 S 新建，点“完成草图”加入文档，再按 Ctrl+S 保存到磁盘。允许空草图和开放链。单个起点或未完成的弧需补全或清空。
- S 编号代表草图。列表支持重命名、复制、显隐和删除。双击或点击“编辑草图”重入。成型后保留并隐藏源草图。
- 在“图元与尺寸”中选择图元，点选端点、圆心或弧上点。输入 U/V 后点“修改点坐标”，输入线长或半径后点“应用尺寸”。矩形改长保持对边平行，圆弧改半径保持两端不变。当前图元为橙色，选点为蓝色。
- “删除图元”仅删除当前项。点“返回草图”再点“完成草图”提交，Esc 放弃整轮编辑。修改源草图不会更新已成型实体。S3 起支持同一草图内的多个轮廓、内孔与几何约束，见下节。
- 打开 v1–v6 工程会以只读方式载入，保存时应用要求另存为 v7 新文件并保留原文件。v7 保存文档身份、修订、轮廓、11 种约束、内孔、特征历史及对象颜色/材质；旧应用不能读取 v7。STEP/STL 不包含二维草图。

### 多重轮廓、几何约束与贯穿（Windows 1.0.0）

- **多轮廓与内孔**：画完或闭合一个轮廓后点“新增轮廓”，可继续画圆、矩形或直线/三点弧。点“完成草图”保存；重新进入后可点“图元与约束”。“返回草图”后，“封闭区域”列表显示外轮廓、内孔数量和净面积；默认全选，可按 Ctrl / Shift 只选部分区域。一个外轮廓内的闭合圆/框会自动识别为内孔；同一草图中两个不相交外区域可同时选中，一次拉伸为一个包含多个实体的对象。
- **非法轮廓定位**：开口、退化、自交、轮廓重叠或接触时禁止预览，反馈会指出轮廓序号和边序号（如“轮廓 1 自交（第 1 段与第 3 段）”）；修正后再预览。
- **几何约束**：进入“图元与约束”，选择边后点“水平”“竖直”；在“尺寸”框填入正值后点“固定长度”；重合约束先选第 1 个顶点并点“重合”，再选第 2 个顶点（可切换轮廓）并点“重合（确认第 2 点）”。重合可用于闭合开口链首尾。选中起点、终点、圆心后可直接拖动，求解器会保持已接受约束；欠约束仍可自由移动。重复约束不会重复添加，冲突会拒绝本次操作并保留上次可行几何；约束列表可选中并“删除约束”。固定长度仅适用于直线段，圆/弧仍用“应用尺寸”改半径；删除某轮廓的边会同步移除该轮廓上的约束。
- **成型动作**：动作下拉包含“拉伸为新实体”“拉伸并合并”“切除当前实体（定深）”“贯穿切除当前实体”“绕 U 轴旋转成型”“绕 V 轴旋转成型”。定深距离带符号，负值沿 −法向；合并/切除需先在模型中选中一个可见精确实体作为目标，合并失败或未增加材料时不改动目标。贯穿切除默认沿 −法向并忽略距离；在顶面画孔时可直接贯穿，在底面或需要 +法向时勾选“反向（+法向）”。贯穿长度按目标沿法向的投影自动计算并留余量；方向未穿过目标或没有切除材料时给出错误且不改文档。预览确认后源草图隐藏保留，整个操作一步撤销。
- S3 当轮不包含：相切/同心/等长/角度/半径约束与自由度显示、稳定拓扑引用、特征历史重建，以及视口内直接点选区域（当前用区域列表选择）。其中约束与自由度已在 S6 补齐、特征历史与特征圆角/倒角边稳定引用已在 S7 补齐（见下节）；完整历史验证见 [S3 Windows 验证报告](docs/reports/s3-windows.md)。

### 约束扩展与自由度诊断（Windows 1.0.0）

- **入口**：进入草图 →“图元与约束”。约束按钮分三行：单对象“水平 / 竖直 / 固定长度 / 半径”，两点“重合”，双对象“平行 / 垂直 / 等长 / 角度 / 相切 / 同心”。右侧输入框用于 **角度（0–180°）** 或 **半径（mm）**，填写后点对应按钮。
- **双对象选择**：平行、垂直、等长、角度：选第 1 条直线边 → 点按钮 → 选第 2 条直线边 → 再点同一按钮。角度在右侧填值。同心：选第 1 个圆轮廓 → 点“同心” → 切到另一个圆 → 再点“同心”。相切：选直线段与圆（或两个圆），按提示分两次点击；线在前或圆在前均可，引用会自动规范化。半径：选中圆轮廓，右侧填 mm，点“半径”。
- **行为**：新约束初始不满足时会把草图投影到最近的满足配置；之后拖动顶点/圆心或修改尺寸会保持已接受约束。重复约束不重复添加；冲突或无效对象/值会拒绝并保留上次可行几何，反馈列出相关约束 id。删除边会移除引用该轮廓的约束。
- **自由度与冲突**：标题显示“剩余自由度”及未满足约束 id；约束列表按新类型显示引用与数值。所有约束均为平移不变，非空草图最小剩余自由度为 2；一致但冗余的约束也会标为过度约束（标题仅展示剩余自由度与未满足 id，不显示自由度方向）。
- **范围**：角度为两直线无向夹角；半径约束仅适用于完整圆轮廓，不适用于三点弧；相切支持直线-圆（无限支撑线）与圆-圆外切，不支持内切或定向角。新约束引用仍随边索引；特征圆角/倒角边的稳定引用与特征历史见下节。完整验证见 [S6 Windows 验证报告](docs/reports/s6-windows.md)。

### 特征历史、参数重建与断引用重选（Windows 1.0.0）

- **入口与自动记录**：按 `E` 或“文件 → 特征历史…”进入特征页。通过草图“预览成型 → 确认写入”创建/合并/定深切除/贯穿切除/旋转体，或通过工具“确认应用”执行移动/旋转/复制/镜像/阵列/圆角/倒角/抽壳，会记录一条参数特征；首个特征前的实体/草图作为基础快照，旧版/导入实体可作为基础体继续参与切除或圆角。撤销/重做同时恢复模型与特征列表。
- **参数编辑与重建**：选中特征后，SketchForm 可改拉伸距离（mm）或旋转角度（°）；Fillet/Chamfer/Shell 可改半径/倒角距离/壁厚（mm）；填右侧输入框后点“应用参数并重建”。重建从基础快照按序重放全部特征并校验草图/结果体/复制体编号，成功作为一个撤销步骤并进入脏/自动保存；失败保留当前模型与 revision，并标出失败特征及原因，可调整参数或重选引用后重试。特征页列表显示 `[失败/待重选]`、`[待重建]`，详情显示基础快照与当前参数/引用。
- **稳定引用**：圆角/倒角特征记录所选边的几何指纹。重建时直线边按**无限支撑线**匹配（方向平行且参考端点/中点至候选支撑线 ≤0.05 mm），因此仅改变上游拉伸高度时，竖直棱上的圆角仍可重建；圆弧边按中点与长度匹配（≤0.05 mm）。没有匹配或歧义时明确报告引用失效，绝不把旧索引套到错误边上。
- **断引用重选**：失败后可在特征页直接点击视口缓存目标实体与边（再次点击同边取消），点“重选引用并重建”捕获新引用并重放；Fillet/Chamfer 支持重选边引用，合并/切除/贯穿支持重选目标体。重建失败不替换当前模型。
- **草图与特征历史**：修改被特征引用的草图层（草图“完成草图”保存）会标记“待重建”，当前实体保留；在特征页点“重试重建”（或再次 Apply 时走更新草图并重建）使用最新草图重放。修改无关/新建草图、直接布尔、直接基元添加、直接阵列/工具调用、删除体/草图等非记录式几何操作会将历史标为“已分离”并禁用参数重建，避免用错误基础重建；重命名/显隐/隔离不分离并在重建后保留。项目复制会保留特征历史并生成新工程身份，副本独立重建不影响源工程与源历史。
- **范围**：仅 SketchForm 与 ToolApply 自动记录；暂不支持特征删除/重排/抑制/分组、布尔或基元添加作为可编辑特征、Shell 面引用、圆弧/孔引用之外更多拓扑命名；重选与参数编辑范围如上。v7 保存基础快照、特征参数/工具参数/边引用/失败与分离状态；旧应用不能读取 v7。完整矩阵与限制见 [S7 Windows 验证报告](docs/reports/s7-windows.md)。

### 放样与扫掠（Windows 1.0.0）

- 先通过草图页“完成草图”保存所需草图。按 `L` 或“文件 → 放样 / 扫掠…”进入：可选“两截面放样（截面 A → 截面 B）”或“单路径扫掠（截面沿路径）”，在下方两个组合框分别选择已保存草图。两截面放样支持圆–圆或同边数闭合轮廓链（直线/圆弧），截面可位于不同平面/尺寸/朝向；扫掠将单一闭合截面放在路径起点并垂直初切向，沿单一直线/圆弧连续路径（开放或闭合）成型。
- “预览成型”在视口显示候选实体及体积/包围盒；失败不修改工程、不启用应用，并反馈原因：无效截面（开放/自交/多轮廓/内孔）、路径无效、路径不连续（定位“第 N 段边处断开”）、截面方向不兼容或内核失败。“应用为新体”写入当前工程新实体并置脏，可撤销。
- **限制**：放样/扫掠为直接实体，不记录为参数特征；若工程已有特征历史，应用会按 R18 规则分离历史。预览为同步计算。圆与矩形等不同边数轮廓不支持放样；相交/共边的垂直截面可能内核失败；闭合扫掠的重度自重叠未独立检测；无扭转/多路径/多截面控制。完整矩阵见 [S8 Windows 验证报告](docs/reports/s8-windows.md)。

### 对象外观与 3MF 输出（Windows 1.0.0）

- **外观**：每个实体有 sRGB 颜色（默认 `#4A90D9`）与材质名（默认 `ABS`）。按 `C` 或“文件 → 对象外观…”为当前实体选择颜色/材质预设，或直接编辑 `#RRGGBB` 与 UTF-8 材质文本（trim 后 1–64 字节，不含控制字符）；“应用外观”进入撤销历史并刷新视口颜色，不分离特征历史。活动实体显示自身颜色，其他实体按比例与灰混合以区分；隐藏/隔离/重命名/特征重建保留外观。工程副本保留历史与外观并赋新身份。
- **3MF**：“文件 → 导出 3MF…”输出全部可见实体（含颜色/材质）到 `.3mf`；隐藏与全隐藏不导出。包包含 `[Content_Types].xml`、`_rels/.rels`、`3D/3dmodel.model`，毫米单位，每对象独立网格与基础材料颜色（`#RRGGBBFF`）。参考网格复用三角剖分；精确体按精细偏差网格化。无可见对象或写入失败时报错且不破坏已有目标。
- **限制**：仅单基础色与单材质名（无贴图/PBR/透明/面级着色，无批量改色）；STEP/STL 不携带外观，导入 STEP 颜色不保留；3MF 仅 STORE 未压缩、无缩略图/组件/变换/生产扩展，第三方切片器导入未实测；`inspect3mf` 对真实切片器的额外元数据可能拒绝。完整验证与限制见 [S8 Windows 验证报告](docs/reports/s8-windows.md)。

### 工程缩略图（Windows 1.0.0）

- 手动保存（Ctrl+S / 另存为）成功后，应用离屏渲染当前视口并写入工程旁的 **BMP 缩略图 sidecar**：`<工程>.rad3d.thumb.bmp`（240×160、24 位、未压缩 BI_RGB，约 113 KiB）；不会拉伸相机画面，且捕获失败不会使保存失败（保留旧图）。自动保存到恢复区不生成缩略图，缩略图也不嵌入 `.rad3d`/3MF。
- 项目页（`P`）选中本地工程时，右侧显示 96×64 缩略图预览；无图、损坏或选中回收站/恢复候选时显示“无缩略图”占位。项目库复制/重命名/移入回收站/恢复会携带有效缩略图；孤儿/损坏 sidecar 不当作有效图，且可能阻止同名新建/恢复以免错误附着（与孤儿 `.bak` 策略一致）。备份回退沿用当前 sidecar，不随 `.bak` 回滚旧图。
- **限制**：未做可见桌面人工走查、GDI 对象泄漏压力/长时计数；`hasThumbnail` 对完整 BMP 结构严格校验（损坏/截断为空占位）；恢复候选/回收站条目不显示其内部缩略图；捕获失败无 UI 反馈；完整证据见 [S9 阶段 A 报告](docs/reports/s9-prelim.md)。

### 受限插件 API 原型（Windows 1.0.0，开发环境）

- 提供原生 DLL 插件原型（R21 P1，首版只验证开发环境扩展）：新增 `rad3d::plugins::PluginHost`（`scan`/`inspect`/`run`）与 C ABI v1（`rad3d_plugin_abi_version` / `rad3d_plugin_info` / `rad3d_plugin_run`）。插件只能通过受限 Host 表写日志、查询实体数、向**暂存副本**添加带名称/颜色/材质的基元（盒/圆柱/球，单次最多 16 个）；拿不到 `Document`/OCCT/文件接口。
- 加载时校验 ABI、结构大小、元数据、能力与最低宿主版本，捕获缺失导出/加载失败/逃逸 C++ 异常；失败运行不改变真实文档（体数/revision/undo/特征历史/序列化字节不变）；成功才提交并保留原撤销历史。**不是单步原子撤销**：每个基元添加与外观各占一步（示例三基元共 6 步），可在撤销栈中逐步回退。活动特征历史在成功运行后按既有直接建模规则分离，撤销全部插件步骤后恢复可重建。
- 示例 DLL `build/windows-x64/Release/rad3d_example_plugin.dll`（`com.rad3d.example.bracket`，生成三色支架：底板/凸台/球顶，含中文名称与材质）由默认构建产出；详细 API、测试钩子与限制见 [插件 README](plugins/example/README.md)。**安全边界**：进程内原生可信开发者代码，无沙箱/签名/权限隔离/商店/UI 入口；插件崩溃或死循环可拖垮宿主；仅 Windows x64 同 MSVC 工具链。

### 中英文界面与术语表（Windows 1.0.0，已完成）

- **语言选择**：默认简体中文；启动前设置 `RAD3D_LANG=en`（或 `en-US`）即英文；也可在文件菜单底部点“界面语言（中文 / English，重启生效）…”，设置保存到 `%LOCALAPPDATA%\Rad3D\ui-language.txt`（可用 `RAD3D_LANGUAGE_FILE` 覆盖完整路径），下次启动生效；`RAD3D_LANG` 优先于保存设置。非法环境变量/损坏设置回退并给出中/英文 warning（普通启动显示提示框）。切换仅影响界面文案，不改写实体/草图/特征/材质等用户数据。
- **覆盖范围**：`rad3d::i18n` 注册表（[i18n.hpp](core/include/rad3d/i18n.hpp)）承载 4 组 UI 文案（`core/i18n/strings_{core,sketch,features,projects}.cpp`，共 600 条 / 588 唯一键）：主窗口/面板/文件/测量、草图/工具、特征/外观/放样扫掠、项目页/缩略图。运行时控件、组合框、菜单、对话框、错误/反馈、自绘顶栏与底部提示均按当前语言生成；英文模式按长度重排部分控件并加宽顶部工具按钮。
- **验证**：中文 `viewer.windows` 238 项全部回归；英文 `viewer.i18n`（`--verify-i18n`）20 项 PASS：8 个 UI 状态、113 条可见控件文本无中文/全角残留、`missingKeys=0`；`geometry.i18n` 234 项。
- **术语与限制**：[术语表](docs/i18n-glossary.md) 299 条与一致性规则；“复制工程”=Duplicate（项目页）、工具“复制”=Copy；核心特征错误诊断统一为纯英文技术文本，旧工程/错误文本经 UTF-8 正确显示。语言切换重启生效；英文长文案在极小窗口/超长名称下仍可能被控件裁切，未做逐屏截图验收；未自动弹出逐项检查菜单/对话框（静态键覆盖审计 + 英文窗口控件扫描）；不含繁体/其他语言；用户数据与旧工程已存中文诊断不翻译；底层 OCCT 异常为英文。

### 自动保存、恢复与项目列表（Windows 1.0.0）

- **项目页**：按 P（或“文件 → 项目列表…”）进入左栏项目模式。活动工程列表显示修订号、旧版/损坏状态与备份可用性；输入名称后可新建、复制、重命名；同名（不区分大小写）会被拒绝并保留原工程。复制使用全新文档身份且写入新文件，原工程字节不变，副本编辑互不影响。
- **回收站与恢复**：选中工程点“移入回收站”会将工程与 `.bak` 移入项目目录的 `trash/` 并记录原名；选中回收站条目后可恢复，默认使用记录名，也可在上方名称框输入新名称后恢复。恢复与新建遇到同名均不会覆盖。
- **自动保存**：提交修改后约 1 秒启动自动保存（保证在 5 秒内），写入 `%LOCALAPPDATA%\Rad3D\recovery\<documentId>.rad3d` 与 sidecar，并保留上一快照 `.bak`。标题和底栏显示“有未保存的更改”“正在自动保存…”“已自动保存（尚未写入工程文件）”“自动保存失败，请检查磁盘”“保存中”“保存失败，工程未写入”“已保存”。自动保存不替代手动保存；手动保存成功后才清除本文档恢复候选。
- **恢复候选**：项目页下方列出恢复候选。选中后“恢复另存”会载入为未命名的脏副本，要求另存为新文件；“打开上次版本”打开 sidecar 记录的原始工程文件；“放弃恢复”删除候选及其备份。即使主快照损坏，也会尝试回退上一有效 `.bak`。
- **受保护保存与迁移**：v7 工程记录唯一 documentId 与 revision。Ctrl+S 保存会检查磁盘文件是否仍是打开/上次保存时的 revision 和身份；若外部已写入更新版本，则拒绝旧会话覆盖、显示保存失败并保留盘上新字节。每次覆盖前将上一有效版本备份为 `<工程>.rad3d.bak`，临时文件写入并落盘后原子替换；写失败、锁占用、损坏/未来版本目标都不会产生半成品或成功提示。打开损坏主文件且 `.bak` 有效时，会以未命名脏副本恢复并保留损坏原件与备份字节。v1–v6 工程只读载入，保存时要求另存为 v7 并保留原文件。
- **默认位置**：项目库在 `%LOCALAPPDATA%\Rad3D\projects`，自动保存恢复在 `%LOCALAPPDATA%\Rad3D\recovery`（可用环境变量 `LOCALAPPDATA` 重定向；测试使用独立临时目录）。目录不存在时自动创建；`.bak`/`.lock` 不出现在工程列表。
- S4 不包含：启动时独立全屏项目首页、项目标签、清空回收站、后台异步保存、多实例同时编辑同一工程；完整故障矩阵与限制见 [S4 Windows 验证报告](docs/reports/s4-windows.md)。工程缩略图已在 0.1.0 补齐（见上节）；界面中英文已在 1.0.0 完成。

### 异步预览、历史预算、精确测量与对象隔离（Windows 1.0.0）

- **异步预览与取消**：工具（`M`）与草图的成型预览在后台工作线程计算，界面在计算期间显示“正在计算预览…”，确认/返回与草图输入禁用，取消/Esc 始终可用。参数或工具改变、重新预览、关闭草图/工程开关会取消旧请求；只有最新参数、最新文档 revision 对应的结果会发布，过期结果不会重新启用确认。工具参数输入则在 120 ms 防抖开始前就立即取消在途预览；自动保存遇到预览在途会延后。OCCT 内核调用本身不可抢占：取消会阻止结果发布并让后续请求接管，但单个慢内核调用需先返回。
- **历史预算**：撤销/重做保留最近 50 个快照，同时受 128 MiB 保守负载估算限制；超出任一预算时从最旧快照裁剪，并至少保留一步撤销/重做。新提交清空 redo 分支并同步扣减其估算，undo/redo 后重新裁剪。快照间未修改实体仍共享几何负载；估算按拓扑/三角形数量计算，不是精确 BRep 字节数。
- **测量**：按 `D` 或顶部“测量 D”进入；`D`/Esc 返回，且保留进入前的选面/选边模式。两点距离依次点击两个可见精确实体的顶点（视口叠加橙色点与连线）；平行面距离依次点击两个平面，非平行时保留面 A 并提示重选，计算两平行面的垂直距离。结果、点坐标、面序号/所属实体/法向均以 `mm` 显示；2/3/4 位小数下拉只改变显示，不改变测量值或几何。“清除选择”重置本次选择。选边模式下闭合圆形边显示“圆直径”（2r），直线/弧边仍显示边长。
- **对象隔离**：对象列表下方为“隔离 / 隐藏 / 删除”。选中实体或草图点“隔离”只保留该对象可见，整次变更为一个撤销步骤；同一对象按钮显示“还原显示”，再次点击恢复隔离前的显隐集合。隔离另一对象时仍保留最初还原集合；隐藏、删除、新建、布尔、undo/redo 会清除隔离记忆。
- S5 不包含：布尔执行、保存/自动保存、导入与测量的后台化；多工作线程/可抢占内核；角度、体积、圆心距等更多测量对象与参考网格测量；多选隔离/独立隔离模式；Q01/Q02 性能基线。完整证据与限制见 [S5 Windows 验证报告](docs/reports/s5-windows.md)。

### 基础建模

1. 左栏选择长方体、圆柱体或球体，填写尺寸（0.001 到 100000 mm）和 XYZ 坐标（绝对值不超过 100000 mm）。长方体从最小角点沿正轴生成，圆柱从底面圆心沿 +Z 生成，球体使用球心。切换类型会重置尺寸并保留位置。每次创建生成新对象。
2. 从列表或视口单击一个面或边确定目标体 A。蓝色表示当前可见对象，灰色表示其他对象。列表编号区分同名对象。支持重命名、隔离/还原显示、显隐、删除和最近 50 步撤销重做；历史同时受 128 MiB 保守估算预算限制。
3. 从其余可见对象中选择工具体 B。并集、差集（A 减 B）、交集均以结果替换 A，默认移除 B。勾选保留后 B 会隐藏，可从列表重新显示。不相连的并集可能在一个对象中包含多个实体。运算失败或结果为空时保留原对象。
4. 试做贯穿孔时先隐藏安装板，创建原点处 40 × 30 × 20 mm 长方体，再创建底面圆心 (20, 15, −5) mm、半径 8 mm、高 30 mm 圆柱。选择长方体为 A、圆柱为 B，执行差集。可撤销后试用交集和并集。

### 实体变换与修饰

先从列表选中可见精确实体，再点顶部“工具”或在视口按 M。左侧下拉框切换工具。如果已在模型上选中边或面，工具会优先进入圆角或抽壳。STL 参考网格不能作为目标。

| 工具 | 参数和操作 |
|---|---|
| 移动、复制 | 输入 XYZ 位移（mm），或按住红 X、绿 Y、蓝 Z 箭头拖动。复制保留原件 |
| 旋转 | 选择世界 X/Y/Z 轴向，输入轴上一点及角度（度），也可拖动对应圆环。默认轴经过包围盒中心 |
| 镜像 | 输入平面上一点并选法向，例如选 X 且 X=30 表示关于 x=30 mm 镜像。默认保留原件 |
| 线性阵列 | 输入每步的 XYZ 偏移及总数。每个副本可独立操作 |
| 圆周阵列 | 输入轴上一点、轴向、每步角度和总数。总数含原件，范围 2–100。均布 6 个时填 60° 和 6 |
| 圆角、倒角 | 在目标上点边，再输入半径或等距倒角距离（mm）。点“添加选择”可继续选边，再点相同边可移除 |
| 抽壳 | 选择要去掉的开口面并输入正壁厚（mm），向内偏移。支持继续添加开口面 |

拖动时视口即时更新，松开后重算精确几何。数值修改停顿约 120 ms 后触发后台预览，计算期间显示“正在计算预览…”，确认按钮禁用，Esc 可取消。连续修改只保留最新请求，旧参数或旧 revision 的结果不会替换当前预览；取消后文档不变。按 F 适配预览。确认后才改变文档，整次操作可一次撤销。参数无效时禁用确认，可以改值重试。保存后重开保留几何结果，不保留参数历史。

| 操作 | 效果 |
|---|---|
| 右键拖动 / 中键拖动 / 滚轮 | 旋转 / 平移 / 指针处缩放 |
| 1 / 2 | 切换选面或选边，清除原有选择 |
| 悬停、左键单击 | 预高亮、单选；底栏显示面积、边长或圆直径 |
| 单击空白或 Esc | 清除选择 |
| G / F | 切换 XY 网格 / 适配模型 |
| T / H | 俯视 / 等轴测并适配 |

在有 OpenGL 桌面的 VS 开发者终端执行以下命令可复验。普通构建默认不运行需要图形环境的测试。

```powershell
cmake --preset windows-x64 -DRAD3D_VIEWER_TEST=ON
cmake --build --preset windows-release
ctest --preset windows-release
```

viewer.windows 创建隐藏的原生视口，发送窗口和面板消息，验证相机、拾取、对象管理、三种布尔运算、独立草图、几何约束、多轮廓内孔、拉伸合并、贯穿切除、从空白完成的样件 A、S4 项目页/自动保存计时/备份回退/回收站恢复/旧写入拒绝/写失败状态/恢复候选导出、S5 异步工具/草图预览、最新请求与旧修订丢弃、取消、两点/平行面/圆直径测量、对象隔离与还原、预览在途时延后自动保存、S6 新约束 UI/双对象选择/角度/半径输入/圆/同心/相切与 DOF 标题、S7 特征页列表/参数重建/圆角半径重建/断引用失败保留模型/视口重选引用与恢复、S8 放样/扫掠预览与应用、断开路径定位、外观预设/自定义 UTF-8 材质、外观 undo/redo、隐藏过滤的 3MF 导出回读，以及 S9 缩略图生成/像素/相机不变/保存失败旧图保留/项目页预览/复制重命名回收恢复/损坏占位/释放；写入 viewer.log、iso.png、face.png、modeling.png、s3-through.png、s3-multi-hole.png、s3-sample-a.png、s3-sample-a.rad3d/.step/.stl、bmp 缩略图等文件。S4 使用 `build/windows-x64/s4-ui`、S5 使用 `build/windows-x64/s5-ui`、`verifyThumbnail` 使用 `build/windows-x64/r20-thumbnail-ui` 独立临时目录并在测试末尾清理；`features_projects` 使用 `build/windows-x64/features-projects-test` 并在结束时清理；R20 窗口测试的临时 3MF 在结束时删除。每次运行覆盖这些本地构建产物；截图用于人工检查颜色和网格，自动断言覆盖相机变化、几何测量、STEP 回读和 STL 三角形回读。

`viewer.i18n`（`Rad3D.exe --verify-i18n`）以英文启动原生窗口，在普通工作区/草图/工具/测量/项目/特征/外观+错误反馈/放样扫掠 8 个状态扫描全部可见控件文本（跳过承载用户数据的 Edit/ListBox），确认无中文/全角残留、每状态确有控件被扫描、无缺失翻译，写入 `viewer-i18n.log`（20 项 PASS，113 条控件文本，missing=0）。

[产品需求](docs/01-product.md) · [技术架构](docs/02-architecture.md) · [开发计划](docs/03-roadmap.md) · [Windows 验证记录](docs/reports/m0-windows.md) · [S3](docs/reports/s3-windows.md) · [S4](docs/reports/s4-windows.md) · [S5](docs/reports/s5-windows.md) · [S6](docs/reports/s6-windows.md) · [S7](docs/reports/s7-windows.md) · [S8](docs/reports/s8-windows.md) · [S9 最终报告](docs/reports/s9-windows.md) · [1.0.0 发布说明](docs/releases/1.0.0.md) · [CHANGELOG](CHANGELOG.md)

## Windows 一键构建

安装 Visual Studio 2022 Build Tools 的 C++ 桌面工具、MSVC v143、Windows SDK、CMake 3.25 以上。需要 PowerShell、curl.exe 和支持 bzip2 的 tar.exe。在项目根目录执行

```powershell
.\scripts\windows.ps1
```

首次执行从 conda-forge 下载并校验 micromamba，按 [win-64 锁定文件](scripts/occt-win-64.lock) 创建项目内环境。脚本自动定位 VS 和 CMake，重新配置并清理重编 Release，最后使用 CTest 运行全部测试。依赖缓存完整后可用 `.\scripts\windows.ps1 -Offline`。脚本不修改系统 PATH。锁文件变更或安装中断时，先将旧的 .deps/occt 目录移出再重试。

## 日常增量开发

使用提供 cmake 和 ctest 的 VS 开发者终端，首次执行上述脚本后可运行

```powershell
cmake --preset windows-x64
cmake --build --preset windows-release
ctest --preset windows-release
```

可打开 `build/windows-x64/Rad3D.sln`。Windows Release 主程序在 build/windows-x64/app/1.0.0/Release/Rad3D.exe，请通过 Rad3D.cmd 启动；示例插件在 build/windows-x64/Release/rad3d_example_plugin.dll。CTest 自动配置运行库路径。直接运行 rad3d_verify.exe 时需在当前进程 PATH 前加入 .deps/occt/Library/bin，参数为 plate、step、modeling、tools、sketch、sketch_objects、constraints、constraints_r17、constraints_io、features、features_io、features_projects、advanced、threemf、appearance_io、regions、s3、s4、s5、projects、recovery、preview、plugins、i18n、files 或 invalid。测试会覆盖固定名称的样件，建议通过 CTest 在构建目录运行。

- [公共接口](core/include/rad3d/solid.hpp) 使用毫米，公开不可变实体句柄和尺寸、体积查询。
- [几何实现](core/geometry/solid.cpp) 负责实体有效性、布尔切孔、圆角及 STEP 交换。
- [回归程序](tests/verify.cpp) 以样件 A 的解析值校验结果。
- build 和 .deps 均为本地产物。核心静态库仍依赖 OCCT 动态库，不能单独分发。

移动端需另行交叉编译 OCCT。当前锁文件只适用 Windows x64，开源授权与再分发材料需在发布前复核。

## 1.0.0 发布与便携包

`.\scripts\release-windows.ps1` 会执行配置/Release 构建/全量 CTest，并把主程序、全部 OCCT 运行库 DLL、示例插件、便携 `Rad3D.cmd`、文档、样例（3MF/BMP/工程）与 `SHA256SUMS.txt` 组装到 `dist/Rad3D-1.0.0-windows-x64/`，打包为 `dist/Rad3D-1.0.0-windows-x64.zip`。解压后双击包内 `Rad3D.cmd` 即可运行（无需仓库或 `.deps`）。发布检查清单、真实平台声明与所有已知限制见 [docs/releases/1.0.0.md](docs/releases/1.0.0.md) 与 [S9 最终报告](docs/reports/s9-windows.md)；**Android/iPad 不在 Windows 开发包范围**；历史版本 1.0.0 未附许可证文件。当前源码许可见 [MPL-2.0](LICENSE)，后续发布仍需核查第三方组件的再分发条件。
