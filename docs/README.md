# Rad3D 文档中心

[快速开始](../DEVELOPMENT.md) · [English](engineering/quickstart.en.md) · [开发规则](../AGENTS.md) · [当前版本](../STATUS.md) · [下一项任务](engineering/plan.md)

[完整文档目录](catalog.md) · [决策模板](templates/decision.md)

工程重构 E1–E6 已验收，项目负责人已确认 E0 范围、接受 E7 工程交付，已合入 `main`（`6150029`）：见 [ARCH-E7 收口交接报告](reports/arch-e7-closeout.md)、[执行计划](engineering/plan.md)、[E0 工程结构](engineering/e0.md) 与[文件迁移清单](engineering/e0-files.md)。Beta 未锁定、未发布，发布候选长稳、MPL 与人工验收等阻塞保留。

[P3 共享建模事务](decisions/0004-modeling-transactions.md) 已通过[内核与适配验收](reports/arch-p3-transactions.md)。[P4 应用层](reports/arch-p4-ipad.md)与 [P5 交互及跨端](reports/arch-p5-interaction.md)工程验收已完成，iPad 首发按 [BETA-1 至 BETA-8](engineering/plan.md#beta-交付计划)推进，详见[阶段审查](engineering/review.md#beta-阶段审查)与[已知问题](engineering/beta-known-issues.md)。实施基线见 [P2.8 集成验收与风险](reports/arch-p2-references.md)。历史对照见 [ARCH-P0 基线](reports/arch-p0.1-baseline.md)。参阅 [P2 持久引用、拓扑演化与重建设计](decisions/0003-persistent-references.md)，各子项前置与进度见[执行顺序](engineering/plan.md#既有工作与后续队列)。

## 根据问题选择入口

| 要回答的问题 | 维护位置 |
|---|---|
| 面向谁，支持哪些平台和样件 | [产品定义](01-product.md)、[长期方向与免费范围](vision.md) |
| 当前发布了什么，哪些未签收 | [STATUS](../STATUS.md)、[变更记录](../CHANGELOG.md)、[执行计划](engineering/plan.md) |
| 为什么这么设计 | [总体架构](02-architecture.md)、[生产架构与迁移](10-production-architecture.md)、[决策记录 0001](decisions/0001-modeling.md)、[决策记录 0002](decisions/0002-readonly-dependency-queries.md) |
| 改哪里，如何避免依赖倒置 | [工程目录与调用路径](engineering/structure.md)、[代码及界面规范](engineering/style.md) |
| 交互、视觉与语言 | [输入和草图规则](06-interaction-rules.md)、[样式 token](sketch-style-tokens.md)、[双语术语](i18n-glossary.md)、[品牌](brand/README.md) |
| 如何接任务、评审、复测 | [工作单](templates/task.md)、[验收矩阵](engineering/review.md)、[证据模板](templates/evidence.md)、[贡献说明](../CONTRIBUTING.md) |
| 从哪里找既有实验 | [报告索引](reports/README.md)、[拖动回放输入](examples/sketch-drag-v1.json) |

## 按任务阅读

| 读者任务 | 从这里开始 | 完成时更新 |
|---|---|---|
| 第一次构建 | [开发指南](../DEVELOPMENT.md) · [English quickstart](engineering/quickstart.en.md) | 依赖和可执行命令 |
| 操作或复测 | [iPad 调试](guides/ipad.md) · [Android 构建](../apps/android/README.md) · [人工验收](guides/ipad-manual-acceptance.md) | [验收证据](reports/README.md) |
| 实现功能 | [工程地图](engineering/structure.md) · [样式与图标](engineering/style.md) · [语言、外观与文件](engineering/ipad-language-theme-files.md) | 对应规范、测试和[任务状态](engineering/plan.md) |
| 审查架构 | [当前设计](02-architecture.md) · [目标架构](10-production-architecture.md) · [决策模板](templates/decision.md) | 决策记录及迁移边界 |
| 判断能否发布 | [审查门槛](engineering/review.md) · [已知问题](engineering/beta-known-issues.md) · [当前状态](../STATUS.md) | 对应候选证据、发布结论 |

## 文档维护

[AGENTS 文档组织规则](../AGENTS.md#文档组织与清理规则)规定归属、命名、更新与清理流程。[完整目录](catalog.md)列出所有在库 Markdown。历史编辑专题见[阶段记录](reports/editing-milestones.md)，其中的 T 编号只在该专题有效。

旧的五年排期和首轮移动交付计划已退役，统一按[执行计划](engineering/plan.md)安排。设计待办归入[图标接入](engineering/style.md#图标接入)，商业方向见[长期愿景](vision.md)。旧版材料可通过 Git 历史追溯。
