# Rad3D 移动端交付计划与完成度复核

复核基线为 `33c5666`。沿用 [iPad 优先顺序](05-ipad-plan.md) 和 [产品验收标准](01-product.md)。本计划把 M4 尚未签收的工作拆成可独立验证的交付项，阶段编号仅用于排期。

**近期目标是让使用者拿 Apple Pencil 从空白工程用通用建模工具完成安装板 A 的验收样件，交付可用文件，并在失败后恢复。** 不提供预制板框或模板入口；A/B/C 仅作验收样件，必须由通用草图、拉伸、面草图、切除、圆角、测量等工具完成。Android 首先验证真实工程可安全打开和编辑。两端都能独立完成 A、B、C 后，再判断移动产品是否具备试用条件。

> **范围澄清（2026-12-22，按用户反馈）**：产品目标是**通用建模工具**；安装板 A/B/C 只是验收样件，不是预置模板。iPad 产品 UI 不提供安装板向导/预制板框；该向导已从「输入」菜单移除，相关核心命令与旧样例仅保留为自动测试夹具。下文“完成 A/B/C”均指从空白工程用通用草图、拉伸、面草图、切除、圆角、测量等工具完成，不依赖模板或向导，见 [方向纠正报告](reports/ipad-general-modeling-direction.md)。

## 1. 完成度与证据

| 范围 | 已确认 | 还缺什么 |
|---|---|---|
| 桌面 | [Windows S9](reports/s9-windows.md) 记录 1.0.0 开发基线 | 本轮未重建 Windows。桌面版本不计入移动发布进度 |
| 共享核心 | 本轮 macOS 构建及 34 项测试通过，包含交互、几何、约束、工程与交换。独立交互构建 7 项通过，已包含在 34 项内 | 真实事件、渲染、文件选择器与设备性能须分开测 |
| M0–M4 交互 | [M3](reports/m3-shared-interaction.md) 和 [M4](reports/m4-shared-picking-interop.md) 已交付共享选择、运动、数值、识别、槽、三维选择和推拉投影。核对了 iPad 的 SharedSelection、SharedMotion、SketchModel 和 Viewport 调用点 | 仍有 Swift 兜底。需记录实际触发路径和差异 |
| iPad | [既有真机记录](reports/ipad-m4-device-acceptance.md) 覆盖 Air M4 自动检查与文件往返。I6/I7 主体已有，草图、成型、尺寸重建及撤销可作为起点 | I4 文件交付、I5 人工操作、I6 分屏、I7–I10 全项覆盖和 I11 性能未签收 |
| Android | [M2](reports/m2-android.md) 有模拟器直线拖动、提交、保存、重开和撤销。M3/M4 通过 JNI 原生探针 | 实体笔、复杂草图编辑、三维视口及日常文件工作流缺证据或未接入 |
| 双端 | A–G 脚本验证 C ABI 文件读写、板件编辑及自由工程回存 | 脚本的 A–G 是文件步骤。产品任务 A/B 要求两端分别创建、修改、交换并独立回读，另需执行恢复任务 C |

### 最先要解决的 Android 限制

[JNI 的 reloadSketch 和 reshape](../apps/android/native/rad3d_jni.cpp) 按固定名称 `M2 Android` 查找和写出草图，拒绝约束与非普通直线。[NativeEngine](../apps/android/app/src/main/java/org/rad3d/android/NativeEngine.java) 的编辑入口集中在单边拖动。即使文件通过互读脚本，画布也可能无法编辑。先修复读写范围，再开放工具，避免回存丢失未显示的内容。

2026-12-22 首轮已修复固定名称限制：任意名称、无约束、普通直线且未被 feature 引用的草图可按其 id/name/plane/visible 打开、reshape、保存重开，其他草图/实体保持不变（Android 15 API 35 模拟器 `PASS m2 readScope=1 arbitraryName=1 otherSketch=1 refusedArc=1`）。含弧/圆草图仍拒绝（`refusedArc=1`）；被引用/受约束的普通直线草图可只读展示且禁止编辑/undo（`readOnlyRef=1 readOnlyConstrained=1`）；无草图列表/多草图选择 UI 与完整往返仍待办，见 [Android 首个编辑范围](reports/android-read-scope.md)。

