# 开发执行计划与交接表

[文档中心](../README.md) · [已批准架构](../10-production-architecture.md) · [合并与发布条件](review.md)

本轮以 `19f3eaf` 及未提交工作区为盘点基线。历史报告只证明其记录的构建。完成任务后更新此表的状态、对应修订和证据链接；分支变化后按影响复测。架构阶段用 ARCH-P，产品交付用 BETA，历史 S/M 和各专题 T 不混用。

## 当前能力与未完成工作

| 范围 | 已有依据 | 未签收或边界 |
|---|---|---|
| 主机内核 | [本轮重建](../reports/engineering-baseline.md)，[特征测试](../../tests/features.cpp)、[文件往返](../../tests/features_io.cpp) | 40 项覆盖特定夹具。持久引用、批事务、全部制造场景仍待验证 |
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

E 编号管理工程布局和依赖，P 编号管理产品架构与行为。E0–E7 已纳入正式计划。当前仅交付 E0 审查稿，审查通过且取得实施授权后再启动 E1。暂停新增大规模功能，保留已有 P 阶段成果和失败证据。

| 任务 | 前置与状态 | 主责和交付物 | 退出条件 |
|---|---|---|---|
| ARCH-E0 盘点 | 已编制，待审查 | 工程维护者提交目标树、文件对照、例外及回退方案 | 清单覆盖、路径检查通过，维护者审定范围 |
| ARCH-E1 构建 | E0 通过，待开始 | 构建维护者拆出依赖、核心、平台、测试配置 | 目标、预设、平台条件和产物路径等价 |
| ARCH-E2 核心 | E1 通过，待开始 | 内核维护者分离公共头与实现 | ABI、主机、交互及双端桥接复验 |
| ARCH-E3 iPad | E2 通过，待开始 | iPad 维护者按职责归组，更新 CMake 与扫描 | 预览、模拟器、设备构建和受影响真机路径复验 |
| ARCH-E4 Android | E3 通过，待开始 | Android 维护者迁入标准 JNI 目录，核对包边界 | APK 加载、受限编辑、只读与互读复验 |
| ARCH-E5 测试 | E4 通过，待开始 | QA 分组测试、隔离夹具，维护脚本入口 | 测试集合无丢失，连续运行不修改源树 |
| ARCH-E6 约束 | E5 通过，待开始 | 工程维护者接入边界检查和 CI | 正例通过，违规样例被拒，同修订 CI 可追溯 |
| ARCH-E7 收口 | E6 通过，待开始 | 维护者与独立评审人核对文件、规则及证据 | 活动旧路径清零，交接和回退可复核，签收后解除候选锁定限制 |

### 与 ARCH-P 和 Beta 的先后关系

1. **E0 → E1 → E2 → E3 → E4 → E5 → E6 → E7** 为当前主线。P0 贯穿各批，E1 前冻结同工作区基线，E7 后按新路径重新建立基线。影响数据安全、阻断构建或回归的 P1/P2 缺陷可单独修复并更新基线，禁止混入路径提交。
2. **E7 和相应 P0 证据完成 → P1 与 P2 并行收口 → P3 → P4**。P3 至少需要 P1 交付防线与 P2 首批引用验证，P4 从拉伸开始。已有 P2.1 只读查询不能代替持久引用验收。
3. **P4 → P5** 迁移交互。**P3 与 P4 → P6** 试点 Agent，可与 P5 并行。**P7** 按实例或大模型需求启动，依赖相应用例的 P2 引用和 P3 事务证据，涉及移动工具时复用 P4。
4. **E7 → BETA-1 正式锁定 → BETA-2 正式签收**。此前测试保留为预检。P1/P2 中影响当前交付的错误必须关闭，P3–P7 未纳入本版的新增能力不因排期成为发布条件。已纳入候选的变更必须复验。

## 既有工作与后续队列

状态依次记录待开始、进行中、已实现待验、已验收。阻塞时另列原因、可继续的范围和解除条件。以下为建议执行顺序。维护者按任务指定负责人，未分配不视为开工。缺陷修复与产品验收可以并行。

