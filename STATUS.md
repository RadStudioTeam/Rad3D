# Rad3D 当前状态（2026-12-22）

[移动端完成度复核与下一阶段交付计划](docs/07-mobile-delivery-plan.md) · 优先完成 iPad 人工建模、文件交付和恢复验收，同步规划 Android 真实工程编辑。

**当前里程碑：iPad 可独立完成真实建模与文件交付。** 产品是通用建模工具：空白 XY 草图 + 草图/约束/尺寸/拉伸/切除/旋转/圆角/倒角/抽壳/推拉/变换/布尔；安装板 A/B/C 只作验收样件，**预制板框和安装板向导已从产品 UI 移除**（仅保留自动测试夹具，见 [方向纠正报告](docs/reports/ipad-general-modeling-direction.md)）。通用建模 A 自动路径（空白→矩形→拉伸→顶面圆→贯穿→四边圆角→测量→撤销重做→保存重开→导出）与 B 首轮（英寸 STEP 导入→副本切槽→隐藏原件→仅导出新体）已在模拟器和 Air M4 真机通过；STL 已由独立切片器 Bambu Studio 回读并切出 G-code，A 与 B 的 STEP 已由独立 Gmsh 回读实体数/包围盒/体积；人工 Apple Pencil、真实系统文件选择器、多实体/真实第三方 STEP、异构 CAD 内核回读和性能仍待验收。

M0/M1 首轮已落地：新增共享 C++20 直线拖动与吸附层、主机交互回放、iPad 回放对照和适配器专项测试；默认只接管单个已选直线的拖动，其余操作保留 Swift 路径。当时验证：主机 `interaction.replay` 通过，macOS 核心 CTest **28/28**（M4 后为 34/34），iPad 模拟器完整自检通过，iPad Air 11 英寸（M4，iPadOS 27.2.1）重新安装签名 Debug 版后通过 kernel（含 `replay=ok`）、Metal 拾取、工程重开与 UI-flow 自检。M0/M1 本身不含 Android；真实 Apple Pencil 事件、手感和性能测量未覆盖。范围、限制与回退见 [M0/M1 报告](docs/reports/m0-m1-interaction.md)。

M2 首轮 Android 最小验证已完成于 Android 15（API 35）arm64 模拟器：用同一顶层 CMake 构建 `rad3d_interaction` / `rad3d_core` 并链接 Android OCCT，Gradle Debug APK 经 JNI 完成共享直线端点拖动、吸附、提交、核心 v7 工程保存并重开、一次撤销、取消和旧 revision 中止；带历史样本的合成 `TOOL_TYPE_STYLUS` View 探针通过。未验证 Android 实体触笔设备、掌触、压力/倾角/悬停、真机延迟、旋转分屏或跨端互读；本机没有 Android 实机。Android 端暂不编译依赖 NDK 27 不完整 `std::stop_token` 的异步 PreviewJob。详情、命令和失败记录见 [M2 报告](docs/reports/m2-android.md)，构建入口见 [apps/android/README.md](apps/android/README.md)。

M3 共享交互迁移已完成：共享 `rad_motion_update_v1` 覆盖端点传播、多选成组平移、H/V/coincident、弧/圆拖动与吸附滞回；`rad_measure_edit_v1` 覆盖弧半径/扫角/弧长/坐标/方向及长度/圆半径 dimension；`recognition.cpp` 是笔迹识别与实时弧 tracker 的完整 C++ 端口（Swift 旧算法已删除）；`rad_pick_v1`/`rad_selection_toggle_v1`/`rad_measure_*_v1` 提供命中、选择与标注锚点；`rad_slot_profile_v1` 生成腰形槽并复用既有共享路径（`--show-slot` 截图见 [m3-slot.png](docs/references/m3-slot.png)）。iPad 默认交互路径已使用这些共享实现，旧 Swift `SketchMotion`/`EdgeMeasurements.legacyCommand` 仅作回退保留。Android arm64 编入同一 `rad3d_interaction`，原生探针通过 `PASS m3 selection=1 measure=1` 与 `PASS m3 motion=1 edit=1 recognition=1 slot=1`。M3 交付时验证：主机 interaction CTest **6/6**，macOS CTest **33/33**，iPad 模拟器完整套件通过（含 `verifySharedSelection`/`verifySharedMeasure`/`verifySharedSlot`、拖动/组移动/弧变径/数值 inspector/识别），Android 模拟器 M2 自检 + M3 探针 + UI 探针通过，iPhoneOS Release 编译通过。**M3 交付时边界：Android 交互画布仍是 M2 最小直线草图，未接多选/弧/笔迹/数值 UI；Android 实体触笔、iPad 真机复测和跨端互读当时未验收；腰形槽没有常驻工具栏入口。** 详见 [M3 完成报告](docs/reports/m3-shared-interaction.md) 与 [第一阶段报告](docs/reports/m3-shared-hit-selection.md)。