## 2. 首轮工作清单

按一名全职开发、设备可用估算，首轮先投入 5 个开发日。以下是时间预算，缺陷修复按实测重新排期。若有独立 Android 开发，可同时启动第 3 节的 Android 工作。

| 日程 | 负责角色与操作 | 当天交付和判定 |
|---|---|---|
| 第 1 日 | iPad、QA 固定构建与样件，重跑模拟器和真机自检，核对默认共享路径。为每条 R01–R16 建双端记录 | 保存版本、通过项、失败步骤及未测项。先排除构建或样件漂移 |
| 第 2 日 | QA 真人持笔从 XY 空白画矩形、拉伸、顶面画孔、贯穿、选四边圆角、测量、撤销重做。另测直线抖动、浅弧、掌触、导航中断及左右手 | 每个误触记录工具、视角、期望与实际结果。优先把重复误判简化成合成回放 |
| 第 3 日 | iPad、QA 用系统文件选择器完成保存、取消、重开、STEP/STL 交付，独立 CAD 与切片器回读 | 记录单位、尺寸、体积、网格检查和工具版本。取消不报成功，原件不变 |
| 第 4 日 | 核心、iPad 执行 C，注入保存失败、过期预览和后台中断。采集首轮 Q01/Q02，执行 30 分钟编辑 | 报告分位数、样本量、峰值内存、撤销深度和最近完整恢复点。缺采样点先补计时 |
| 第 5 日 | 全员复盘，优先修复丢数据、错误几何、崩溃、误提交，回放后复测原操作 | 提交首轮验收报告、最小回归和剩余工作估算。未通过项保留为阻塞，不能按日期自动结项 |

缺设备时先做合成回放、文件失败注入、Android 快照测试和计时接入，人工项仍记待测。首轮结束按实际耗时、缺陷和设备等待分别估算后续阶段。

## 3. 后续交付顺序

| 工作包与依赖 | 负责角色、范围 | 退出条件 |
|---|---|---|
| ① iPad 补齐首轮阻塞 | iPad、核心、QA 复核 I5–I10。按 A/C、B、剩余 P0 顺序修复，覆盖分屏、项目管理、单位转换和对象引用 | 人工 A/B/C 通过，独立回读达标。单独列出尚缺的其他 R 项 |
| ② Android 文档与输入，可独立开始 | Android、核心先在实体笔设备重跑 M2。将活动草图按 ID 读取，展示版本化快照，保留名称、平面、图元、约束和其他对象。用已有核心命令提交，接入共享 JSON 回放 | 改名、多草图、含弧和约束的工程能识别。首版只开放已验证的编辑，其他明确只读或拒绝。编辑一个对象后重开，其余对象语义一致 |
| ③ Android 草图，依赖② | Android、交互按点选与多选、拖动、尺寸、笔迹和槽的顺序接入共享接口。补标注布局、吸附、约束反馈、撤销重做 | 真实 View 中完成矩形、圆、弧、尺寸修改和组移动。保存后两端核对几何、约束、选择失效和历史行为 |
| ④ Android 三维与文件，依赖③ | Android、视口、核心建立渲染、ID/深度拾取和手势，接共享选择与推拉。先做拉伸、切孔、圆角和测量，再补剩余 P0、项目页、系统导入导出和恢复 | Android 独立通过 A/B/C。隐藏对象不可选，失败预览不写入，重开无数据丢失 |
| ⑤ 双端联测，依赖①④ | QA 在两个方向分别新建、交换、修改、另存、送回并继续编辑。加多草图、约束、特征引用、旧版、损坏和未来版本文件 | 产品 UI 与脚本分别归档，R01–R16、Q01–Q06 均有双端结论。未达标项阻止移动验收签收 |
| ⑥ 候选版，依赖⑤ | 核心与平台复核 R17–R21 的移动覆盖，补参数重建与断引用、放样扫掠、材质与 3MF、双语及扩展。复查升级迁移、签名、许可、隐私和回退 | 按目标版本复跑全套样件，列出支持设备和已知问题，分发另行授权 |

