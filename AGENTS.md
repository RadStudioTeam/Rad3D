# Rad3D 开发入口

## 分支与合并

- `develop` 是长期开发分支。工程重构、批量迁移、破坏兼容性的接口或文件格式变更等所有破坏性开发均在此进行。开始前用 `git branch --show-current` 和 `git status --short` 核对分支与已有改动，保护未提交工作。
- `main` 保持稳定。改造完成后，按[审查矩阵](docs/engineering/review.md)复验并记录结果、兼容影响与回退方式，再将 `develop` 合并回 `main`。未完成或存在阻断性失败时不得提前合并。合并后保留 `develop` 供后续开发。
- 破坏性更新无需兼容旧版 `.rad3d`，无需为此保留双写或迁移器。变更时明确支持版本，更新当前格式的样件与跨端回归。不支持的文件须明确拒绝并保留原件，不能静默改写或用空工程覆盖。此规则不放宽 STEP/STL、公开 ABI 或数据安全要求。见[架构决策](docs/decisions/0001-modeling.md)。

## 接手流程与范围

1. 先确认任务类型与用户限定。仅整理 Markdown 时只改 .md，不调整源码、脚本、配置、构建目录或文件布局，不把审查意见当作实施授权。先看工作区状态，保留已有改动。
2. 阅读[文档中心](docs/README.md)、[当前状态](STATUS.md)和[执行计划](docs/engineering/plan.md)。从[工程地图](docs/engineering/structure.md)核对实际入口。首次参与见[开发指南](DEVELOPMENT.md)。
3. 生产架构 A–E 方向已批准，见[决策记录](docs/decisions/0001-modeling.md)。[迁移计划](docs/10-production-architecture.md)中的拟议能力不可当作已实现。这里的 Agent 指协助开发的参与者，产品内建模 Agent 属于后续能力。
4. 按[工作单](docs/templates/task.md)说明范围、不变行为、风险、验收与回退。小改动直接在交接说明中写清。涉及文件、公开接口、模型引用、导出或权限时，明确旧工程、失败和授权边界。
5. 按[审查矩阵](docs/engineering/review.md)选择与变更相符的检查。只改规范文字时核对文档和真实实现，不因提及草图就声称修改了草图功能。涉及用户可见界面时遵守[样式与文案](docs/engineering/style.md)。涉及工程结构、CMake 或迁移路径时运行 `python3 -B scripts/check-structure.py`；CI 在干净检出中执行同一检查。
6. 交接列出本次文件、实际命令及结果、未验证项和下一步。历史报告、未提交工作区和最终候选分别记录。取得新证据后更新[报告索引](docs/reports/README.md)与对应计划，不改写历史结论。


## 文档组织与清理规则

1. **先确定读者和问题。** 首页指向产品与贡献入口，入门教程从 [DEVELOPMENT](DEVELOPMENT.md) 开始。可重复执行的操作放 `docs/guides/`，按前置条件、步骤、成功判据、失败恢复编写。平台专属构建说明可与应用同目录，其他位置只链接。
2. **一个问题只设一个维护入口。** 对外发布事实写 [STATUS](STATUS.md)，已发布变化写 CHANGELOG，任务顺序、依赖和验收状态只写 [plan](docs/engineering/plan.md)。工程现状写 [structure](docs/engineering/structure.md)，拟议结构与迁移清单留在 E0。不得以规划或旧报告替代实测进度。
3. **分开规范、解释和证据。** 工程规则、样式、审查、发布限制放 `docs/engineering/`。产品与跨端规范沿用文档中心列出的稳定路径。跨模块决策使用 `docs/decisions/NNNN-英文短名.md`，写明状态、备选、兼容影响和回退，被取代时互链。工作单和空白记录只放 `docs/templates/`。
4. **报告按可复验结果保留。** `docs/reports/` 只保存绑定修订或工作区指纹的证据、诊断与人工反馈。写明平台、输入、命令、预期、实际、失败与未测项。补测另记，旧结论保留适用条件。日常进度、临时日志和无新增证据的重复总结不单独建页。更新[报告索引](docs/reports/README.md)和对应任务。
5. **控制新增与退役。** 先查[文档中心](docs/README.md)和[全量目录](docs/catalog.md)，优先修订已有主题。新增文件用小写英文连字符，避免新增平行路线图。旧排期或重复草稿已被替代时，先迁出仍有效的规则和未结事项，确认可追溯版本，再在授权范围内移除。许可、兼容依据、未关闭缺陷、唯一验收证据与未提交成果不得当作过时材料清理。
6. **改路径先查消费者。** 核对 Markdown、站点、源码注释、构建、脚本、CI 和外部公开入口。仅获 Markdown 授权时保留非文档消费者依赖的路径。更新相对链接、锚点、中文及英文入口、索引、目录计数；E0 审查期间同步迁移清单。目录只做导航，不复制任务正文。
7. **交接前核验。** 用 `git ls-files -co --exclude-standard -z` 去重并过滤实际存在的 Markdown，逐项核对目录，包含未跟踪文件，排除已删除文件。检查本地链接、标题及显式锚点、路径大小写、示例命令和敏感信息。运行 `git diff --check -- '*.md'`，另查新文件和已暂存差异。注明删除及替代去向、剩余缺口和未核验外链。

## 长期交互基线