M4 共享层、自动互读与 iPad 真机自动验收已完成（**产品级 M4 移动验收仍未完成**）：`solid_interaction.h/.cpp` 提供共享三维选择 tap/单多选、ID 裁剪最近点和面推拉投影/取整；iPad `Selection.tap`、`Viewport.pick` 最近点与 `FaceDrag` 已走同一 C ABI，Metal ID/depth、手势与渲染留在平台。`InteropCheck.swift`（iPad `--verify-interop`）与 Android `mode=interop`/`nativeInterop` 通过同一 C API 完成 `.rad3d` 新建、板件编辑（切孔/圆角）、回存、重开和自由建模文件读取/回存；`./scripts/test-interop.sh` 自动跑通 A–G（24000→23528.761102→23482.407105 mm³，含 Android 新建→iPad 重开与 iPad 自由建模→Android→iPad），并新增 `interaction_bench` 主机共享数学量级基线（不替代真机性能）。**iPad Air 11-inch (M4)、iPadOS 27.2.1 真机**已重建/安装 Debug 版并通过 kernel、pick、reopen、ui-flow 全套自动检查（含 `pushPull=ok`、`projection=true`）以及真机 `--verify-interop` 新建→打开 Android 工程编辑→核验→回存；Android 模拟器验证了真机回存文件。当前验证：主机 interaction CTest **7/7**（新增 `interaction.solid3d`），macOS CTest **34/34**，iPad 模拟器全套，Android `PASS m4 solid3d=1` + M2/M3 全部探针，自动互读脚本，iPhoneOS Release 编译。**边界：iPad 真机为自动/合成输入验收，未做人工 Apple Pencil 触控、手感或系统文件选择器；仍没有 Android 实体触笔和真机 Q01–Q06/60 FPS/P95/长稳性能；Android 画布仍是 M2 最小直线草图，互读编辑是 C ABI 板件步骤，自由建模文件 Android 仅读/回存；旧 Swift 回退代码未删。** 详见 [M4 报告](docs/reports/m4-shared-picking-interop.md) 与 [iPad 真机验收报告](docs/reports/ipad-m4-device-acceptance.md)。

iPad 文件交付与 R01 本地工程管理增量已完成（自动部分）：文件菜单新增「另存到「文件」…」（独立临时 `.rad3d` 副本交给系统选择器，不改原工程关联）与「从「文件」导入工程…」（校验后复制进应用 `Projects`，同名自动 `-导入N`，不改源文件）；「打开本地工程」改为工程子菜单，支持复制（`-副本N`）、重命名（同名拒绝，不覆盖）、移入 `.trash`（当前工程有未保存修改时拒绝）与「回收站 → 恢复」（冲突 `-已恢复N`）。新增 `--verify-file-delivery` 夹具，覆盖外部副本写出/回读/导入、同名冲突、复制/重命名/回收站/恢复、长中文名、非法文件、已存在覆盖、过期 revision、只读目录、恢复副本和 STEP/STL 导出文件生成，并接入 `test-ipad.sh` 与 `test-ipad-device.sh`。**iPad Air 11-inch (M4) 真机**重新构建/安装后 kernel、pick、reopen、`PASS fileDelivery export=1 readback=1 import=1 collision=1 copy=1 rename=1 trash=1 restore=1 invalid=1 overwrite=1 stale=1 readonly=1 recovery=1 step=1 stl=1`、ui-flow 全部通过（`build/ipad-device/B6EBA169-881C-4B72-B9D7-C103167EA6AC/`）；iPad 模拟器全套也通过。真机首跑曾因 `/var` 与 `/private/var` URL 字面比较导致 `FAIL delivery project trash`，改用解析符号链接后的规范路径比较后通过。**仍未完成**：人工实际点击系统 Files picker/工程子菜单/重命名/回收站（打开/取消/选择位置/同名/脏状态）、真实磁盘满/后台中断、空回收站/永久删除/工程页缩略图、B/C 全任务与性能；独立回读后续已补 STL（[Bambu Studio](docs/reports/ipad-independent-readback.md)）与 STEP（[Gmsh](docs/reports/ipad-independent-step.md)），均非异构内核。见 [文件交付首轮报告](docs/reports/ipad-file-delivery.md)、[iPad 本地工程管理首轮](docs/reports/ipad-project-management.md) 与 [移动端交付计划](docs/07-mobile-delivery-plan.md)。

