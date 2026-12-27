# ADR 0002 · 只读依赖与影响范围 C ABI 查询

- **状态**：已采用，待独立复核。**日期**：2026-12-27。**范围**：主机 `Document::dependencyGraph()` / `affectedFeatures()`，C ABI `rad3d_dependencies_json` / `rad3d_affected_features_json`，iPad/Android 桥接与 iPad 对象面板摘要。**关联任务**：ARCH-P2.1、ARCH-P1.2、ARCH-P0.2。

## 背景与约束

生产架构 4.2 要求从当前有序特征生成只读依赖图，保留稳定顺序及诊断；人工重选引用后需要预演受影响的下游特征。此前 `rad3d_items` 只返回扁平的 id/operation/amount 行，没有来源草图/目标实体/产出实体关系、broken 错误文本或 revision 绑定。各端若自行拼装这些信息，规则会漂移，且无法取得只在核心中计算的引用歧义状态。

[ADR 0001](0001-modeling.md) 说明方向批准不自动授权公开 ABI 变更；因此本记录补齐这次具体、只读、可回退的 ABI 增加，不授权工程格式升级、写入事务或 Agent 执行。

## 备选方案

1. 由 iPad/Android 从 `rad3d_items` 和 `rad3d_sketches_json` 自行推导。优点是零 ABI 变更；缺点是要重复解析特征引用规则，拿不到 broken 状态和统一的下游顺序感知闭包，扩展时容易出现平台差异。
2. 将依赖图的一部分或版本化引用写入工程文件。优点是可离线查询；缺点是需要 schema 升级与旧文件迁移，而本阶段只需要从当前会话读取；在引用身份持久化之前写文件会过早冻结模型。
3. 增加只从当前 `rad3d_session` 读取的两个 C ABI 查询，复用 C++ 的图与闭包实现。代价是需要维护 JSON 序列化和线程局部返回约定；不增加写入入口，也不改变文件字节。

## 决策

采用方案 3。

- `rad3d_dependencies_json(session)` 返回 `revision`、历史状态标志、节点（kind/id/featureOrder/producedByFeature/broken/error）和去重边（from/fromId/to/toId/relation）。节点顺序固定为草图、实体、按回放顺序的特征。
- `rad3d_affected_features_json(session, kind, id)` 返回回放顺序的特征 id JSON 数组。特征是下游的条件是：其使用草图或目标实体受影响，或查询从该特征开始；受影响特征只在之后的回放步骤继续传播。仅产出该实体但不在其后被消费的特征不被反推。
- 两个入口都只读当前会话；返回线程局部指针，下一次调用前有效；空会话/非法 kind 返回 null 并写入 `rad3d_last_error()`，成功清除旧错误。JSON 之外的调用保持不透明结构体 ABI。
- 不修改持久化 schema、旧文件解释、重做/撤销、当前几何或交付守卫；不新增写入入口，不修改 `rad3d_save_project` / `rad3d_export` 的许可边界，也不自动外发任何工程内容。
- 平台只通过已存在的桥接读取；iPad 仅在对象面板显示计数/状态摘要，不把结果用于自动修复或写入。

## 兼容、授权与回退

只新增导出声明与实现；原有 C ABI 符号、参数和返回约定不变。`c_api.h` 经 C11 `-std=c11 -Wall -Wextra -fsyntax-only` 自包含检查。JSON 字段只增不改需要新的 ADR；本次没有新增持久字段或版本号。

回退可移除两个 C ABI 声明/实现、iPad/Android 桥接和 iPad 摘要面板，连同 `tests/core/dependencies.cpp` 的 C ABI 断言回退；不涉及文件迁移，已有 `.rad3d` 文件不变。删除对象面板摘要不会恢复任何旧行为。

## 验收与复审

- [dependencies.cpp](../../tests/core/dependencies.cpp) `geometry.dependencies` 25 个断言；主机 42/42、交互 7/7；C11 头通过。
- iPad `--verify-pending-rebuild` 断言 3 节点/2 边、受影响特征 `[1]`；Android `PASS m2 dependencyGraph=1`、`PASS m2 affectedFeatures=1`；iPad 对象面板截图显示摘要。
- 触发复审：新增写入型依赖接口、持久化依赖图/版本化引用、修改 JSON 字段含义、把结果交给 Agent 或网络发送、出现大图性能问题或 public ABI 审核要求。
- 相关证据：[ARCH-P2.1 报告](../reports/arch-p2.1-dependency-graph.md)、[ARCH-P0.3 补充报告](../reports/arch-p0.3-topology-readback.md)。