| 工作项 | 状态与前置 | 责任范围及交付物 | 退出条件 |
|---|---|---|---|
| ARCH-P0.1 基线与入口 | 进行中，[基线入口与指纹](../reports/arch-p0.1-baseline.md) | 内核与 QA 记录构建、命令写入口、公开 ABI、旧文件夹具和真机预算 | 当前工作区指纹（224 文件，见基线报告）与命令/历史样件覆盖表已记录，仍需正式候选及同设备性能基线 |
| ARCH-P0.2 待重建导出 | 已实现待验，[报告](../reports/arch-p0.2-pending-rebuild-export.md) | 复现并补回归：保存原有检查；导出在待重建时拒绝，iPad 映射与模拟器检查通过 | T4 的待重建分支已分 STEP/STL 和 API/UI 记录；超大圆角失败分支主机通过，Android 常规探针与 iPad 独立回读通过，真机待补 |
| ARCH-P0.3 拓扑与尺寸 | 已实现待验：[首轮 T2/T3/T7 样件](../reports/arch-p0.3-hole.md) 与[补充拓扑回读夹具](../reports/arch-p0.3-topology-readback.md)；双端模拟器回归和互读通过，真机与写盘中断待验 | 内核建立错孔位、非平面重排、轮廓拆分、旧工程回读夹具 | T2/T3/T7 已有对照组与反例；轮廓重排/拆边/相似面缺口已由 ARCH-P1.2 修复并回归 |
| ARCH-P1.1 交付状态检查 | 已实现待验（[P0.2 报告](../reports/arch-p0.2-pending-rebuild-export.md)、[修复流程](../reports/arch-p1.1-broken-repair.md)） | G/I：统一待重建及失败特征检查，保留诊断副本读写，iPad 标示失败编号并通过特征历史参数编辑修复诊断工程 | 待重建时 STEP/STL/保存均拒绝且旧字节不变；诊断副本在 iPad 模拟器打开、拒绝导出、改圆角参数重建并回读成功；Android 修复流程与真机待验 |
| ARCH-P1.2 引用唯一性 | 已实现待验，[P0.3 补充报告](../reports/arch-p0.3-topology-readback.md) | 内核：草图 cell/regions/Loft/Sweep 轮廓换序检查、直边越出候选 span 拒绝、相似面歧义显式诊断 | 三类 `KNOWN-GAP` 已翻转为拒绝，并补 Sweep 路径与旧 regions 换序；主机 42/42、交互 7/7；失败节点与旧模型/撤销保持，重选可恢复；移动端实际界面操作待补 |
| ARCH-P2.1 只读依赖图 | 已实现待验，[报告](../reports/arch-p2.1-dependency-graph.md) | 内核 `Document::dependencyGraph()` + C ABI 两查询 + iPad/Android 桥接 + iPad 对象面板只读依赖摘要（节点/关系/失败/待重建/分离）与单选实体下游特征 + `revision` 快照与 `affectedFeatures` 闭包 | 主机 25 断言、C11 头、两端桥接查询、iPad 可见摘要与完整套件通过；逐边 UI、版本化引用与旧文件迁移待做 |
| BETA-1 锁定候选 | 预检中，无签名设备包通过，正式锁定等待 E7 | 维护者核对工作区变更、版本、依赖、CI 运行链接、签名构建来源 | 每份结果绑定相同候选，差异明确复测，无私密材料入库 |
| BETA-2 人机与交付 | 待签收，正式签收依赖 BETA-1 | iPad 与 QA 按[人工清单](../guides/ipad-manual-acceptance.md)完成 A/B/C、文件、离线、读屏、长稳及独立用户测试 | [发布条件](review.md)逐项有证据。失败回到缺陷与新候选 |
| AND-1 Android 安全增量 | 进行中，[多草图切换](../reports/android-sketch-switch.md) | Android 从混合工程选择、只读原因和保留数据开始，扩大编辑前补往返测试；新增「切换草图」按钮、只读状态与 `ui-cycle` 探针 | 默认样件可编辑→只读→可编辑切换通过；不支持对象无损，完整 UI、真机与实体触笔待验 |
| DESIGN-1 图标接入 | 待核对 | 对照 A2 清单逐组接入，保留语义、命中和可访问性 | [样式矩阵](style.md)截图及真实尺寸通过 |

各 P 阶段的样件、依赖与回退详见[生产架构第 8 节](../10-production-architecture.md)。工程批次与产品任务分别验收。

## ARCH-P0.2 回归复查工作单

1. 先读 [C API](../../core/api/c_api.cpp) 的保存和导出、[既有待重建夹具](../../tests/features_io.cpp)、[Beta API 测试](../../tests/beta_c_api.cpp)。构建[完整主机](../../DEVELOPMENT.md)。确认公开入口是否可产生待重建状态，不绕过校验伪造产品结论。
2. 创建已引用的草图及实体，记录已提交版本、体积、历史与文件字节。只改源草图，确认 needsRebuild 与旧形状同时存在。分别尝试保存和两种导出，目标含新路径、已有文件，另设正常重建成功的对照组。
3. 预期未重建时不发布旧几何，旧文件原样保留，无额外历史。成功重建后回读新尺寸。若入口不可达，记录阻止条件与回归断言。主机证据不能代替 iPad 路径检查。
4. 交付[复现报告](../templates/evidence.md)，分别列出已复现、未复现、入口不可达和缺证据。任何修复另行立项。


## Beta 发布待办

- 2026-12-27 检查基线中，`python3 scripts/check-licenses.py` 扫描 202 份文件，200 份缺少逐文件 MPL 声明。维护者决定本轮暂缓批量修改。发布前由维护者核对第一方文件范围，保留第三方原文，单独处理并复跑许可检查和受影响构建。当前许可检查未通过。