通用建模 A 样件端到端自动验收已完成：新增 `--verify-general-modeling`，从空 `PlateSession`/空白 XY 草图开始，不调用安装板向导或 `rad3d_create_mounting_plate`/`rad3d_plate_next`，用产品 UI 同一组 `ContentView` 状态方法完成 80×50 自由矩形→6 mm 拉伸→选顶面建圆草图（Ø10，面坐标 40,25）→贯穿切除→四竖边 R3 圆角→厚度/孔径测量→撤销重做→保存重开→STEP/STL 导出。随后追加 C 首轮：对四竖边提交 100 mm 过大圆角被拒绝且 revision/特征数/体积不变；有效 pushpull +1 mm 后 `runModel` 内自动检查点完成（真机 `autoSaveSeconds=0.043`、模拟器 0.049，<5 s）；新的 `PlateSession` 从 `.recovery` 读回 7 mm 状态并导出非空 STEP。输出 `PASS generalModeling freeBlank=1 ... invalidFillet=1 historyUnchanged=1 autoSave=1 recovered=1 cExport=1 autoSaveSeconds=0.043 volume=23482.407105255377`；随后脚本以新应用进程运行 `--verify-crash-resume`，经恢复副本同一 `loadProject` 路径加载 7 mm 状态并导出，输出 `PASS crashResume recovered=1 volume=27396.14162279794 export=1`。`--verify-undo-depth` 再验证 30 次 pushpull 编辑后连续 30 次撤销（回到 24000 mm³）和 30 次重做（回到 144000 mm³），真机 `editSeconds=1.27 undoRedoSeconds=2.54`。独立切片器 Bambu Studio 02.09.01.70 回读通用 A 的 STL：`manifold=yes`、1 个 part、524 facets、80×50×6 mm、网格体积 23482.912 mm³（与 B-rep 差约 0.002%），并成功切片 30 层生成 403386 字节 gcode（输出 `PASS independentReadback ... slice=ok`）；独立 Gmsh 4.15.2 回读 A 的 STEP 为 1 个实体/包围盒 80×50×6/体积 23482.407105 mm³，回读 B 仅新体 STEP 为 1 个实体/包围盒 60,0,0→110.8,25.4,6.35/体积 7558.532 mm³（输出 `PASS independentStepReadback ...`）。iPad 模拟器与 Air M4 真机（`build/ipad-device/9DF1F1F4-4983-4238-AEC2-EBF488D9F337/`）均通过。**这是 ContentView 状态方法级验收，不是真实 Apple Pencil 事件/手感、真实 UI 取消/写盘中途强杀、系统 picker 或异构 CAD 内核验收**；见 [通用建模 A 报告](docs/reports/ipad-general-modeling-a.md)、[C 首轮报告](docs/reports/ipad-general-modeling-c.md)、[跨进程恢复](docs/reports/ipad-crash-resume.md)、[撤销深度](docs/reports/ipad-undo-depth.md)、[独立切片器回读](docs/reports/ipad-independent-readback.md) 与 [独立 STEP 回读](docs/reports/ipad-independent-step.md)。

