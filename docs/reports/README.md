# 验证报告索引

[文档中心](../README.md) · [当前执行计划](../engineering/plan.md) · [证据模板](../templates/evidence.md) · [图标清单](rad3d-icon-inventory.csv)

按主题查找历史证据。先看修订和平台，再看结论。当前候选不得沿用其他构建的签收。

## 工程盘点

- [ARCH-E0 工作区盘点与验收方案](../engineering/e0.md) · [逐项清单](../engineering/e0-files.md)。待审查，未形成 E1–E7 实施证据。

## 主机及跨端

- [Android 首个编辑范围：任意名称的无约束直线草图](android-read-scope.md)
- [工程文档重整 · 主机基线](engineering-baseline.md)
- [ARCH-P0.1 基线入口与当前工作区指纹](arch-p0.1-baseline.md)
- [Rad3D M0/M1：交互回放与共享拖动](m0-m1-interaction.md)
- [Rad3D：Android M2 最小交互验证](m2-android.md)
- [Rad3D M3：共享交互工具迁移完成报告](m3-shared-interaction.md)
- [Rad3D M4 收尾：共享三维选择/面推拉与双端互读](m4-shared-picking-interop.md)
- [ARCH-P0.2 / T4 待重建导出复现与修复记录](arch-p0.2-pending-rebuild-export.md)

## 发布、审查与人工验收

- [Rad3D iPad Beta 0.0.1 已知问题与未签收项](../engineering/beta-known-issues.md)
- [iPad 独立 Beta 发布前复验记录（2026-12-25）](ipad-beta-recheck-2026-12-25.md)
- [Rad3D iPad 独立 Beta 发布前审查报告与执行清单](ipad-independent-beta-review.md)
- [Rad3D iPad 真机验收（M4）](ipad-m4-device-acceptance.md)
- [iPad 人工验收清单（最短可执行版）](../guides/ipad-manual-acceptance.md)
- [人工验收反馈第 1 轮与修复记录](ipad-manual-feedback-round1.md)
- [Q05 首轮静态审计：离线/无上传、无笔、左手、主题与读屏](ipad-q05-audit.md)

## 工程、文件及交换

- [T2 单孔 STEP 反例](arch-p0.3-hole.md)
- [ARCH-P0.3 补充：拓扑与尺寸夹具复现](arch-p0.3-topology-readback.md)
- [ARCH-P2.1 只读依赖图首版](arch-p2.1-dependency-graph.md)
- [ARCH-P1.1 移动端失败特征修复流程](arch-p1.1-broken-repair.md)
- [Android 多草图切换与只读提示（AND-1 增量）](android-sketch-switch.md)

- [C 跨进程恢复：新应用进程读取 `.recovery` 并导出通用建模状态](ipad-crash-resume.md)
- [iPad 文件交付首轮：系统「文件」工程副本与失败注入](ipad-file-delivery.md)
- [独立切片器回读：Bambu Studio 读取并切片通用 A 的 STL 导出](ipad-independent-readback.md)
- [独立 STEP 回读：Gmsh 读取通用 A 与 B 的 B-rep 导出](ipad-independent-step.md)
- [iPad 本地工程管理首轮（R01 复制/重命名/回收站）](ipad-project-management.md)
- [启动/打开性能预探针：应用初始化、打开通用工程与小模型时间（非 Q05/Q06）](ipad-startup-open.md)
- [通用建模 B：英寸 STEP 导入、副本切槽、隐藏原件与仅导出新体](ipad-step-import-b.md)
- [C 撤销深度：30 次有效修改、30 次撤销、30 次重做](ipad-undo-depth.md)

## 性能与资源

- [Q01 首轮大模型：约 10 万三角面 / 60 秒真实 MTKView 绘制](ipad-frame-rate-large.md)
- [首轮 Q01 帧时间探针：真实 MTKView 绘制调用（小模型）](ipad-frame-rate.md)
- [Q02 首轮内部延迟探针：笔迹跟踪、识别与草图提交的 CPU 路径](ipad-input-latency.md)
- [30 分钟长稳相关首轮探针：12 个独立实体的驻留内存与视口绘制](ipad-memory-12.md)
- [内存归因补记：Allocations 10 秒空闲采样（inconclusive）](ipad-memory-instruments.md)
- [Q04 首轮：30 分钟连续编辑长稳（真机）](ipad-soak-30min.md)
- [长稳内存归因诊断：history 步数/字节、resident 与 phys_footprint](ipad-soak-diagnostic.md)
- [视口复用优化：避免每次提交重建 MTKView，并做 5 分钟内存对照](ipad-viewport-reuse.md)

## 交互、建模与界面

- [编辑工具阶段验收记录](editing-milestones.md)

- [通用建模 A 样件端到端自动验收（无向导/无预制板坯）](ipad-general-modeling-a.md)
- [通用建模 C：过大圆角拒绝、自动保存与恢复副本自动验收](ipad-general-modeling-c.md)
- [iPad 交互回归修复：整实体选中导航、拉伸预览与工具栏标签（2026-12-25）](ipad-interaction-regressions-2026-12-25.md)
- [iPad 成型和工程恢复回归](ipad-modeling-regression.md)
- [iPad 草图进入、手指选平面与视图回正（2026-12-24）](ipad-sketch-entry-view.md)
- [iPad 工作区与独立草图对象阶段报告](ipad-sketch-workspace.md)
- [iPad Beta · T0 至 T2 开发与验收](ipad-t012.md)
- [iPad Beta · T3 明暗外观开发与验收](ipad-t3.md)
- [iPad Beta · T4 全量国际化与 P2 修复记录](ipad-t4-p2.md)
- [iPad 语义工具图标 P0（2026-12-24）](ipad-tool-icons.md)
- [Shapr3D 交互逻辑调查与 Rad3D 对照](shapr3d-interaction-research.md)

## 历史桌面

- [S9 · Windows 工程与国际化回归基线](s9-windows.md)
