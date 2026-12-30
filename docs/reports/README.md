# 验证报告索引

[文档中心](../README.md) · [当前执行计划](../engineering/plan.md) · [证据模板](../templates/evidence.md) · [图标清单](rad3d-icon-inventory.csv)

按主题查找历史证据。先看修订和平台，再看结论。当前候选不得沿用其他构建的签收。

## iPad 发布准备

- [BETA-4 性能与长稳验证](beta-4-performance.md) · 重建、编辑延迟与资源预算
- [BETA-3 建模与下游交付验证](beta-3-delivery.md) · 参数化重建、交换与切片回读
- [BETA-2 工程写入与恢复验证](beta-2-storage.md) · 中断、同名竞争、恢复与编辑隔离
- [BETA-1 发布基线与包验证](beta-1-baseline.md) · 许可、功能边界、构建来源与发布负例

## 工程盘点

- [ARCH-E0 工作区盘点与验收方案](../engineering/e0.md) · [逐项清单](../engineering/e0-files.md)。E0 审查待完成；E1–E6 验收与 E7 工程实施及 QA 完成（待维护者各角色签收）见下及[执行计划](../engineering/plan.md)。

- ARCH-E1 迁移前基线。分支 `codex/arch-e1-build` 从本地合并提交 `c2840dc` 建立。以 `git archive c2840dc` 解出的干净源树与当时工作区分别执行[主机配置](../../DEVELOPMENT.md)和 `ctest -N`，分别注册 40 和 42 项。仅工作区有 `geometry.dependencies` 和 `geometry.topology_readback`，拆分时分别对照，不能将差异归因于迁移。干净源树按开发指南配置 `RAD3D_INTERACTION_ONLY=ON`，Release 编译并以 `ctest --no-tests=error --output-on-failure` 运行，7/7 通过。完整主机套件仅核对注册，未执行，移动平台未复测。