每项需求按平台分别记录「未接入、已实现、自动通过、人工通过、阻塞」。R01/11/13/14 核对项目、对象、历史、恢复，R02/03/12 核对视口、拾取、测量，R04–06 核对草图、约束、区域，R07–10 核对成型、布尔、修饰、变换，R15/16 核对交换。A/B/C 没覆盖的旋转、阵列、抽壳等必须单测。

## 4. 首个 Android 编辑工作单

遵循[交互规则第 7 节](06-interaction-rules.md)。以两条相邻直线和另一独立草图为最小样件，先验证任意名称的无约束草图，再扩展受约束候选。

- 手指导航，笔点选，再按住已选端点拖动，抬笔确认。无笔时保留导航和数值入口。控件和标注先处理，画布复用 rad_pick_v1 与 rad_selection_toggle_v1。多选从已选边启动时整组平移，单选端点优先于边身，按下后锁定目标。
- 固定草图 ID、平面、另一端和无关对象。移动端点时传播相邻共点，组移保持相对位置。单线用现有拖动接口，扩展时复用 rad_motion_update_v1、共享吸附及求解器。拒绝零长或约束冲突候选，吸附退化时先尝试有效自由位置。
- 预览绑定 revision，只画临时几何。抬笔有效变化只提交一次。回原点、失焦、系统取消、切工具或版本变化时清预览，历史零增量，过期时重读。失败保留原件，可退回只读和原 M2 测试入口。
- 合成例关闭吸附，将 (0,0)–(20,0) 末端移至 (25,5)，相邻边起点同步，两条边其他端点不动。提交一次，撤销一次恢复，重做后保存重开核对。新增样例建议容差 1e-6 mm，仅用于该合成几何。另测同轨迹取消、旧版本、分批事件和受约束拒绝。

## 5. 验收与回退

- A 的结果为一个闭合实体，一个 Ø10 mm 贯穿孔，80 × 50 × 6 mm，四条竖边 R3。按产品文档解析体积复核，STEP 尺寸误差 ≤ 0.01 mm、体积相对误差 ≤ 0.1%，STL 各轴误差 ≤ 0.1 mm、闭合且法向一致。
- B 的英寸 STEP 换算为 50.8 × 25.4 × 6.35 mm，副本切槽、隐藏原件、仅导出新体，原文件不变。C 的过大圆角取消后历史不变，有效修改自动保存后强退可恢复，磁盘不足明确失败。
- Q01 用约 10 万三角形连续旋转 60 秒，目标 60 FPS，帧间隔 P95 ≤ 20 ms。Q02 各至少 100 次，输入反馈 P95 ≤ 30 ms，预览 ≤ 50 ms，切孔可见 ≤ 300 ms。区分设备、构建模式和刷新率，不混合统计。
- Q03 检查 A/B 双向结果。Q04 连续编辑 30 分钟无崩溃，可撤销最近 30 次，前台提交后 5 秒内启动自动保存并通过 C。Q05 覆盖离线、默认无上传、无笔、左手、明暗主题和读屏。
- Q06 至少 10 人，每端至少 5 人，统一引导 2 分钟，15 分钟内独立建模导出至少 8 人成功，每端至少 4 人。
- 发生数据损坏或静默丢失时暂停相关写入，保留可读取副本，定位首个失败版本，补回归后再恢复。Swift 兜底在真机及文件对照通过后单独移除。证据记录需求号、提交、平台、设备型号、输入来源、实测值、结论和复测人，不提交设备标识、签名、用户工程或原始笔迹。

## 6. 复验入口

本轮使用本地已有构建目录增量构建并运行以下命令，全部成功。

```sh
cmake --build build/interaction -j 4
ctest --test-dir build/interaction --output-on-failure
cmake --build build/mac -j 4
ctest --test-dir build/mac --output-on-failure
```

