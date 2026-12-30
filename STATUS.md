# Rad3D 当前状态

> **对外版本：Beta 0.0.1，即将上线。** 下载入口尚未开放；本项目仅面向 **iPad 与 Android 平板**，不提供桌面产品版本、安装包或下载入口。

## 对外状态

| 项目 | 当前状态 |
| --- | --- |
| 版本 | Beta 0.0.1，即将上线 |
| 目标平台 | iPad、Android 平板 |
| iPad | 功能最完整；真机自动检查已通过通用建模、本地保存恢复与 STEP / STL 导出路径；真人 Apple Pencil 手感、系统文件选择器与完整人工验收仍待完成 |
| Android | 共享内核与 C ABI 已在模拟器完成直线草图、工程读写与互读探测；完整交互画布、多选/圆弧/三维编辑 UI、实体触笔与真机验收仍待完成 |
| 官网 | 中文与英语各 4 个页面（首页、产品能力、开发进度、开源与社区），含语言切换、版权致谢与双语 sitemap |
| 社区版 | 核心建模、本地保存与高精度 STEP / STL 导出永久免费；未来付费项目尚未开售 |

对外说明以 [官网开发进度](website/roadmap.html)、[官网产品能力](website/features.html)、[CHANGELOG](CHANGELOG.md) 和 [版权与第三方声明](THIRD_PARTY_NOTICES.md) 为准。

**2026-12-25 发布前复验**：当时的候选主机测试 40/40、共享交互 7/7、iPad 模拟器完整自检及独立 STEP/STL 回读、无签名设备 Release 包检查通过；仍缺签名归档/TestFlight、当前候选真机复测、30 分钟长稳与真人 Apple Pencil/用户测试，尚不能宣布公开发布。详见 [复验记录](docs/reports/ipad-beta-recheck-2026-12-25.md)、[审查清单](docs/reports/ipad-independent-beta-review.md) 与 [已知问题](docs/engineering/beta-known-issues.md)。

## 工作区与下一步

工程重构已按 E0 完成各批实施：E1–E6 已验收，项目负责人已确认 E0 范围、接受 E7 工程交付，已合入 `main`（`6150029`），详见 [ARCH-E7 收口交接报告](docs/reports/arch-e7-closeout.md)、[执行计划](docs/engineering/plan.md) 与 [工程目录/冻结清单](docs/engineering/e0.md)。Beta 候选尚未锁定，尚未开放下载或发布。

在 `develop` 上完成 [ARCH-P0 开发基线重建与 P1/P2 首批复验](docs/reports/arch-p0.1-baseline.md)。项目库拒绝待重建和失败工程的正式交付。修复单矩形拉伸端面推拉后改宽失效，新增旧区域换位保护，补全部分实体依赖关系。[P1.1、P1.2 与 P2.1–P2.8 已按工程范围验收](docs/reports/arch-p2-references.md)。当前开发版仅支持 schema 23 和引用版本 1。候选 `ee0db96` 的[远程 CI](https://github.com/RadStudioTeam/Rad3D/actions/runs/52271359522/attempts/2) 六项通过。P2 长历史混合编辑吞吐下降，详见当期报告。

[P3 共享建模事务](docs/reports/arch-p3-transactions.md) 已在 develop 验收，候选 `db5263d` 的[远程 CI](https://github.com/RadStudioTeam/Rad3D/actions/runs/52361198399) 六项通过。固定序列耗时改善，M4 长稳中最长操作组仍达 15.298 秒。

[P4 iPad 应用层](docs/reports/arch-p4-ipad.md) 已在 develop 验收，候选 `7197889` 的[远程 CI](https://github.com/RadStudioTeam/Rad3D/actions/runs/52486197580) 六项通过。M4 连续混合测试 1806 秒，最长操作组 15.271 秒。

[P5 交互与跨端](docs/reports/arch-p5-interaction.md)已在 develop 验收，候选 `6118f27` 的[远程 CI](https://github.com/RadStudioTeam/Rad3D/actions/runs/52578675585) 六项通过。M4 长稳 1806.19 秒，最长操作组 15.282 秒。真人触笔、真实系统强杀和 Android 完整编辑界面未验。首批 Beta 计划面向 iPad，Android 保持技术预览。见[八阶段交付计划](docs/engineering/plan.md#beta-交付计划)。Beta 尚未锁定或发布。后续破坏性更新无需兼容旧工程，详见[格式决策](docs/decisions/0001-modeling.md)。

[BETA-1 发布基线](docs/reports/beta-1-baseline.md)已验证 250 份许可声明和两个无签名设备 Release 构建号。正式候选尚未冻结。

[后续 T4/P2 报告](docs/reports/ipad-t4-p2.md)记录了双语、外观、文件路由、错误提示与许可页的模拟器和 M4 真机自动检查。报告覆盖未提交工作区，不能转签为最终发布包。仍需锁定最终候选及最终候选远程 CI、签名归档和 TestFlight、发布候选真机长稳和大模型性能、最终包许可及源码交付核对、Pencil 与系统文件提供者人工验收、VoiceOver、离线及独立用户测试；Android 完整交互 UI/实体触笔/真机、Windows 实机与旧 Air 模拟器性能仍未验或未解除。

[生产建模架构](docs/10-production-architecture.md)方向已批准。更多客户端工具接入共享事务、完整持久引用和 Agent 建模仍属路线图。见[执行计划与证据](docs/engineering/plan.md)及[文档中心](docs/README.md)。

## 证据口径

- “真机自动检查通过”指用合成或自动输入跑通真实产品状态路径，不等同于真人持笔、真实系统文件选择器或完整产品验收。
- “模拟器探针通过”不等于 Android 真机 UI 或完整建模体验通过。
- 当前版本尚未开放下载；“即将上线”不表示已经发布。

仓库中历史内部桌面工程与验证日志只作为工程归档保留，不属于对外产品版本、下载包或支持范围。