- ARCH-E1 构建拆分（**验收通过**，Windows 实机未测）：实际入口为根 [CMakeLists.txt](../../CMakeLists.txt) 与 [Dependencies.cmake](../../cmake/Dependencies.cmake)、[Core.cmake](../../cmake/Core.cmake)、[Platforms.cmake](../../cmake/Platforms.cmake)、[Tests.cmake](../../cmake/Tests.cmake)；`enable_language(RC)` 留在根作用域 `WIN32 AND NOT CMAKE_CROSSCOMPILING` 条件内。[workspace-fingerprint.py](../../scripts/workspace-fingerprint.py) 范围新增 `cmake/`、算法不变，指纹 224 项 `7410cf…ba6e` → 228 项 `0165daec…32db`。实施人实际在 `build/dsh-e1-interaction`、`build/dsh-e1-host` 执行配置、构建与 `ctest`，交互 7/7、主机 42/42、增量构建成功（完整命令见[交接记录](../engineering/plan.md#arch-e1-交接记录)）。验收人提供：独立在 `build/e1-baseline.WESeDabI` 复核交互 7/7、主机 42/42、增量构建成功；iPad 预览、模拟器、iphoneos 与 Android CMake 配置通过；前后三种 iPad 目标类型、源列表及构建设置对比一致，Android 与主机编译链接参数一致。实施时未验证 Windows 实机与移动端完整编译运行；回退仅限上述构建配置与指纹脚本六文件，保留既有未提交增补。后续 E2–E7 见[执行计划](../engineering/plan.md)。

- ARCH-E6 工程边界检查（**验收通过**，独立验收人 Codex）。失败记录保留：`207f4d4` 的 [CI 52113721706](https://github.com/RadStudioTeam/Rad3D/actions/runs/52113721706) 主机 42 项通过后因 Gmsh 库缺失失败，模拟器两轮延迟失败。返工 `f97f9bdf277ccf3edf93c9c4463d2ceb26290d04` 的 [CI 52122359444](https://github.com/RadStudioTeam/Rad3D/actions/runs/52122359444) 在运行器短缺后同 SHA 第 3 轮总结果 success、六项全过（2026-12-27）：主机 42、STEP 孔位 6/8 与镜像拒绝、iPad mini (A17 Pro) / iOS 26.5 模拟器完整回归（100 样本 P95：input/drag/cut 27.450/42.136/50.570 ms）及双 STEP/STL 独立读回通过。旧 Air 模拟器超限与 Gmsh 失败链接保留，不宣称 Air 性能已解决。独立验收人本地从索引导出干净副本通过，11 项违规注入被拒绝，CMake File API 核对交互 7 源无外部依赖，网站 `npm ci`/`npm run build` 一致；返工后按工作流隔离 venv 安装 Gmsh 4.15.2 且 `initialize`/`finalize` 成功，STEP 孔位 6/8 及镜像反例通过，本地专用 iPad mini (A17 Pro) / iOS 27.3 模拟器完整回归通过（100 样本 P95：input/drag/cut 27.597/38.771/41.084 ms），Bambu Studio 与 Gmsh 双样件独立回读通过。上述模拟器结果区别于此前 M4 真机自动验收，不含人工持笔。指纹保留：E6 前 `12079942…`（227）→ E6 后 `2fb151bd…`（228）→ CI 返工后 `2b320790…`（228）。详见[交接记录](../engineering/plan.md#arch-e6-交接记录)。

- [ARCH-E7 工程收口交接报告](arch-e7-closeout.md)（**工程实施及 QA 已完成**；2026-12-28 Codex 独立验收通过；待维护者各角色签收，非正式签收；Beta 未锁定、未发布）。记录 E7 输入指纹、同批实现 `207f4d4` 与返修 `f97f9bd`、E0 盘点（原 434→排除锁 1→保留 323 / 迁移 110；另增 4 个 CMake 模块与检查器共 438 文件，本报告另计；验收实测 439 文件含本报告、90 份 Markdown）、目标树与迁移差异、契约兼容、依赖例外、平台日志、责任人与回退边界。独立复核（2026-12-28，Codex 从 `f97f9bd` 的 `git archive` 干净副本）按 DEVELOPMENT.md 编译 `docs-quickstart` 交互 7/7、单跑 `interaction.selection` 1/1，复用已构建 OCCT 8.0.2 编译 `docs-host` 42/42，`tests/release/ipad_release_checks.py` 5/5，`scripts/test-step-hole.sh build/docs-host` 厚 6、8 与镜像拒绝通过；该本地日期与 2026-12-27 CI 分别记录。E7 QA 实测与检查（含 110 项迁移无双份、大小写/Unicode 冲突 0、23 个公开头与 E1 一致、目录与链接/引用检查、隔离网站构建与许可副本、结构检查及 11 组违规拒绝）详见报告；代码与 CI 基线仍为 `f97f9bd`，E7 最终文档提交号待验收人提交后给出。mixedSoak 推拉特征 #5 面引用失效、MPL 逐文件声明、签名归档/TestFlight、真实 Apple Pencil 与人工验收、系统文件选择器、真机长稳与性能、Q05 飞行模式/VoiceOver、离线与独立用户测试等阻塞保留；Android 完整 UI/实体触笔/真机、Windows 实机与旧 Air 模拟器性能未验或未解除。

## 主机及跨端

- [Android 首个编辑范围：任意名称的无约束直线草图](android-read-scope.md)
- [工程文档重整 · 主机基线](engineering-baseline.md)
- [ARCH-P0.1 工程收口后基线、T2–T8、P1/P2 复验与历史指纹](arch-p0.1-baseline.md)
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
- [ARCH-P2.1 模型身份、依赖图与工程副本验收](arch-p2.1-dependency-graph.md)
- [ARCH-P2 持久引用、工程格式、重建与集成验收](arch-p2-references.md)
- [ARCH-P3 共享建模事务验收](arch-p3-transactions.md) · `db5263d`，含 TX01–TX12、双端长稳与 CI
- [ARCH-P4 iPad 应用层验收](arch-p4-ipad.md) · `7197889`，逐阶段复核、双端长稳、跨端互读与 CI
- [ARCH-P5 交互与跨端验收](arch-p5-interaction.md) · `6118f27`，含五阶段复核、双端长稳、跨端回存与 CI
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
- [iPad 模拟器输入延迟返工验收](../engineering/plan.md#ipad-模拟器输入延迟返工验收)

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