B 任务首轮完成（自动部分）：新增共享 C ABI `rad3d_import_step` 与 iPad 文件菜单「导入 STEP 模型…」（导入前确认多实体将展开、装配树/实例约束/PMI 不保留）；`docs/examples/inch-plate.step` 是 OCCT 写入的 2×1×0.25 英寸板，导入后 50.8×25.4×6.35 mm / 8193.532 mm³（单位换算由 OCCT 完成）；`inch-pair.step` 为两块英寸实体，导入为 2 个独立 body、体积和 10241.915 mm³ 且位置保持到 mm（中心 25.4,12.7,3.175 与 88.9,6.35,3.175），主机 `Solid::importStep` 断言覆盖。新增 `--verify-step-import`：导入→复制（+60 mm X）→副本顶面 20×5 草图→贯穿槽→隐藏原件→仅导出新体→重新读回导出文件为 1 个 7558.532 mm³ 实体，源文件字节不变；输出含 `multiImport=1 multiBodies=2 multiVolume=10241.914999999999`。iPad 模拟器与 Air M4 真机通过（`build/ipad-device/9DF1F1F4-4983-4238-AEC2-EBF488D9F337/`），主机 CTest `35/35` 含 `geometry.step_import`。**仍未完成**：真实 Files picker/确认框人工点击、复杂真实第三方装配 STEP、非 Bundle 源文件不变、人工触笔 B 与独立 CAD 回读；见 [B 首轮报告](docs/reports/ipad-step-import-b.md)。

Apple Pencil「直线 / 弧」现在会在落笔过程中识别弯曲并显示圆心、半径与圆心角。识别后保留起点和初始切线，移动笔尖改变终点，圆心沿起点法线移动。接近整圆时保持半径以减小抖动。模拟器与 iPad Air M4 已用合成轨迹验证顺逆时针、90°、180°、270°、340°、变径、回拖和闭合成圆。手写触发阈值及延迟待实测。

Windows x64 为开发验证基线。iPad 已接入 OCCT，模拟器与 iPad Air 11 英寸（M4）真机自检通过；Android 已通过 M2/M3/M4 模拟器共享交互与 C ABI 互读自检、实体触笔待验证，iPad 尚未发布。

产品需求（[docs/01-product.md](docs/01-product.md)）明确：

