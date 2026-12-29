# 开发执行计划与交接表

[文档中心](../README.md) · [已批准架构](../10-production-architecture.md) · [合并与发布条件](review.md)

工程迁移前以 `19f3eaf` 及当时工作区盘点。ARCH-P 从合并后的 `6150029` 重建基线。历史报告只证明其记录的构建。完成任务后更新此表的状态、对应修订和证据链接；分支变化后按影响复测。架构阶段用 ARCH-P，产品交付用 BETA，历史 S/M 和各专题 T 不混用。

## 当前能力与未完成工作

| 范围 | 已有依据 | 未签收或边界 |
|---|---|---|
| 主机内核 | [迁移后重建](../reports/arch-p0.1-baseline.md)，[特征测试](../../tests/core/features.cpp)、[文件往返](../../tests/core/features_io.cpp) | P3 主机 43 项覆盖特定夹具和固定批事务。持久引用范围见 P2.8。更广制造场景待验 |
| 共享交互 M0–M4 | [拖动](../reports/m0-m1-interaction.md)、[选择与运动](../reports/m3-shared-interaction.md)、[三维拾取及互读](../reports/m4-shared-picking-interop.md) | 原生探针与自动文件互读不能替代两端实际界面 |
| iPad 编辑 | [编辑专题](../reports/editing-milestones.md)、[通用 A](../reports/ipad-general-modeling-a.md)、[STEP B](../reports/ipad-step-import-b.md)、[恢复 C](../reports/ipad-general-modeling-c.md) | 样条、放样、扫掠及直接编辑按具体样例看证据，继续补人工回归 |
| 文件、恢复、交付 | [工程管理](../reports/ipad-project-management.md)、[跨进程恢复](../reports/ipad-crash-resume.md)、[STEP](../reports/ipad-independent-step.md)、[STL](../reports/ipad-independent-readback.md) | 补系统文件提供者、真实故障和关键尺寸反例，未证明所有下游工艺 |
| iPad 国际化与外观 | [T1/T2](../reports/ipad-t012.md)、[T3](../reports/ipad-t3.md)、[工作区 T4/P2](../reports/ipad-t4-p2.md) | M4 真机自动结果限当次工作区。实机 VoiceOver、人工视觉和最终签名包另验 |
| Android | [M2](../reports/m2-android.md)、[后续读写范围](../reports/android-read-scope.md) | 仅受限直线编辑。混合工程保留其他图元，非支持对象只读。补真机触笔、完整 UI 与产品互读 |
| 性能与发布 | [候选复验](../reports/ipad-beta-recheck-2026-12-25.md)、[独立审查](../reports/ipad-independent-beta-review.md)、[阻断清单](beta-known-issues.md) | 历史模拟器长稳、自动真机与签名发布分开。当前仍未公开发布 |
| 设计资产与旧平台 | [图标清单](../reports/rad3d-icon-inventory.csv)、[设计待办](style.md)、[S9](../reports/s9-windows.md) | 图标设计和应用接入分开核对。Windows 只保留工程历史 |

## 第一优先级 · 工程结构重构

[ARCH-E0 目标树与验收](e0.md) · [逐文件清单](e0-files.md) · [当前结构](structure.md)