后续共享交互修改先跑上述测试，再按 [iPad 构建说明](05-ipad-plan.md) 和 [Android 说明](../apps/android/README.md) 重建对应应用，执行 `./scripts/test-ipad.sh`、`./scripts/test-android.sh`。文件链路另跑 `./scripts/test-interop.sh`，真机自动检查使用 `./scripts/test-ipad-device.sh`。本轮未重跑这些脚本、人工触笔、独立工具回读、性能或用户测试。

## 执行记录

- 2026-12-22：确认里程碑为「iPad 可独立完成真实建模与文件交付」。首个增量完成文件菜单「另存到「文件」…」/「从「文件」导入工程…」以及 `--verify-file-delivery` 失败注入夹具；iPad 模拟器与 Air M4 真机自动套件均出现 `PASS fileDelivery export=1 readback=1 import=1 collision=1 invalid=1 overwrite=1 stale=1 readonly=1 recovery=1 step=1 stl=1`。人工系统 picker、真实磁盘满/后台中断、独立 CAD/切片器回读、项目管理其余项和性能仍待办，见 [文件交付首轮报告](reports/ipad-file-delivery.md)。
- 2026-12-22 后续：R01 本地工程管理首轮完成复制/重命名/移入回收站/恢复，工程子菜单与回收站菜单接入；`--verify-file-delivery` 追加 `copy=1 rename=1 trash=1 restore=1` 与长中文名检查。iPad 模拟器与 Air M4 真机通过，真机暴露并修复 `/var`/`/private/var` URL 比较问题（`sameFilePath`）。人工菜单/重命名/回收站操作、空回收站/永久删除、缩略图、B/C 与性能仍待办，见 [工程管理首轮报告](reports/ipad-project-management.md)。
- 2026-12-22 方向纠正：按用户反馈确认目标是通用建模工具。移除 iPad 产品 UI 的安装板向导入口、板坯参数面板和「传感器安装板」默认文案；新建/旧工程均进入通用编辑器，A/B/C 仅作验收样件/自动测试夹具。修复只有草图时「保存」被旧的 `step == 0` 判断禁用的问题；保留并行的手指导航（单指旋转、双指平移/缩放）改动。模拟器与 Air M4 真机全套通过，见 [方向纠正报告](reports/ipad-general-modeling-direction.md)。
- 2026-12-22 通用 A 端到端：新增 `--verify-general-modeling`，从空白 XY 草图、不调用向导或板件命令，用产品 UI 同一组状态方法完成 80×50 矩形→6 mm 拉伸→顶面 Ø10 圆草图→贯穿→四竖边 R3 圆角→厚度/孔径测量→撤销重做→保存重开→STEP/STL。模拟器与 Air M4 真机输出 `PASS generalModeling freeBlank=1 extrude=1 faceSketch=1 through=1 fillet=1 measureThickness=1 measureDiameter=1 undoRedo=1 saveReopen=1 step=1 stl=1 volume=23482.407105255377`，见 [通用建模 A 报告](reports/ipad-general-modeling-a.md)。仍是状态方法级自动验收，不是真实触摸/Apple Pencil 事件、人工手感或独立 CAD 回读；B/C、系统 picker、性能仍待办。
- 2026-12-22 C 首轮：在同一通用 A 路径追加过大圆角 100 mm 拒绝（revision/特征/体积不变）、有效 pushpull +1 mm 后自动检查点（真机 0.043 s、模拟器 0.041 s，<5 s）、新会话读取 `.recovery`、恢复 STEP 导出。模拟器与 Air M4 真机输出含 `invalidFillet=1 historyUnchanged=1 autoSave=1 recovered=1 cExport=1 autoSaveSeconds=...`，见 [通用建模 C 报告](reports/ipad-general-modeling-c.md)。真实 UI 取消/写盘中途强杀、真实混合 30 分钟长稳、满盘/后台中断仍待办（30 次撤销/重做已由 [撤销深度](reports/ipad-undo-depth.md) 覆盖；合成 30 分钟长稳见 [30 分钟长稳](reports/ipad-soak-30min.md)）。
- 2026-12-22 C 跨进程恢复：generalModeling 写出 7 mm `.recovery` 后，脚本终止应用进程并以新进程运行 `--verify-crash-resume`；经恢复副本菜单同一 `loadProject` 路径加载（`file == nil`、无活动草图），确认 27396.14162279794 mm³ 并导出/读回 STEP，输出 `PASS crashResume recovered=1 volume=27396.14162279794 export=1`。模拟器与 Air M4 真机通过；这是正常检查点后的新进程重启，不是写盘中途强杀/系统杀进程或人工菜单点击，见 [跨进程恢复报告](reports/ipad-crash-resume.md)。
- 2026-12-22 C 撤销深度：新增 `--verify-undo-depth`，80×50 草图拉伸 6 后连续 30 次顶面 pushpull +1（体积 24000→144000 mm³），再连续 30 次 Undo 回 24000、30 次 Redo 回 144000，逐步核对体积；真机 `editSeconds=1.27 undoRedoSeconds=2.54`、模拟器 `1.30/2.53`，输出 `PASS undoDepth edits=30 undo=30 redo=30 volume=144000 ...`，见 [撤销深度报告](reports/ipad-undo-depth.md)。是 30 次相同推拉的合成深度测试，不是 30 分钟编辑或真实触笔。
- 2026-12-22 独立切片器回读：新增 `scripts/test-independent-readback.sh`，用本机 Bambu Studio 02.09.01.70 读取并切片 iPad 导出的通用 A STL：`manifold=yes`、1 part、524 facets、80×50×6 mm、网格体积 23482.912 mm³（与精确 23482.407 差约 0.002%），`--slice 0` 成功生成 30 层、403386 字节 `plate_1.gcode`；模拟器与 Air M4 真机均输出 `PASS independentReadback ... slice=ok`。仅独立回读 STL 网格；Bambu Studio 不能读 STEP，STEP 另由下一条 Gmsh 回读，见 [独立回读报告](reports/ipad-independent-readback.md)。
- 2026-12-22 独立 STEP 回读：新增 `scripts/test-independent-step.sh`，用 Gmsh 4.15.2 Python 包读取 iPad 导出的 STEP：通用 A 为 1 个实体、包围盒 80×50×6 mm、体积 23482.407105 mm³；B 仅新体为 1 个实体、包围盒 60,0,0→110.8,25.4,6.35 mm、体积 7558.532 mm³，输出 `PASS independentStepReadback engine=gmsh ...`。Gmsh 与 Rad3D 同属 OpenCASCADE 内核生态，不是异构内核交叉验证；未验证复杂装配/曲面 STEP，见 [独立 STEP 回读报告](reports/ipad-independent-step.md)。
- 2026-12-22 首轮 Q01 小模型帧时间探针：新增 `--verify-frame-rate`，导入 524 面片英寸板并显示真实 3D 视口，以约 120 Hz 合成相机 yaw 更新驱动 3 秒，记录 `PlateView.draw` 的真实 MTKView 绘制时间戳：真机 181 次/3.00 s = 60.1 FPS，P50 16.7 ms、P95 16.9 ms；模拟器 180 次/3.00 s = 59.7 FPS、P50 16.7 ms、P95 18.5 ms。`smallModel=1`；不是 10 万面/60 秒/真实触摸的完整 Q01，也未覆盖 Q02 输入延迟、Q04 长稳、Q05/Q06，见 [帧率探针报告](reports/ipad-frame-rate.md)。
- 2026-12-22 30 分钟长稳相关的 12 实体内存预探针：新增 `--verify-memory`，导入英寸板并做 11 次真实 copy 得 12 个独立实体（12×524 面≈6288 面，非 12 万面）；真机驻留内存基线 135.8 MB→采样峰值 144.1 MB（+8.4 MB），3 秒真实 draw 182 次/60.3 FPS、P95 22.4 ms；模拟器基线 280.2→峰值 304.6 MB（+24.4 MB）、59.6 FPS。`smallMeshes=1`；不是完整 Q04（缺 30 分钟、12 万面/60 秒/真实触摸/GPU 与温度；Q03 是 A/B 双向回读，不是本探针），见 [内存探针报告](reports/ipad-memory-12.md)。
- 2026-12-22 Q04 合成 30 分钟长稳：新增 `--verify-soak` 与 `scripts/test-ipad-soak.sh`；真机前台 1804.2 s、12 实体、881 次真实 pushpull ±1 编辑，无崩溃；最大自动保存 0.093 s；结束时 30 撤销/重做通过；但驻留内存 113.7→149.7 MB（+36.0 MB）持续缓慢上升、未出现平台，不能称内存无增长/完整 Q04，见 [30 分钟长稳报告](reports/ipad-soak-30min.md)。
- 2026-12-22 长稳内存归因诊断：新增 C ABI `rad3d_history_stats`、`task_vm_info.phys_footprint` 采样；真机 5 分钟诊断（303.7 s/148 edits）显示 `historySteps` 在 50 步封顶、`historyBytes=9450100`（约 9.0 MiB），`phys_footprint` 240.9→峰值 270.7→结束 239.3 MB，而 `resident_size` 113.8→121.3 MB；说明历史载荷不足以解释 30 分钟 resident +36 MB，需带诊断的 30 分钟复跑与 Instruments 归因，见 [归因报告](reports/ipad-soak-diagnostic.md)。
- 2026-12-22 视口复用与内存对照：移除 `Viewport` 的 `.id(viewportState.id)`，改为复用同一 MTKView/管线/手势，只替换网格缓冲；常规模拟器/真机套件通过（真机 `A0C283C1…`）。复用后 5 分钟真机长稳：resident 112.4→120.5 MB（+8.1）、phys_footprint 253.7 峰值/193.0 结束（复用前 240.9/270.7/239.3）、history 仍 50 步/9.45 MB；resident 慢增长未解决；复用后完整 30 分钟已完成（5C8B89C0…，881 edits，无崩溃，autoSave max 0.104 s，undo30/redo30 通过，resident 112.5→149.3 MB (+36.8)，phys_footprint 253.7 峰/198.2 结束，history 50 步/9.45 MB）；resident 慢增长仍未归因（此前真机 949 s 锁屏、模拟器 1213 s 超时为中断尝试），见 [视口复用报告](reports/ipad-viewport-reuse.md)。
- 2026-12-22 Q01 首轮大网格探针：新增 `rad3d_import_stl`（仅探针路径；产品 UI 未开 STL 导入）、`--verify-frame-rate-large` 与 `scripts/test-ipad-frame-large.sh`；运行时生成 100,000 三角面 UV 球 STL，渲染 99,750 面，60 秒合成相机旋转。真机 3601 次/60.0 FPS、P50 16.7 ms、P95 16.9 ms、导入 0.11 s；模拟器 3465 次/57.8 FPS、P95 23.1 ms。真机本次达 Q01 数值目标，但相机为合成、模型为 mesh 非 B-rep、单次运行，不是完整 Q01/真实手指旋转，见 [10 万面探针报告](reports/ipad-frame-rate-large.md)。
- 2026-12-22 Android 首个编辑范围：修复 JNI `reloadSketch/buildReshapeJson` 固定名称 `M2 Android`；按 id 选择任意名称的无约束普通直线草图并保留 name/plane/visible（JSON 转义）；新增 `readScopeProbe` 验证两线任意名称草图 reshape→`(25,12)`、独立“另一草图”点不变、保存重开；Android 15 模拟器 `PASS m2 readScope=1 arbitraryName=1 otherSketch=1 refusedArc=1`，M2/M3/M4/UI 回归通过；含弧/圆草图仍拒绝（`refusedArc=1`）；被引用/受约束普通直线草图可只读展示、编辑入口拒绝（`readOnlyRef=1 readOnlyConstrained=1`），新增 `selectSketch(id)` 按 ID 切换并验证 `selectById=1`，见 [Android 首个编辑范围](reports/android-read-scope.md)。
- 2026-12-22 Q02 首轮内部延迟探针：`--verify-input-latency` 在真机执行 100 条合成笔迹（50 直线/50 弧、每条 60 点）的 `PencilArcTracker.update`、`PencilStroke.recognize` 与 `applySketch(.put)` CPU 路径：update P95 0.01 ms、识别 P95 0.01 ms、提交 P95 0.17 ms；**不含 UITouch/UIKit/SwiftUI/CA 绘制或真实触笔**，`cutMeasured=0`，不是 Q02/切孔可见验收，见 [输入延迟探针报告](reports/ipad-input-latency.md)。
- 2026-12-22 Q05 首轮静态审计：新增 `scripts/audit-ipad-q05.sh`；`apps/ipad` 未发现网络 API/框架/ATS 引用（离线/默认无上传仅静态证据），`leftHand` 5 处、`pencilOnly` 2 处；但 `preferredColorScheme(.dark)` 3 处强制深色、无浅色主题，`accessibilityLabel` 仅 5 处、无 VoiceOver 审计；随后给 `SketchSurface`/`PlateView` 补画布级标签与 `allowsDirectInteraction`（7 处），并新增 `appTheme`/“浅色外观”开关（默认深色，chrome 可切浅色、画布仍深色，模拟器截图对照），`forcedDark=0`；仍无对比度/VoiceOver 审计、`runtimeOfflineTest=0`；随后空闲 10 次 `lsof` 采样 0 socket、左手/右手布局截图翻转（`humanLeftHand=0`），仍非飞行模式/抓包/人工；Q05 **未通过**，见 [Q05 审计报告](reports/ipad-q05-audit.md)。
- 2026-12-22 内存 Allocations 补记：`xctrace Allocations` 附着模拟器 10.98 s 空闲，heap persistent 13,529,792 字节/81,211 allocations，resident 约 272–303 MB，VM Tracker Regions Map 为空；不能据此判泄漏或解释 resident +36 MB，需更长/真机 trace 与 VM/GPU 分解，见 [Allocations 补记](reports/ipad-memory-instruments.md)。
- 2026-12-23 **Shapr3D 交互第 3 轮（Z 轴/构造平面/自动拉伸拖拽）**：用户要求 Z 轴、点“草图”显示原点三个半透明 XY/XZ/YZ 矩形并 Pencil 点选、点闭合轮廓自动激活拉伸并可 Pencil 上下拖动。已加世界轴（X 红/Y 绿/Z 蓝；空白/无实体/平面模式；有实体视图为性能暂只网格 X/Y）、斜 3D 默认相机；构造平面 `SketchOverlay` + `hitConstructionPlane` 射线求交（`planeHit=true planeKinds=0,1,2`）；`onRegionTap` 自动 `beginRegion(.extrude)` + 蓝色箭头/6 mm 标签 + 编辑条类型菜单 + `extrudePan`/`FaceDrag` Pencil 拖动；`onBlankPen` Pencil 按下进入 XY 草图。截图 `build/m45-blank-world.png`、`m47-planes.png`、`m47-extrude-arrow.png`；模拟器 `AB70A021…`、真机 `B4493C66…` 通过（真机 frameRate 58.6/memoryProbe 60.2 FPS）。真实 Pencil 拖拽/点平面/空白点按待人工复测。
- 2026-12-23 **Shapr3D 交互研究与重构（响应用户第 2 轮反馈）**：用户指出新工程 3D 空白世界缺失、完成草图后空白、不应有“继续编辑”中间屏，并要求系统调查 Shapr3D。新增 [Shapr3D 交互调查与对照](reports/shapr3d-interaction-research.md)（支持文档/教程/社区来源）；新工程直接进入空白 3D 网格/世界轴；`exitSketch` 一步回 3D（“完成草图”或手指点空白网格），移除 paused/继续编辑界面；3D 闭合轮廓淡蓝填充、点选橙色；无实体时 `beginRegion(.extrude)` 用 body 0 创建首实体，有实体时区域→拉伸/成型/贯穿；双击面选整实体、面草图改走草图菜单。`--verify-general-modeling` 第一段拉伸/贯穿均走 `exitSketch→3D区域→beginRegion`；模拟器 `5D911BE7…`、真机 `EEF905F0…` 通过；截图 `build/m45-blank-world.png`、`m45-finished-sketch-world.png`、`m45-selected-region-world.png`。仍待真实 Pencil/手指复测；Pencil 空白起笔、gizmo、多轮廓/框选等差距见报告。
- 2026-12-22/23 **人工第 1 轮反馈与修复（已恢复自动开发）**：用户回传 A1/A6/A7/A9 通过、A2/A3 结果通过但交互不对（应退出草图后点封闭区域再拉伸/切除）、A4 多选边/操作方式不通过、A5 无法选整个实体、A8 缺项目管理页；记录见 [人工反馈第 1 轮](reports/ipad-manual-feedback-round1.md)。已修：边多选默认累计（`edgeMulti=1`）+ tool-first 圆角/倒角（先点圆角菜单→逐条选边→确认）、实体选择与尺寸/体积测量（`body=1`）、退出草图后区域选择再成型（有实体时 3D 投影区域命中/高亮，无实体时草图平面选区域）、A8 项目管理页；追加反馈要求移除“选面/选边/选点”模式，已改为智能点选（近点/近边/面，长按选实体；`smartPick=1`）。
- 2026-12-22 **目标状态：阻塞，等待人工验收**（历史记录，用户回传后已恢复）：用户确认人工验收清单尚未执行、Q06 未开始并选择标为等待人工验收；自动项已到当前可做边界（见上），恢复条件为回传 [人工验收清单](reports/ipad-manual-acceptance-checklist.md) 结果与 Q06（或明确先不做 Q06）。
- 2026-12-22 人工验收清单：按用户要求输出 [iPad 人工验收清单](reports/ipad-manual-acceptance-checklist.md)：最短 A/B/C、系统「文件」保存/取消/重开、浅色/左手/无笔、VoiceOver、飞行模式离线、Q06 10 人协议与回传模板；人工结果待用户执行回传。
- 2026-12-22 启动/打开性能预探针（非 Q05/Q06）：新增 `--verify-startup-probe`，新进程从 App.init 到打开通用 A 小工程并验证：真机 `appInitSeconds=0.16`、`openSeconds=0.017`，模拟器 `0.71`、`0.103`；工程 1 实体/23482.407105 mm³，不是 100 MB。模拟器重新安装后单独一次曾测得 `appInitSeconds=3.11`，冷启有波动；不含 dyld/系统调度与首帧呈现，多轮冷启动 P50/P95 与 100 MB 工程打开仍待办（并非 Q05/Q06 项），见 [启动/打开探针报告](reports/ipad-startup-open.md)。
- 2026-12-22 B 首轮（STEP 入库）：新增 `rad3d_import_step` C ABI、iPad「导入 STEP 模型…」入口和 `docs/examples/inch-plate.step`（2×1×0.25 英寸）；导入换算为 50.8×25.4×6.35 mm，`--verify-step-import` 自动完成复制→副本顶面 20×5 贯穿槽→隐藏原件→仅导出新体→回读导出为 1 个 7558.532 mm³ 实体，并确认源文件字节不变。模拟器与 Air M4 真机输出 `PASS stepImport unitMM=1 bounds=1 sourceUnchanged=1 copy=1 slot=1 hidden=1 onlyNewExport=1 exportBodies=1 volume=8193.532 newBody=7558.531999999999`，见 [B 首轮报告](reports/ipad-step-import-b.md)。真实 Files picker、多实体装配/第三方 STEP、人工 B、独立 CAD 回读仍待办。
- 2026-12-22 B 多实体补充：新增 `docs/examples/inch-pair.step`（两块英寸实体，第二块位于 x=3 in），导入为 2 个独立 body、体积和 10241.915 mm³，主机 `Solid::importStep` 断言中心 25.4,12.7,3.175 与 88.9,6.35,3.175（mm）。产品「导入 STEP 模型…」先弹装配关系可能丢失的确认框，再选择文件；多实体 fixture 纳入 `--verify-step-import`（`multiImport=1 multiBodies=2 multiVolume=10241.914999999999`）。真实系统 picker/确认框人工操作、复杂第三方装配仍待签收。