- 目标平台是 **Android 平板与 iPad**；Windows 仅用于开发验证（[:7](docs/01-product.md#L7)、[:19](docs/01-product.md#L19)）。
- **0.1 技术原型要求真机**完成安装板建模与导出（[:15](docs/01-product.md#L15)）；**0.5 MVP 要求双端完成 P0**（[:16](docs/01-product.md#L16)）；**1.0 在双端质量验收之后**（[:17](docs/01-product.md#L17)）。
- 技术架构为 Android Compose + JNI、iPad SwiftUI/UIKit + Objective-C++、共享 C ABI / ARM64 内核（[docs/02-architecture.md](docs/02-architecture.md)）。

因此：

1. 仓库中的 Windows 程序（`apps/windows`、`dist/Rad3D-1.0.0-windows-x64.zip` 等）**不能算作 Rad3D 1.0**，也不能算 0.1 移动原型；它是 Windows 开发验证基线。
2. 此前把 Windows 构建标为 `1.0.0` 并标记目标完成的结论**已撤回**；`docs/releases/1.0.0.md`、`CHANGELOG.md` 与 S9 报告中的“1.0.0 发布”仅保留为 Windows 开发基线记录，不再作为产品版本声明。
3. iOS 27.3 SDK 的 iphoneos 和 iphonesimulator 各构建 27 个 arm64 OCCT 8.0.2 静态库，均已链接 Rad3DiPad Release。iPad A16 模拟器从 SwiftUI 经 Objective-C++、C ABI 调用真实内核，连续 10 轮建板、体积校验、撤销和重做通过，结果为 1 个实体、23482.407105255374 mm³。签名 Debug 版在 iPad Air 11 英寸（M4，iPadOS 27.2.1）上通过相同的内核自检、自由建模、恢复副本、重开改参及 STEP/STL 导出回读。Android 待验证。
4. arm64 Mac 搭配 Xcode 27.3、CMake 4.5.2、Homebrew OCCT 8.0.2 和 RapidJSON 1.1.0，当轮 CTest **27/27** 通过；2026-12-22 加入 `interaction.replay` 后为 **28/28**。`geometry.sketch_api` 覆盖独立草图对象 CRUD、约束求解、尺寸驱动重建、单步撤销与保存重开；`geometry.mobile` 覆盖 10 轮创建、体积、撤销、重做和销毁。Windows 插件及 Win32 文件锁争用测试未在 Mac 执行。

iPad Air M4 上的签名 Debug 版已集成 Apple Pencil 单平面推拉。自动化用已打孔并倒圆的 6 mm 安装板验证向内切除 1 mm 的预览、放弃、向外拉伸 2 mm 并保存。重开后将推拉改为 −1 mm，体积与 5 mm 厚样件一致。Metal 拾取和拖动投影换算通过，尚未用实体笔验证触感。Mac 回归另覆盖六向推拉、无效距离、撤销与重做。

最新一轮（[iPad 工作区与草图对象阶段](docs/reports/ipad-sketch-workspace.md)）把 Shapr3D 式画布中心工作区接入 iPad：

- 左右浮动工具栏取代底部密集建模按钮；草图与三维状态各有独立工具集，画布底部只为提示与参数编辑保留位置。
- 可点击视角立方体支持六个正视方向，并与顶/底/前/后/左/右按钮共用相机状态；三维视口与画布统一为深色主题。
- 草图支持 Apple Pencil 自动识别直线/圆弧/整圆、多轮廓连续绘制、H/V 自动约束、水平/竖直/重合/等长/平行/垂直/同心/相切约束，以及约束列表移除。「直线/弧」默认按落笔点→当前点生成两点直线并实时显示长度；路径去抖后比较可见弯曲量、圆弧/直线残差并校验同一拟合圆上的起点/中点/终点，端点不单独网格吸附，保证重建弧与手绘轨迹一致（含带笔迹抖动的弧），闭合环识别为圆。完成的直线/圆显示可点按尺寸标签，点按即可修改。
- 尺寸标注就地绘制长度与半径，支持输入驱动几何；被拉伸特征引用的草图修改尺寸后会重建实体，并可作为单步撤销恢复。
- 草图是独立文档对象：可命名、复制、重命名、显隐、删除、重开编辑；退出草图后可见轮廓叠加在三维画布上，已引用草图不能单独删除。核心通过新 C ABI（`rad3d_sketch_next` / `rad3d_sketch_form` / `rad3d_sketches_json`）向 Swift 暴露这些能力。
- 空工程默认进入空白 XY 草图；产品 UI 不提供预制板框/安装板向导，安装板 A/B/C 只作验收样件与自动测试夹具。支持本地保存、重开、独立恢复副本和 STEP / STL 导出。模拟器用矩形拉伸、面上圆贯穿和四边圆角生成同体积样件，验证了重开、修改圆角和孔径、撤销及恢复副本读取。自动化通过模型命令与 UI 状态流驱动，尚未测试物理笔触手感。

上一轮验证（2026-12-21）：Mac CTest 27/27；模拟器 Release `test-ipad.sh` 通过内核、Metal 拾取、重开和 `ui-flow` 自检；iPad Air M4 真机 `test-ipad-device.sh` 通过同一套检查与 UI-flow：独立草图复制/重命名/显隐/删除、4 条约束、尺寸 100→120 重建及撤销、视角立方体状态、约束草图成型 100×50×6＝30000 mm³。真机截图见 [草图约束](docs/references/device-constraints.png)、[三维工作区与草图叠加](docs/references/device-workspace.png)、[对象与历史](docs/references/device-library.png)。剩余：修剪/延伸、角度输入 UI、面关联参数重定位、导入、工程管理与真机性能基线仍待完成；真实触控、Apple Pencil 手感、系统文件交付仍待人工实测。

模拟器自检通过三步提交、预览丢弃、确认复用、撤销和重做。终止应用后重新打开中文名工程，STEP 与 STL 回读通过。macOS 27 项回归包含 Apple 保存锁争用、同名拒绝和过期保存保护。键盘及手势操作、系统文件选择器交付与取消待复核。

iPad A16 模拟器 Metal 自检已从六向命中不同面，测得板厚 6 mm、孔径 10 mm、圆角切点间距 74 mm，复核了双面间距和孔径截图。同一组 Metal 检查在 M4 真机上通过。真实触控、Apple Pencil、系统文件交付和性能基线仍待验证。