各批须同时满足 [全仓工程架构与依赖验收](e0.md#全仓工程架构与依赖验收)，覆盖构建、核心、双端、数据、工具、网站、许可、发布和交接。仅完成文件移动不能签收。

E 编号管理工程布局和依赖，P 编号管理产品架构与行为。E0–E7 已纳入正式计划。E1 构建配置验收通过（Windows 实机未测），E2 核心迁移验收通过，E3 iPad 迁移验收通过（模拟器、M4 自动回归与独立回读通过；未人工持笔），E4 Android 迁移验收通过（三次构建、26 个 JNI 导出匹配、AVD 只读与草图切换及跨端互读含 sweep 重建通过），E5 测试迁移验收通过（验收人提供：两次运行 host 42、interaction 7、release 5 项、STEP 孔位正反例通过，源哈希与 mtime 稳定），E6 工程边界检查验收通过（独立验收人 Codex；同 SHA 第 3 轮 CI 52122359444 六项全过），E7 收口工程实施及 QA 已完成（2026-12-28 独立验收人 Codex 验收通过），项目负责人已接受 E7 工程交付并确认 E0 范围（见[E7 交接报告](../reports/arch-e7-closeout.md)）；保留原签收快照，不代签平台角色，Beta 未锁定、未发布，发布候选长稳、MPL 与人工验收等阻塞保留。

| 任务 | 前置与状态 | 主责和交付物 | 退出条件 |
|---|---|---|---|
| ARCH-E0 盘点 | 项目负责人已确认范围，434 项盘点、110 项迁移复核通过 | 工程维护者提交目标树、文件对照、例外及回退方案 | 清单覆盖、路径检查通过，维护者审定范围 |
| ARCH-E1 构建 | 验收通过（Windows 实机未测）；[交接记录](#arch-e1-交接记录) | 构建维护者拆出依赖、核心、平台、测试配置 | 目标、预设、平台条件和产物路径等价 |
| ARCH-E2 核心 | 验收通过（验收人独立复验）；[交接记录](#arch-e2-交接记录) | 内核维护者分离公共头与实现 | ABI、主机、交互及双端桥接复验 |
| ARCH-E3 iPad | 验收通过（验收人提供；未人工持笔）；[交接记录](#arch-e3-交接记录) | iPad 维护者按职责归组，更新 CMake 与扫描 | 预览、模拟器、设备构建和受影响真机路径复验 |
| ARCH-E4 Android | 验收通过（验收人提供）；[交接记录](#arch-e4-交接记录) | Android 维护者迁入标准 JNI 目录，核对包边界 | APK 加载、受限编辑、只读与互读复验 |
| ARCH-E5 测试 | 验收通过（验收人提供）；[交接记录](#arch-e5-交接记录) | QA 分组测试、隔离夹具，维护脚本入口 | 测试集合无丢失，连续运行不修改源树 |
| ARCH-E6 约束 | 验收通过（独立验收人 Codex；CI 52122359444 第 3 轮六项全过）；[交接记录](#arch-e6-交接记录) | 工程维护者接入边界检查和 CI | 正例通过，违规样例被拒，同修订 CI 可追溯 |
| ARCH-E7 收口 | 工程实施及 QA 已完成（2026-12-28 Codex 独立验收通过），项目负责人已接受工程交付并合入 main；[报告](../reports/arch-e7-closeout.md) | 维护者与独立评审人核对文件、规则及证据 | 活动旧路径清零，交接和回退可复核，工程收口完成，Beta 排期见下方交付顺序 |

### 与 ARCH-P 和 Beta 的先后关系

1. **E0 → E1 → E2 → E3 → E4 → E5 → E6 → E7** 已完成工程交付。P0 贯穿各批，E1 前冻结同工作区基线，E7 后按新路径重新建立基线。影响数据安全、阻断构建或回归的 P1/P2 缺陷可单独修复并更新基线，禁止混入路径提交。
2. **P1、P2.8、P3、P4 与 P5 已验收**。沿用 [P3 共享建模事务](../decisions/0004-modeling-transactions.md) 和 [P4 入口边界](../reports/arch-p4-ipad.md#剩余入口与-p5-边界)，[P5](../reports/arch-p5-interaction.md) 已完成输入、渲染和跨端交互分离。
3. **P5 工程验收通过 → 重新评估 Beta → BETA-1 锁定候选 → BETA-2 人工与交付签收**。本次排期取代 E7 后即可锁定的旧安排。此前预检只作对照，不沿用原发布时间估算。P5 通过不自动授权上传或发布。
4. **P6、P7** 保留为独立后续能力。P6 技术上依赖 P3、P4，本轮不并行启动 Agent。P7 按实例或大模型需求另审。两者不列为本次 Beta 的默认前置条件。

## 既有工作与后续队列

**当前主线** · 已从 `6150029` 重建 [P0 基线](../reports/arch-p0.1-baseline.md)。P1.1、P1.2 和 [ADR 0003](../decisions/0003-persistent-references.md) 的 P2.1–P2.8 已在 develop 完成工程验收，见[同候选证据和风险](../reports/arch-p2-references.md)。已批准 [ADR 0004](../decisions/0004-modeling-transactions.md)，按[阶段记录](../reports/arch-p3-transactions.md)逐项验收。后续性能复测需保留长历史编辑组耗时和吞吐量对照。

**编号对照** · 原 P2.1 [只读图](../reports/arch-p2.1-dependency-graph.md)归入新 P2.1。原 P2.2 矩形端面修复归入 P2.4 和 P2.7 的对照样件。原 P2.3 版本化引用拆入 P2.2 和 P2.6。历史报告沿用当时编号，不据此签收新范围。破坏性更新按[格式决策](../decisions/0001-modeling.md)无需兼容旧文件。

状态依次记录待开始、进行中、已实现待验、已验收。阻塞时另列原因、可继续的范围和解除条件。以下为建议执行顺序。维护者按任务指定负责人，未分配不视为开工。缺陷修复与产品验收可以并行。

| 工作项 | 状态与前置 | 责任范围及交付物 | 退出条件 |
|---|---|---|---|
| ARCH-P0.1 基线与入口 | 开发基线已重建，[指纹与 T2–T8](../reports/arch-p0.1-baseline.md) | G/I/V 盘点写入口、ABI、旧文件、夹具和真机预算 | 主机 42 项、Gmsh 对照、模拟器故障输入、M4 三轮自动数据已记录。签名候选另验 |
| ARCH-P0.2 待重建导出 | 已复现并冻结[入口样件](../reports/arch-p0.2-pending-rebuild-export.md) | 记录 STEP/STL、保存、新旧目标与诊断修复 | 主机查出项目库绕过，交 P1.1。iPad 模拟器和 M4 自动探针已执行 |
| ARCH-P0.3 拓扑与尺寸 | 已冻结[孔位](../reports/arch-p0.3-hole.md)、[拓扑](../reports/arch-p0.3-topology-readback.md)与长稳反例 | 对照错孔、非平面、轮廓拆分、旧工程回读与端面偏移 | 复现推拉 #5 并缩减为 #2，交 P2.2。断电、磁盘满另验 |
| ARCH-P1.1 交付状态检查 | [工程范围已验收](../reports/arch-p2-references.md)，[修复流程](../reports/arch-p1.1-broken-repair.md) | G/I 正式保存、导出、项目库新建和复制共用历史检查。保留诊断副本 | 待重建或失败时不可交付，旧文件不变，修复可回读。Android 修复 UI 和真实写盘中断未验 |
| ARCH-P1.2 引用唯一性 | [工程范围已验收](../reports/arch-p2-references.md)，[原样件](../reports/arch-p0.3-topology-readback.md) | 检查 cell、regions、Loft/Sweep、拆边及相似面，补构造线切换与孔归属变化 | 歧义显式拒绝，失败节点、旧实体和撤销栈可核对，重选可恢复。实际界面操作另验 |
| [ARCH-P2.1 模型身份与依赖图](../decisions/0003-persistent-references.md#p2-1) | 已验收，依赖 P0 | 内核统一对象、产出和作用域，保留既有只读查询 | [独立复核](../reports/arch-p2.1-dependency-graph.md) 72 条断言、主机 42 项、M4 真机、两端模拟器及互读通过 |
| [ARCH-P2.2 持久引用契约](../decisions/0003-persistent-references.md#p2-2) | [已验收](../reports/arch-p2-references.md)，依赖 P2.1 | 内核定义引用头、来源、角色、基数及核验证据 | 捕获后换序仍可定位，过期、跨域或不支持的输入明确拒绝 |
| [ARCH-P2.3 拓扑演化采集](../decisions/0003-persistent-references.md#p2-3) | [已验收](../reports/arch-p2-references.md)，依赖 P2.2 | 几何与内核维护操作级来源映射和支持清单 | 保留、生成、分裂、合并、删除及缺证据的正反例通过 |
| [ARCH-P2.4 统一解析](../decisions/0003-persistent-references.md#p2-4) | [已验收](../reports/arch-p2-references.md)，依赖 P2.3 | 内核解析草图区域、顶点、边、平面和曲面 | 矩形端面修复只覆盖一种情形。五类均验唯一匹配、缺失和歧义 |
| [ARCH-P2.5 失效诊断与重新绑定](../decisions/0003-persistent-references.md#p2-5) | [已验收](../reports/arch-p2-references.md)，含三项公开接口及两端回归 | 内核提供诊断和修复候选，iPad 接入，Android 保护未支持操作 | 失败不写，成功只产生一次撤销。过期重选、取消、重复确认均有回归 |
| [ARCH-P2.6 当前版工程格式](../decisions/0003-persistent-references.md#p2-6) | [已验收](../reports/arch-p2-references.md)，schema 23、引用版本 1 | 存储和双端切换当前格式及样件，不建设旧格式迁移器 | 同版互读、可编辑重开、恢复及故障注入通过。拒绝不支持版本且原件不变 |
| [ARCH-P2.7 特征重建与传播](../decisions/0003-persistent-references.md#p2-7) | [已验收](../reports/arch-p2-references.md) | 内核统一全量重放、影响集合、候选提交与失败恢复 | 独立从头构造对照通过，受影响分支准确，禁止部分提交。局部重放仅实验 |
| [ARCH-P2.8 集成验收](../decisions/0003-persistent-references.md#p2-8) | [已验收](../reports/arch-p2-references.md)，候选 `ee0db96` | QA 与各模块维护者复验复杂件、互读、交付、长稳及性能 | 同一候选通过 A–D、CI 与独立复核，提交回退演练和风险清单后再进入 P3 |
| [ARCH-P3 共享建模事务](../decisions/0004-modeling-transactions.md) | [P3.1–P3.8 已验收](../reports/arch-p3-transactions.md)，候选 `db5263d` | 内核按 P3.1–P3.8 依次完成基线、计划、预演、采纳、批操作、并发、适配与集成 | TX01–TX12、性能对照、回退、同候选 CI 和独立复核通过 |
| ARCH-P4 iPad 应用层 | P4.1–P4.8 已验收，候选 `7197889`，见[分阶段计划](#arch-p4-ipad-应用层迁移) | iPad 提取工程切换、会话、候选生命周期及拉伸工具，再逐项迁移旋转、草图和历史 | T1、T5–T8 及文件、样式、恢复回归通过，交付剩余入口清单 |
| ARCH-P5 交互与跨端 | [P5.1–P5.5 已验收，候选 `6118f27`](#arch-p5-交互与跨端)，依赖 P4 | 分离输入、渲染和选择，核对共享规则、跨端语义与文件互读 | T3、T6–T8 通过，区别原生探针、可见 UI 及人工验收，独立复核后再评估 Beta |
| BETA-1 锁定候选 | 待维护者评估，P3–P5 工程验收通过，尚未锁定 | 维护者核对工作区变更、版本、依赖、CI 运行链接、签名构建来源 | 每份结果绑定相同候选，差异明确复测，无私密材料入库 |
| BETA-2 人机与交付 | 待签收，正式签收依赖 BETA-1 | iPad 与 QA 按[人工清单](../guides/ipad-manual-acceptance.md)完成 A/B/C、文件、离线、读屏、长稳及独立用户测试 | [发布条件](review.md)逐项有证据。失败回到缺陷与新候选 |
| AND-1 Android 安全增量 | 进行中，[多草图切换](../reports/android-sketch-switch.md) | Android 从混合工程选择、只读原因和保留数据开始，扩大编辑前补往返测试；新增「切换草图」按钮、只读状态与 `ui-cycle` 探针 | 默认样件可编辑→只读→可编辑切换通过；不支持对象无损，完整 UI、真机与实体触笔待验 |
| DESIGN-1 图标接入 | 待核对 | 对照 A2 清单逐组接入，保留语义、命中和可访问性 | [样式矩阵](style.md)截图及真实尺寸通过 |

各 P 阶段的样件、依赖与回退详见[生产架构第 8 节](../10-production-architecture.md)。工程批次与产品任务分别验收。

## ARCH-P4 iPad 应用层迁移

基于 develop 的 `eb69c7d`。实测与独立复核见[逐阶段报告](../reports/arch-p4-ipad.md)。[P3 交接](../reports/arch-p3-transactions.md#p37-适配与-p4-接手)与[目标职责](e0.md)约束每一步。主开发者编写实现和测试，独立复核者只读核对差异与实际结果。每阶段必须先执行对应测试，修复失败后重跑并取得独立通过结论，才能开始下一阶段。保留原操作、撤销语义、文件版本和公开 ABI。回退时先取消在途请求、释放临时候选，再按逆序撤回未通过的阶段。不得对失败或结果不明的写入自动重发。

| 阶段 | 交付边界 | 必测项 |
|---|---|---|
| P4.1 工程切换 | ProjectCoordinator 准备独立实例，保留 PreparedOpen 和暂存文件所有权 | 双语路由、同修订重开、损坏输入、取消、存盘失败、新建 |
| P4.2 文档会话 | DocumentSession 串行管理核心、候选与历史，分离板件配方 | 同修订互斥候选、历史与恢复、失效后零写入 |
| P4.3 发布与预演 | EditorStore 统一正式快照发布，PreviewCoordinator 管理在途任务和代次 | 迟到、跨工程、取消、重复确认、内存告警 |
| P4.4 拉伸 | 抽离工具，首条完整路径贯通 UI 与会话 | 正负拉伸、无效输入、预演零写入、单次采纳、撤销重做与保存重开 |
| P4.5 旋转 | 迁移旋转输入、校验和采纳 | 轴与角度、失败、取消、历史 |
| P4.6 草图编辑 | 接入会话与统一发布，保留输入和绘制边界 | 笔迹、轮廓、尺寸、过期编辑、样式和截图 |
| P4.7 历史 | 统一撤销重做与特征编辑的失效、刷新和保存 | 历史分叉、重开、失败恢复和候选清除 |
| P4.8 集成 | 核对剩余入口、性能与回退，移交 P5 | T1、T5–T8、完整模拟器、跨端、真机与长稳、同候选 CI |

## ARCH-P5 交互与跨端

以 develop 的 `1a303a8` 为起点。按照 [E0 职责](e0.md)、[输入规则](../06-interaction-rules.md)和 [P4 接口边界](../reports/arch-p4-ipad.md#剩余入口与-p5-边界)执行。每步由主开发者实现、实测并记录指纹，独立只读复核通过再开始下一步。失败在本步返工和重测。保持文件、C ABI、共享求解和单次撤销语义。回退时先取消在途输入，再按相反顺序撤回对应接线、构建清单和自检。

| 顺序 | 交付边界 | 验收 |
|---|---|---|
| P5.1 草图输入 | SketchEditor 持有笔划、识别与抬笔判定，UIKit 采集输入。锁定工程、草图、工具与坐标系，拒绝过期事件 | 笔与手指互斥、取消、轻抖、尾点、变换失效、共享回放、模拟器及截图 |
| P5.2 画布与数值 | 抽出画布投影与绘制边界，DimensionPad 归设计系统，沿用样式和原位确认 | 旋转和缩放往返、标注显隐、计算器、选择与截图矩阵 |
| P5.3 三维视口 | 分离手势、选择策略、绘制及拾取入口，复用共享选择和推拉 | 近点、边面、双击、空白、导航与系统取消，选平面例外和推拉 |
| P5.4 Android | 分离平台触笔采集、画布绘制、会话编辑与验证入口，保留最小直线编辑范围、只读保护和共享规则 | AVD 历史样本、触点互斥、取消、变换、原生探针与可见 UI |
| P5.5 跨端集成 | 同一工程与计划经主机和两端回存，记录 T3、T6–T8 及遗留边界 | 主机、独立回读、双端模拟器、M4 三轮性能和长稳、同提交 CI。真人触笔和产品验收单列 |

## ARCH-P0.2 回归复查工作单

1. 先读 [C API](../../core/src/api/c_api.cpp) 的保存和导出、[既有待重建夹具](../../tests/core/features_io.cpp)、[Beta API 测试](../../tests/core/beta_c_api.cpp)。构建[完整主机](../../DEVELOPMENT.md)。确认公开入口是否可产生待重建状态，不绕过校验伪造产品结论。
2. 创建已引用的草图及实体，记录已提交版本、体积、历史与文件字节。只改源草图，确认 needsRebuild 与旧形状同时存在。分别尝试保存和两种导出，目标含新路径、已有文件，另设正常重建成功的对照组。
3. 预期未重建时不发布旧几何，旧文件原样保留，无额外历史。成功重建后回读新尺寸。若入口不可达，记录阻止条件与回归断言。主机证据不能代替 iPad 路径检查。
4. 交付[复现报告](../templates/evidence.md)，分别列出已复现、未复现、入口不可达和缺证据。任何修复另行立项。

## ARCH-E1 交接记录

状态（E1 交接时快照）：**已实现待签收**；E0 仍待审查，未开始 E2。仅涉及构建配置拆分与指纹范围变更，不改变业务代码、ABI、数据格式或既有未提交工作。当前结论：E1 验收通过（Windows 实机未测）；E2–E7 的后续状态见计划总表及各批记录。

- 实际入口：[根 CMakeLists.txt](../../CMakeLists.txt) 保留 project、选项、顺序控制与提前返回；[Dependencies.cmake](../../cmake/Dependencies.cmake)、[Core.cmake](../../cmake/Core.cmake)、[Platforms.cmake](../../cmake/Platforms.cmake)、[Tests.cmake](../../cmake/Tests.cmake) 分别负责依赖发现、交互与内核目标、平台分支/插件/Windows 历史目标、测试注册。`enable_language(RC)` 仍在根作用域 `WIN32 AND NOT CMAKE_CROSSCOMPILING` 条件内。
- 指纹：[workspace-fingerprint.py](../../scripts/workspace-fingerprint.py) 范围新增 `cmake/`，算法不变；旧指纹 `7410cf772eb351a1f3343e7103741cad36fd59c87164fb0fd873bf8f6203ba6e`（224 项）→ 新指纹 `0165daec44012aac03fb6b0af80bc860f8c10abab72e0eaa1322cde3fd1832db`（228 项）。
- 实施人实际命令（独立目录 `build/dsh-e1-interaction`、`build/dsh-e1-host`，OCCT 在 `build/occt-macos`）：`cmake -S . -B build/dsh-e1-interaction -DRAD3D_INTERACTION_ONLY=ON -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release`、增量构建、`ctest --test-dir build/dsh-e1-interaction --output-on-failure --no-tests=error` 7/7；`cmake -S . -B build/dsh-e1-host -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$(brew --prefix)" -DOpenCASCADE_DIR="$PWD/build/occt-macos" -DRAPIDJSON_INCLUDE_DIR="$(brew --prefix rapidjson)/include"`、增量构建、`ctest --test-dir build/dsh-e1-host --output-on-failure --no-tests=error` 42/42；拆分前后测试名称/顺序与编译命令一致。
- 验收人提供（独立在 `build/e1-baseline.WESeDabI` 复核，非实施人自测）：交互 7/7、主机 42/42、增量构建成功；iPad 预览、模拟器、iphoneos 与 Android CMake 配置均通过；前后三种 iPad 目标类型、源列表及构建设置对比一致，Android 与主机编译链接参数一致。
- 未验证（E1 交接时）：Windows 实机、移动端完整编译运行、远程 CI；当时 E0 与 E1 均未正式签收、未开始 E2。后续 E1 验收通过（Windows 实机未测），E0 审查与 E7 维护者签收仍待办。
- 回退边界：仅回退根 `CMakeLists.txt`、四个 `cmake/*.cmake` 与 `scripts/workspace-fingerprint.py` 的本次变更，保留 `core/document/dependencies.cpp` 及两项新增测试等既有未提交工作；不改变已有目标、链接、编译参数、平台条件与提前返回。

## ARCH-E2 交接记录

状态：**验收通过**（验收人独立复验；Windows 实机、远程 CI 未测）；前置 E1 构建配置验收通过（Windows 实机未测），后续 E3 已开始。仅迁移、登记源清单与修正引用，不改业务逻辑、公开接口、数据格式或历史证据结论。

- 迁移：按 [e0-files.md](e0-files.md) E2 清单用文件系统移动 35 项实现/私有头至 `core/src/{api,document,execution,geometry,i18n,interaction,plugins,sketch,storage,exchange}`；23 个 `core/include/rad3d` 公开头保持原位与内容不变；`e0-files.md` 冻结未改；E3–E5 文件未移动。35 项迁移前后 SHA-256 与文件模式一致；`core/document/dependencies.cpp` 等既有未提交增补随迁保留，`tests/core/dependencies.cpp` 与 `tests/core/topology_readback.cpp` 原位保持。
- 构建与引用：`cmake/Core.cmake` 按领域登记 `RAD3D_API/DOCUMENT/EXECUTION/GEOMETRY/I18N/INTERACTION/PLUGIN/SKETCH/STORAGE/EXCHANGE_SOURCES` 并由现有 `rad3d_core`、`rad3d_interaction` 汇总；`preview_job.cpp` 仍仅非 Android、`plugins.cpp` 仍仅 WIN32。`cmake/Tests.cmake` 为需要私有头的测试目标添加 `PRIVATE` include；`cmake/Platforms.cmake` 更新历史 Windows 查看器私有 include；`tests/*.cpp` 私有头改为私有 include；`scripts/check-i18n-keys.py` 更新目录。iPad Bridge 与 Android JNI 仅含公开头，无需修改。
- 跨域依赖：调用者、提供者、用途、公开替代与复核阶段见 [工程地图](structure.md#arch-e2-跨域私有依赖)。
- 实际自查命令与结果：迁移脚本校验 35 项内容/模式一致、23 公开头哈希不变；`python3 -B scripts/check-i18n-keys.py` 通过（593 entries、599 literal calls、14 dynamic names）；`cmake -S . -B build/e2-selfcheck-host -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$(brew --prefix)" -DOpenCASCADE_DIR="$PWD/build/occt-macos" -DRAPIDJSON_INCLUDE_DIR="$(brew --prefix rapidjson)/include" -DCMAKE_EXPORT_COMPILE_COMMANDS=ON` 成功并识别 OCCT 8.0.2，`ctest --test-dir build/e2-selfcheck-host -N` 注册 42 项；`cmake -S . -B build/e2-selfcheck-interaction -DRAD3D_INTERACTION_ONLY=ON -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release -DRAPIDJSON_INCLUDE_DIR="$(brew --prefix rapidjson)/include" -DCMAKE_EXPORT_COMPILE_COMMANDS=ON` 成功，`ctest -N` 注册 7 项。编译数据库核对 66 条（27 个核心/交互源）及测试私有 include 传递通过，生产目标未暴露 `core/src`。未执行完整编译或全套测试，由验收人独立构建测试。
- 验收人提供（E2 独立验收通过）：35 文件哈希一致、公开头及全局符号不变；C11、7 项交互、42 项主机、STEP 孔位、iPad 模拟器、Android AVD 与链接修复均通过；Windows 实机、远程 CI 未测。
- 指纹（验收口径）：验收人记录的 E2 迁移前基线为 `0165daec44012aac03fb6b0af80bc860f8c10abab72e0eaa1322cde3fd1832db`（228 项，即 E1 完成后）；E2 完成后为 `9a93f1ec9a1486af66ec331eb24b866f9d4b657fd8db61ee704850a1c59b7914`（228 项）。此前记录的 `61ac6d7c4a89a112ea21d6a9214b0ed31ee3480ae018c6d478252f4e9fefcd84` 是 E2 移动文件后、更新引用前的中间状态，不作为迁移前基线；范围（含 `cmake/`，224→228）与算法沿用 E1 不变。
- 复验与未验证：验收结论见上；未单独覆盖的 iphoneos/完整 iPad 预览、Windows 实机与远程 CI 以对应平台记录为准。公开头注释中的旧路径文字按公开头不变要求保留。
- 回退边界：将该 35 项移回原目录，恢复 `cmake/Core.cmake`、`cmake/Tests.cmake`、`cmake/Platforms.cmake`、测试私有 include、`scripts/check-i18n-keys.py` 及活动文档/注释路径；保留其他未提交与未跟踪成果，不回退业务逻辑、ABI、存储格式或公开头。

## ARCH-E3 交接记录

状态：**验收通过**（验收人提供：结构验收通过，模拟器、M4 自动回归与独立回读通过；未人工持笔；Windows 实机、远程 CI 未测）；前置 E1、E2 验收通过（Windows 实机未测），后续 E4 已开始。仅做文件迁移、构建/扫描/文档路径同步与 CMake 预览源集合修复，不改业务语义、会话实现或 Swift 源码内容。

- 迁移：按 [e0-files.md](e0-files.md) E3 清单用文件系统移动 34 项 Swift 至 `apps/ipad/Rad3D/{App,Home,Editor,Projects,Adapters,DesignSystem,Localization,Licenses,Verification}`；每项迁移前后 SHA-256 与模式一致，Swift 源码内容未改；`e0-files.md` 冻结未改，E4–E7 文件未移动，原有未提交/未跟踪成果保留。
- 构建与扫描：`apps/ipad/CMakeLists.txt` 更新全部 Swift 路径，正式版 43 个 Swift 各恰好出现一次；预览分支仅补 `Rad3D/DesignSystem/SketchStyle.swift`（修复既有预览构建在 `Rad3DApp.swift:19,21` 缺 `AppThemePreference`/`SketchStyle`），预览保持独立且不引入 OCCT/Bridge；`scripts/check-sketch-style.py` 改为递归扫描 `Editor/Tools/Sketch` 下全部 Swift（保留 `ContentView+Sketch.swift` 既有局部检查，必需路径缺失即失败），`scripts/check-ipad-i18n.py`、`scripts/audit-ipad-q05.sh` 与 `tests/release/ipad_release_checks.py` 路径同步，`check-ipad-i18n` 迁移前后扫描集合按映射一致（36 项）；活动文档路径同步，AGENTS 路径已更新；历史报告仅修 73 个链接目标（正文/结论未改）。
- 调用链与写入点：打开/预览/确认/取消调用链、临时副本与正式写入点见 [工程地图](structure.md#arch-e3-打开预览确认取消调用链与写入点)。
- 实际自查命令与结果：迁移清单校验 34 项哈希/模式一致；`python3 -B scripts/check-sketch-style.py` 通过（递归新增嵌套文件负例被发现、必需路径缺失负例非零退出）；`python3 -B scripts/check-ipad-i18n.py` 通过（Files=94、InfoPlist=3、UI=669、850 AppText 调用、0 硬编码中文）；`bash -n scripts/audit-ipad-q05.sh` 通过、`./scripts/audit-ipad-q05.sh` 静态通过；`python3 -B tests/release/ipad_release_checks.py` 5 项通过；`python3 -B scripts/check-i18n-keys.py` 通过（593 entries、599 calls、14 dynamic names）。未自行构建或运行设备/模拟器测试，由验收人复验。
- 指纹：E3 迁移前工作区 `9a93f1ec9a1486af66ec331eb24b866f9d4b657fd8db61ee704850a1c59b7914`（228 项）→ E3 后 `97ce6c480fd327831b0847fb65d878beffb0fde146432804008ef92390f5a235`（228 项）；范围与算法沿用 E1 不变。
- 复验与未验证：验收人提供 E3 结构验收通过，模拟器、M4 自动回归与独立回读通过，预览源集合修复后预览已实测编译通过；未进行人工持笔、Windows 实机与远程 CI。
- 回退边界：将 34 项 Swift 移回原位，恢复 `apps/ipad/CMakeLists.txt`、`scripts/check-sketch-style.py`、`scripts/check-ipad-i18n.py`、`scripts/audit-ipad-q05.sh`、`tests/release/ipad_release_checks.py`、活动文档/注释路径与历史报告链接目标；保留其他未提交与未跟踪成果，不回退业务语义、会话实现、Swift 源码或公开头。

## ARCH-E4 交接记录

状态：**验收通过**（验收人提供：三次构建、26 个 JNI 导出匹配、AVD 只读与草图切换及跨端互读含 sweep 重建通过；未人工持笔）；前置 E3 结构验收通过，后续 E5 已开始。仅迁移 Android JNI 实现并同步路径，不改业务语义、包名、ABI、JNI 内容或 Gradle 根入口。

- 迁移：按 [e0-files.md](e0-files.md) E4 清单用文件系统移动 1 项 `apps/android/native/rad3d_jni.cpp` → `apps/android/app/src/main/cpp/rad3d_jni.cpp`；迁移前后 SHA-256 与文件模式一致，JNI 内容字节未变；`e0-files.md` 冻结未改，E5–E7 文件未移动，原有未提交/未跟踪成果保留。
- 构建与引用：`cmake/Platforms.cmake` 的 `rad3d_android` 源路径更新为新位置；`apps/android/app/build.gradle` 仍以 `path file('../../../CMakeLists.txt')` 指向根 CMake，`ndkVersion '27.0.12077973'`、`abiFilters 'arm64-v8a'` 及 Java 包名 `org.rad3d.android`/JNI 符号未改；活动文档/工程地图路径与历史报告仅 7 个链接目标同步（正文/结论未改）；AGENTS 无旧 Android 路径需改。
- 实际自查命令与结果：迁移清单校验 1 项哈希/模式一致；CMake 新源路径存在且旧路径无引用；Gradle 根 CMake 指向与包名/ABI/JNI 静态核对一致；`bash -n scripts/build-android.sh scripts/test-android.sh scripts/test-interop.sh` 通过；全部 Markdown 本地目标核对 1243 个，缺失 0、损坏锚点 0。未自行构建或操作设备，由验收人复验。
- 指纹：E4 迁移前工作区 `97ce6c480fd327831b0847fb65d878beffb0fde146432804008ef92390f5a235`（228 项）→ E4 后 `7997420d7fdc53df377dc6fd208ac6837d41e021f2d5e1454f39386d941c4feb`（228 项）；范围与算法沿用 E1 不变。
- 验收人提供（E4 独立验收通过）：三次构建、26 个 JNI 导出匹配、AVD 只读与草图切换、跨端互读（含 sweep 重建）通过；未人工持笔。
- 未验证：Android 完整构建/AVD/互读/真机/实体触笔及人工持笔、Windows 实机、远程 CI；E4 待验收人独立复验。
- 回退边界：将 `rad3d_jni.cpp` 移回 `apps/android/native/`，恢复 `cmake/Platforms.cmake`、活动文档/工程地图路径与历史报告链接目标；保留其他未提交与未跟踪成果，不回退业务逻辑、包名、ABI、Gradle 根入口或 JNI 内容。

## ARCH-E5 交接记录

状态：**验收通过**（验收人提供：两次运行 host 42、interaction 7、release 5 项、STEP 孔位正反例通过，源哈希与 mtime 稳定）；前置 E4 验收通过，后续 E6 已开始。仅迁移测试文件并同步路径、CI、文档与锁忽略，不改业务语义、测试名称/断言或夹具字节。

- 迁移：按 [e0-files.md](e0-files.md) E5 清单用文件系统移动 40 个测试文件：31 个至 `tests/core`、8 个至 `tests/interaction`、1 个至 `tests/release`（`ipad_release_checks.py`）；`tests/fixtures` 与 `docs/examples` 原位保留，夹具字节未改；`e0-files.md` 冻结未改，E6–E7 文件未移动，原有未提交/未跟踪成果保留。38 项迁移文件字节不变；`tests/release/ipad_release_checks.py` 仅 `ROOT` 调整为 `parents[2]`，`tests/core/recovery.cpp` 仅注释路径修正，均不改断言/行为。
- 构建与引用：`cmake/Tests.cmake` 更新测试源路径（含四个 beta suite 动态路径 `tests/core/${beta_suite}.cpp`），目标名、CTest 名称、夹具宏路径与私有 include 保持；`.github/workflows/ci.yml` 的 Python 入口改为 `tests/release/ipad_release_checks.py`；活动文档、`core/src/document/document.cpp` 注释与 `plugins/example/README.md` 路径同步；历史报告仅 17 个链接目标同步（正文/结论未改）；AGENTS 无旧测试路径需改。`.gitignore` 新增 `*.rad3d.lock`；现有 `tests/fixtures/arch-p1.1-broken.rad3d.lock` 原位保留未改。
- 夹具隔离核对：测试对 `RAD3D_FIXTURES`/`RAD3D_STEP_FIXTURE`/`RAD3D_STEP_PAIR_FIXTURE` 仅做只读打开/检查；需要写盘或加锁的路径使用临时目录、副本或构建目录（`step_import` 生成物仍落构建目录供 `test-step-hole.sh` 使用），无源夹具锁/写步骤；测试生成的临时输出不影响 `tests/fixtures` 字节。
- 实际自查命令与结果：迁移清单校验 40 项哈希/模式与冻结表摘要；`cmake/Tests.cmake` 39 个 C++ 测试源（35 个显式路径 + 4 个动态 `tests/core/${beta_suite}.cpp` 的 beta suite）全部存在，14 个显式 `add_test(NAME ...)` 名称与迁移前一致；`tests/core/recovery.cpp` 注释路径同步为 `tests/core/verify.cpp`；`python3 -B tests/release/ipad_release_checks.py` 5 项通过；`git check-ignore` 确认既有 `.rad3d.lock` 被忽略；未执行构建/设备/网络操作。
- 指纹：E5 迁移前工作区 `7997420d7fdc53df377dc6fd208ac6837d41e021f2d5e1454f39386d941c4feb`（228 项）→ E5 后 `12079942ff3a315e756d1c1f9a9a7d545d69ee12f876123f26c01985733b7960`（227 项，新增 `*.rad3d.lock` 忽略使既有锁不纳入）；范围与算法沿用 E1 不变。
- 验收人提供（E5 独立验收通过）：两次运行 host 42/42、interaction 7/7、release 5 项、STEP 孔位正反例通过；源文件哈希与 mtime 稳定。
- 复验与未验证：验收结论见上；Windows 实机、远程 CI、人工持笔及本轮未列出的设备路径以对应平台记录为准。
- 回退边界：将 40 个测试文件移回 `tests/` 原路径，恢复 `cmake/Tests.cmake`、`.github/workflows/ci.yml`、`tests/release/ipad_release_checks.py` 的 `ROOT`、`tests/core/recovery.cpp` 注释、活动文档/注释与历史报告链接目标，并移除 `.gitignore` 的 `*.rad3d.lock` 规则；保留其他未提交与未跟踪成果，不回退测试断言、业务语义、夹具来源或既有锁文件。

## ARCH-E6 交接记录

状态：**验收通过**（独立验收人 Codex 本地复核通过；`f97f9bdf277ccf3edf93c9c4463d2ceb26290d04` 同 SHA 第 3 轮 CI 52122359444 六项全过）；前置 E5 验收通过，后续 E7 工程实施及 QA 已完成、待维护者各角色签收。仅新增结构检查器与 CI 接入并修正历史日志链接呈现，不改业务代码、测试、夹具、冻结映射或既有迁移结论。

- 检查器：新增 [scripts/check-structure.py](../../scripts/check-structure.py)（仅标准库，静态解析实际 CMake 目标/源清单、include 与链接声明）：校验源清单存在/重复/大小写、四个 beta suite 动态路径、正式 iPad 43 个 Swift 与预览 2 个 Swift 的逐目标缺失/重复、公开/私有头与 include 解析、内核反向依赖、目标链接图无环与 `rad3d_interaction` 独立链接、Android/网站结构、遗留路径、Markdown 本地目标与 CI 接入。已知例外精确到文件/头对并输出 source、target、reason、owner、configs、ptask、review（10 项依赖例外 + 1 项公开头冻结注释例外），无目录豁免。
- 历史报告与链接：`docs/reports/ipad-beta-recheck-2026-12-25.md` 的 10 个 `build/` 日志链接改为行内代码路径，正文与历史结论未改；本地 Markdown 目标检查恢复严格存在性校验，不豁免 `build/` 或 `.deps/`。
- CI：[.github/workflows/ci.yml](../../.github/workflows/ci.yml) 在 interaction-and-guards、ipad-core、ipad-release、ipad-simulator 四个既有任务及新增 android-structure 任务调用检查（Android 任务逐个 `bash -n` 三份脚本）；新增 website-build 任务按 `package-lock.json` 执行 `npm ci`、`npm run build` 并核对生成的 `assets/js/site.js`。CI 未由实施人运行，由验收人复验。
- 实际自查命令与结果：当前工作区 `python3 -B scripts/check-structure.py` 通过：`PASS structure targets=22 interaction_sources=7 swift_formal=43 swift_preview=2 known_exceptions=10 test_private_includes=16 dependency_exceptions=10`；按 `git ls-files --cached --others --exclude-standard` 中实际存在文件构造的无 ignored/build 目录干净副本（438 文件）正例通过；在干净临时副本中注入旧路径、正式/预览漏列 Swift、正式/预览重复 Swift、重复 C++ 源、动态 beta 旧路径、核心反向 include、公开头私有头泄露、公开 include 泄漏、interaction 链接依赖、interaction OCCT include、CI 检查缺失、文件名大小写错误及缺失 `build/` 日志链接，均非零退出并指出文件/目标；工作区源码未被负向测试修改。
- 远程 CI 与返工：基线 `207f4d4` 的 [CI 52113721706](https://github.com/RadStudioTeam/Rad3D/actions/runs/52113721706) 保留为失败记录——主机 42 项通过后因 Gmsh 库缺失失败，模拟器两轮延迟门槛失败；返工 `f97f9bdf277ccf3edf93c9c4463d2ceb26290d04` 的 [CI 52122359444](https://github.com/RadStudioTeam/Rad3D/actions/runs/52122359444) 在运行器短缺后同 SHA 第 3 轮总结果 **success，六项全过**。返工仅调整隔离 venv Gmsh 与模拟器环境，不放宽阈值、不跳过测试；旧 Air 模拟器超限与 Gmsh 失败链接保留，不宣称 Air 性能已解决。
- 独立验收人 Codex 提供（本地复核）：从索引文件集合导出干净副本通过；11 项违规注入被拒绝；CMake File API 核对 `rad3d_interaction` 7 个源无外部依赖；网站 `npm ci`/`npm run build` 生成产物一致。返工后按工作流隔离 venv 安装 Gmsh 4.15.2，`initialize`/`finalize` 成功；STEP 孔位 6/8 及镜像反例通过；专用 iPad mini (A17 Pro) / iOS 27.3 模拟器完整回归通过，100 样本 P95：input 27.597 ms、drag 38.771 ms、cut 41.084 ms；Bambu Studio 与 Gmsh 双样件独立回读通过。此结果为本次模拟器回归，区别于此前 M4 真机自动验收，不含人工持笔。
- 指纹：E6 迁移前工作区 `12079942ff3a315e756d1c1f9a9a7d545d69ee12f876123f26c01985733b7960`（227 项）→ E6 后 `2fb151bd6d4316cb4f13182896f8c5a7a90dfad53ac06199d1fbba8130dbe8d9`（228 项）；范围与算法沿用 E1。
- 指纹补充：CI 环境返工前 `2fb151bd6d4316cb4f13182896f8c5a7a90dfad53ac06199d1fbba8130dbe8d9`（228 项）→ 返工后 `2b3207904f2c6aa8229ceb37246e6439fa992c2e97aba34cf62877423d11ff42`（228 项）；E6 迁移前基线 `12079942ff3a315e756d1c1f9a9a7d545d69ee12f876123f26c01985733b7960`（227 项）保留。
- 最终远程验收：`f97f9bdf…` 第 3 轮 CI 52122359444 主机 42 与 STEP 孔位 6/8 镜像拒绝、模拟器 iPad mini (A17 Pro) / iOS 26.5 完整回归通过（100 样本 P95：input 27.450、drag 42.136、cut 50.570 ms）、双 STEP/STL 独立回读通过；此前 M4 真机自动验收与本次模拟器结果分开记录，未做人工持笔。
- 复验与未验证：独立验收人 Codex 本地复核与最终 CI 见上；E6 已验收通过；旧 Air 模拟器超限与 Gmsh 失败记录保留；人工持笔、Windows 实机及发布级验收仍未完成，E7 工程实施及 QA 已完成、待维护者各角色签收。
- 回退边界：移除 `scripts/check-structure.py`，恢复 `.github/workflows/ci.yml` 原有任务/步骤、历史报告原链接呈现及活动文档/计划记录；保留此前全部迁移成果、测试、夹具、`.gitignore` 锁规则与冻结映射；不改变业务代码、测试断言、构建参数或历史结论。

## ARCH-E7 交接记录

状态：**工程实施及 QA 已完成（2026-12-28 独立验收人 Codex 验收通过），待维护者各角色签收**（E0 审查状态保留、未代签、未锁定 Beta、未发布）；E1–E6 验收通过，E7 仅做文档、索引、状态与活动链接收口。完整交接见 [ARCH-E7 收口交接报告](../reports/arch-e7-closeout.md)。

- 基线与盘点：同批实现 `207f4d4`、返修 `f97f9bdf277ccf3edf93c9c4463d2ceb26290d04`；E7 输入指纹 `2b3207904f2c6aa8229ceb37246e6439fa992c2e97aba34cf62877423d11ff42`（228 文件）；E7 原盘点 434，排除锁 1，保留 323，迁移 110，另增 4 个 cmake 模块与检查器共 438（本报告另计）；验收实测 439 文件（含本报告）、Markdown 90 份。代码与 CI 基线仍为 `f97f9bd`，最终文档提交号由验收人提交后给出，不预造。前后指纹链保留：`12079942…`（227）→ `2fb151bd…`（228）→ `2b320790…`（228）。
- 核对：E0 目标树、契约兼容表、迁移差异、精确依赖例外（10 项 + 1 项公开头冻结注释）、各平台日志、责任人与逐批回退已写入报告；iPad 打开/预览/确认/取消调用链与正式写入点见[工程地图](structure.md#arch-e3-打开预览确认取消调用链与写入点)；Android JNI 注册/关闭顺序见报告与现有源码/文档。
- 验证口径：E6 最终 CI 第 3 轮六项全过；本地 QA 证据路径以行内代码记录于报告，不建本地链接。E7 **实施方**仅做文档/链接改动，未重跑构建、设备或 CI，未联网；**独立验收人 Codex** 另于 2026-12-28 从 `f97f9bdf277ccf3edf93c9c4463d2ceb26290d04` 的 `git archive` 干净副本按 DEVELOPMENT.md 复核：`docs-quickstart` 交互 7/7、单跑 `interaction.selection` 1/1、复用已构建 OCCT 8.0.2 的 `docs-host` 42/42、`ipad_release_checks.py` 5/5、`test-step-hole.sh build/docs-host` 厚 6/8 与镜像拒绝通过；日志与口径见[E7 报告](../reports/arch-e7-closeout.md)，本地日期与 2026-12-27 CI 分开记录。后续独立验收于 2026-12-28 确认工程实施及 QA 完成、验收通过，详细实测与检查见报告。
- 未解除阻塞：历史 mixedSoak 推拉特征 #5 故障已在 P0 复现并在 P2 工作区通过 M4 与模拟器全时长测试，发布候选须另验；MPL 逐文件声明缺口未放宽；签名归档/TestFlight、真实 Apple Pencil 与人工验收、系统文件选择器、真机长稳/性能、Q05 飞行模式/VoiceOver、离线与独立用户测试未完成；Android 完整 UI/实体触笔/真机、Windows 实机、旧 Air 模拟器性能未验或未解除。
- 责任人与签收：产品维护者及各角色签收仍待办，未代签；工程/内核/iPad/Android 维护者按报告职责表确认；QA/独立验收人 Codex 的 E6 与 E7 独立验收均已完成（E7 为 2026-12-28），两者记录区分；E0 审查状态保留；发布维护者未锁定候选、未发布。保留当前未提交记录。
- 回退边界：E7 仅涉及 Markdown 与四个官网 HTML 的活动分支链接；回退只撤销本批文档/链接并恢复索引/状态，不影响 E1–E6 代码、测试、夹具、构建参数、冻结映射与历史结论。


## iPad 模拟器输入延迟返工验收

本记录保留各版失败、局部结果与证据边界；阈值仍为 30/50/300 ms，Beta 状态不变。后续干净环境与远端结果以同一提交的 Actions 和验收交接为准。

- 历史失败保留：`1fe3b39` 的 CI 52143752665 两次超标（输入/拖动/切削 P95 ms：`43.640/54.972/63.227`、`43.568/48.732/65.672`）。同机 iOS 27.3 原版输入 P95 为 `113.285/26.159/42.595`；首版三组输入/拖动/切削为 `40.827/47.866/34.194`、`57.706/23.453/38.607`、`18.270/44.909/39.058` ms，输入仍超标，首版退回。
- 第二版：保留 `ViewCube` 等值输入与空 `SketchOverlay` 不挂载；在 SwiftUI 状态同步后直接调用 `MTKView.draw()`，以提交计数确认成功，否则回落 `setNeedsDisplay()`。本机 Release（iPad mini (A17 Pro) / iOS 27.3，`--verify-input-latency` 三组 100 样本合成到 draw 提交，P95 输入/拖动/切削 ms）为 `4.971/30.979/15.091`、`3.405/11.583/12.801`、`3.314/12.672/43.425`，阈值仍为 30/50/300 ms；**仅局部通过、全量失败**。完整 `scripts/test-ipad.sh` 的 `--verify-kernel` 拾取失败：`previewPencil`、`bodyTapZero`、`doubleTapBody`、`edgeToolPersist`、`crossBodyGuard`、`regionMultiReset`、`planePickStep` 均 false（本机 `build/qa-latency-full.log`），第二版已退回；二版工作区指纹 `f9bc75d12baee08d922d9dad73f0460d66b85fe292159333979141aec12121e6` 仅是该局部记录，不作为最终候选。
- 第三版失败：改为退出 SwiftUI 更新事务后主线程异步合并绘制，恢复了全部拾取（同机原版拾取通过），但完整脚本输入/拖动/切削 P95 仍为 `42.321/64.144/65.534` ms；同机独立三组输入为 `64.256/43.514/24.165` ms、拖动为 `73.413/38.901/17.034` ms，性能未达标，第三版退回。第三版指纹不作为最终候选，数据仅作历史记录。
- 第四版实现：首次非空网格（含空场景到有实体）、布局/尺寸变化与挂窗、前后台生命周期变化仍走系统绘制；仅在已成功提交且场景稳定后，连续相机/预览更新才走低延迟同步提交。保留系统绘制排队检查、提交签名去重、重入保护、尺寸/drawable 校验与 `setNeedsDisplay()` 失败回退；`preview=result` 的非空网格 identity 切换在首次系统绘制完成后按稳定场景处理。第四版工作区指纹为 `ca0961b71563eee2c9a3f47421ee3cee9c7400585dca113a59eb4bf691146a54`。
- 第四版本机记录：`build/qa-latency-full4b.log` 中 `--verify-kernel` 全部拾取检查通过，`--verify-input-latency` 输入/拖动/切削 P95 为 `5.209/42.957/28.438` ms；随后中文 `test-ipad-openurl.py` 在等待测试库时超时（Missing test library），未完成该中文 URL 流程及后续全量步骤，整套未跑完。`build/qa-latency-v4b.log` 独立三次（输入/拖动/切削 P95 ms）：`5.839/130.375/74.219`（拖动超标）、`5.856/31.540/41.897`、`3.716/16.991/24.158`。
- 证据边界与风险：现有日志无分阶段耗时、启动参数/环境、窗口与 GPU 排队记录；中文测试库超时和拖动 `130.375` ms 的根因均无分段证据，不能据此归因。当前改动仅涉及渲染调度及叠加层；第四版的稳定场景直接提交、`preview=result` 非空 identity 切换、Metal 异步 present 与 SwiftUI 图层合流、同一 runloop 多次更新合并仍需以同一提交的结果核查；100 样本为合成到 draw 提交，不是真实显示或持笔。

## Beta 发布待办

- 2026-12-27 检查基线中，`python3 scripts/check-licenses.py` 扫描 202 份文件，200 份缺少逐文件 MPL 声明。维护者决定本轮暂缓批量修改。发布前由维护者核对第一方文件范围，保留第三方原文，单独处理并复跑许可检查和受影响构建。当前许可检查未通过。