- 新增或修改草图功能时，先读 [草图样式规范](docs/sketch-style-tokens.md)，所有画布图元、预览、手柄、吸附和浮动标注统一复用 `apps/ipad/Rad3D/DesignSystem/SketchStyle.swift`。新增视觉角色须同步补充规范和样式定义。提交前执行 `python3 scripts/check-sketch-style.py` 做样式 token 静态检查，并运行 iPad 自检（`scripts/test-ipad.sh` 中的样式规则、自由测量显隐与旋转文字断言）及模拟器截图核验实际显示。

- 草图编辑的确认、取消、模式切换和辅助操作必须用独立小图标贴在手柄或当前操作点旁，随缩放、旋转和拖动定位。禁止在屏幕角落、侧栏、底栏或独立面板设置确认框。左侧一级工具使用一个图标和最多两个字，有二级选项时在图标右下角显示三角，点按展开。

- 草图、建模、变换和后续工具统一遵守 [基础手势与非模态编辑](docs/06-interaction-rules.md#基础手势与非模态编辑)。画布选取、绘图和辅助操作使用 Pencil。单点按点、边、面命中，双击实体选整个实体，手指或 Pencil 点空白清除选择。手指负责导航。
- 草图、实体和变换的尺寸、坐标、角度、约束数值及阵列数量统一使用紧贴手柄或标注的画布内浮动计算器（iPad 复用 DimensionPad），保留 Pencil 拖动。禁止独立编辑页、模态弹窗、系统数字键盘和侧栏数值输入框。工具按类别逐项显示独立图标。每次改动都复查手势互斥、空白取消、防误画及撤销边界。

## 开发资料

工程重构各批状态、E7 交接、未解除阻塞与下一步以[执行计划](docs/engineering/plan.md)为准；交接材料与证据见 [ARCH-E7 收口交接报告](docs/reports/arch-e7-closeout.md)。

涉及手写笔、触控、拾取、草图图元、标注、吸附、约束或 Android 平板接入时，先读 [跨平台交互与草图开发规则](docs/06-interaction-rules.md)。该文档区分了现有实现与待建模块。不要假设规划中的目录、ABI 或测试已存在。

M0/M1 的首轮实现范围、回放入口与未验证项见 [M0/M1 报告](docs/reports/m0-m1-interaction.md)。M1 的共享拖动只接管单个选中直线；M3 共享交互迁移已完成，见 [M3 完成报告](docs/reports/m3-shared-interaction.md)：选择/多选、端点传播、弧变径、笔迹识别、数值意图、标注锚点与腰形槽生成已在 `core/src/interaction`，iPad 默认使用，旧 Swift `SketchMotion`/`EdgeMeasurements.legacyCommand` 仅作兜底。M4 共享收尾见 [M4 报告](docs/reports/m4-shared-picking-interop.md)：三维选择 tap/最近 ID/面推拉投影已共享，iPad/Android 通过同一 C ABI 完成 `.rad3d` 新建、板件编辑、回存与互读；iPad Air 11-inch (M4) / iPadOS 27.2.1 真机自动验收见 [真机报告](docs/reports/ipad-m4-device-acceptance.md)（kernel/pick/reopen/ui-flow 与真机互读通过，含合成推拉预览截图）。**Android 交互画布仍是 M2 最小直线草图，未接多选/弧/笔迹/数值/三维编辑 UI；没有人工 Apple Pencil 触控/手感、Android 实体触笔或真机性能；M4 产品级移动验收未完成。**

Android M2 的构建/自检入口和模拟器证据见 [Android README](apps/android/README.md) 与 [M2 报告](docs/reports/m2-android.md)；Android 实体触笔设备、掌触/压力/倾角/悬停及产品 UI 跨端互读仍未验证；C ABI 文件级互读与 iPad 真机自动验收见 [M4 报告](docs/reports/m4-shared-picking-interop.md) 和 [真机报告](docs/reports/ipad-m4-device-acceptance.md)。不要把合成 MotionEvent、真机合成数据或模拟器结果当成人工触笔验收。

M3/M4 的 `PASS m3 selection=1 measure=1`、`PASS m3 motion=1 edit=1 recognition=1 slot=1`、`PASS m4 solid3d=1` 是 Android 上的共享 C ABI 原生探针，不是 UI 选择/编辑验收；改共享几何、选择、运动、识别、数值或三维 intent ABI 时先跑 `build/interaction` 的 7 个 `interaction.*` 测试、iPad 模拟器自检和 Android 模拟器探针。跨端 `.rad3d` 往返用 `./scripts/test-interop.sh`（需启动 iPad 模拟器和 Android 设备/AVD；自动结果见 [M4 报告](docs/reports/m4-shared-picking-interop.md)）。

1. 开始前定位当前行为和测试。按规则第 7 节写明操作、命中优先级、固定量、可变量、失败恢复和验收样例。小改动可写在任务说明或提交说明里。
2. 平台层采集输入、绘制反馈、处理系统生命周期。可复用的几何判断和约束策略只维护一份。迁移前在现有职责最接近的位置修复并补回归，不为一个功能平行实现 Swift、Kotlin 和 C++ 三套算法。
3. 保持 Pencil 绘图和手指导航分离。预览不得修改正式文档。一次有效操作只产生一次撤销，取消或失败不写入。新增约束优先复用 [共享求解器](core/include/rad3d/constraints.hpp)。
4. 按规则第 8 节选择验证范围，报告实际运行的命令、结果和未验证项。区分模拟器、真机自检、真人持笔和跨端互读。涉及构建部署时参照 [iPad 计划](docs/guides/ipad.md)，不提交设备标识、签名材料、用户工程或原始笔迹。
