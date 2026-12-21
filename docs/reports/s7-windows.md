# S7 R18 特征历史、稳定引用、参数重建与 v6 工程 · Windows 验证报告

日期：2026-12-21 · 版本：Rad3D 0.0.8 · 平台：Windows x64 Release

[开发计划](../04-development-plan.md) · [S6 验证报告](s6-windows.md) · [产品需求 R18](../01-product.md)

## 环境与复现

- MSVC 14.44（VS 2022 Build Tools 17.14）、CMake 3.31.6-msvc6、OpenCASCADE 8.0.2（`.deps/occt`）。
- 构建：`cmake --preset windows-x64`、`cmake --build --preset windows-release`，三个目标成功。
- 全量：`ctest --preset windows-release` → **22/22 通过，44.75 秒**（[日志](../../build/windows-x64/ctest-0.0.8.txt)）。
- 主程序：`build/windows-x64/app/0.0.8/Release/Rad3D.exe`，经 [Rad3D.cmd](../../Rad3D.cmd) 启动。
- 核心复现（在 `build/windows-x64`，PATH 前加入 `.deps/occt/Library/bin`）：

```powershell
.\Release\rad3d_verify.exe features
.\Release\rad3d_verify.exe features_io
.\Release\rad3d_verify.exe features_projects
```

## 自动化结果

| 场景 | 结果 | 覆盖 |
|---|---|---|
| `geometry.features` | **242 条 PASS**（末尾汇总 241 checks） | SketchForm/ToolApply 记录、base 快照、拉伸/切除/圆角/稳定边指纹、参数编辑重建、断引用失败与重选恢复、草图编辑待重建、直接建模分离、undo/redo、多特征顺序、序列化往返后重建 |
| `geometry.features_io` | **363 项 PASS** | v6 featureHistory/base/特征/ToolParams/EdgeReference 精确往返；v5 夹具读取、v6 迁移；损坏/字段错误/未来版本拒绝且原文件不变 |
| `geometry.features_projects` | **5 项 PASS** | 项目库复制保留特征历史、新身份/revision 0、副本独立参数重建、原件与源历史字节不变 |
| `viewer.windows` | **202 项 PASS** | 既有 189 项全部回归 + 13 项 R18 原生窗口断言：草图 Apply 记录特征、工具 Apply 圆角引用、特征页列表/参数/应用重建、圆角半径重建、断引用失败保留模型、视口重选与恢复、返回工作区 |
| 其余 18 项 | 全部通过 | plate/step/invalid/modeling/files/tools/sketch/sketch_objects/constraints/constraints_r17/constraints_io/regions/s3/s4/s5/projects/recovery/preview 回归 |

`geometry.features` 与 `features_io` 在多次完整 CTest 中稳定通过。临时目录/文件均由测试清理。

## 实现摘要

### 1. 特征历史模型与稳定引用

- 新增 [features.hpp](../../core/include/rad3d/features.hpp)：`FeatureKind { SketchForm, ToolApply }`、`FeatureOp { NewBody, Merge, CutDepth, ThroughCut }`、`EdgeReference { originalIndex, midpoint, length, start, end, straight }`、`Feature`（草图/操作/形式/拉伸距离或旋转角度/方向/区域、`ToolParams`、`edgeRefs`、target/result body id、broken/error）与 `SketchFeatureRequest`。
- `Document::FeatureHistory` 在首个特征记录前保存 **base 快照**：`baseBodies`、`baseSketches`、`baseNextId`、`baseNextSketchId`（旧版/导入实体可作为基础体参与后续特征）。`Snapshot` 现在同时保存 FeatureHistory，undo/redo 可完整回退/恢复特征列表与重建状态。
- `Solid::edgeFingerprint(i)` 提供与 `ToolParams::elements` 相同 TopExp 边序的几何指纹：中点、长度、起终点、是否直线。`Document::captureEdgeReferences(bodyId,elements)` 捕获稳定边引用。
- **稳定匹配规则**（重建时对 Fillet/Chamfer 重映射边索引）：
  - 直线边：候选与参考均 `straight`；方向平行（归一化点积绝对值 ≥ 1−1e−4），且参考端点/中点至候选无限支撑线的垂直距离 ≤ **0.05 mm**；在满足的边中选距离最小者。支撑线不变而上游拉伸高度变化导致端点/中点/长度变化的竖直棱仍能匹配。
  - 圆弧/非直线边：候选中点距参考 ≤ **0.05 mm** 且长度差 ≤ **0.05 mm**，取最近者。
  - 缺失或歧义失败会保留 `broken/error`，不会用错误索引静默套用；`originalIndex` 仅用于诊断/回退。

### 2. 记录、重建与失败语义

- `Document::applySketchFeature(request)`：高层执行并记录 SketchForm 特征。`NewBody` 按 form（Extrude/RevolveU/V）建新体；`Merge` 以拉伸工具融合目标；`CutDepth` 以拉伸工具切除目标；`ThroughCut` 依据 `reverse` 选择 ±法向贯穿方向；沿用原成型/切除验证。成功才提交，返回 result body id；失败抛异常且不改文档、不记录。重放时按当前草图内容重建，新建草图/已有草图 id 与 result body id 校验一致。
- `Document::applyToolFeature(target,tool)`：执行并记录 ToolApply 特征；覆盖全部 9 种工具（移动、旋转、复制、镜像、线性/圆周阵列、圆角、倒角、抽壳），保留复制/阵列/镜像 keep 的 append 语义与返回 id。Fillet/Chamfer 记录稳定边引用；Shell 的 elements 为面索引，不捕获稳定面引用（按原索引重放）；其他工具按参数重放。
- `Document::updateFeature(id,updated,error)`：替换同 id 特征参数/引用并从 base 按序重放全部特征。成功：保留元数据（当前同名同 id 体的名称/可见性），提交一个 undo 步骤，revision +1，清除 broken/needsRebuild。失败：**当前模型和 revision 不变**，但把待重建 recipe 写回历史并把失败特征标为 `broken=true`、`error` 带特征 id/原因，返回 false；用于 UI 展示与重选后重试。
- `Document::rebuildFeatureHistory(error)`：以当前历史 recipe 重建；用于重试或修改特征草图后重建，失败语义相同。
- 直接几何操作（add/append/remove/combine/cutProfile/apply/formSketch/mergeSketch、非引用草图变更/删除草图）在特征历史活跃时标记 `detached=true` 并给出原因，之后参数重建被明确拒绝（不静默用错历史）；rename/toggle/setVisibilities 不分离历史，重建时保留。
- `putSketch` 修改被 SketchForm 引用的草图时允许更新并置 `needsRebuild=true`（不分离）；`rebuildFeatureHistory` 用最新草图内容重放并清除标记。`Document::setFeatureHistory` 供持久化恢复历史，不递增 revision、不建 undo。
- 项目库 `Library::create/copy` 的 freshCopy 现保留特征历史并赋予新文档身份/revision 0；副本独立重建不影响源工程。

### 3. 特征页（`E` / 文件 → 特征历史…）

- 新左栏模式：特征列表显示 `#id 名称 · 类型/目标/结果`、`[失败/待重选]`、`[待重建]`；详情显示基础体/基础草图数量、当前特征的操作/草图/数值/目标/结果/稳定引用/失败原因；（若历史分离）明确显示分离原因并禁用编辑/重建。
- SketchForm 的可编辑数值为拉伸距离（mm）或旋转角度（°）；ToolApply 的 Fillet/Chamfer/Shell 可编辑半径/倒角距离/壁厚（mm）。填右侧参数框后点“应用参数并重建”；空/非数/零/角度越界等即时反馈。
- “重试重建”重新执行当前 recipe；“重选引用并重建”：先关闭特征页或直接进入后，在视口点击目标实体上的边（可多次添加/再次点击取消；从视口缓存目标 body 与边集合），点击按钮后用 `captureEdgeReferences` 捕获新引用并重建。支持 Fillet/Chamfer 的边引用重选，以及 Merge/Cut/ThroughCut 的目标体重选。
- 所有成功重建调用 `status(true)` 进入自动保存/脏状态；失败保留当前模型并显示错误；`E`/Esc 或返回按钮回工作区，刷新模型与选择。
- 原草图 Apply 路径改为记录 SketchForm 特征；工具 Commit 改为记录 ToolApply 特征；修改被引用草图内容后 Apply/重建走 `putSketch + rebuildFeatureHistory`，未引用草图行为保留旧直接建模路径。

### 4. 工程格式 v6

- `kSchema=6`；save 写 `schemaVersion:6`；open 接受 v1–v6。v1–v5 保持可读且原件不变；v5 夹具 `tests/fixtures/v5/{sample-a,constrained}.rad3d` 迁移回归；应用打开旧版（<6）走 legacy 只读提示并另存 v6。
- 当文档有特征历史/分离/待重建标记时，v6 manifest 增加 `featureHistory`：
  - `nextFeatureId`、`detached`、`detachReason`、`needsRebuild`；
  - `base`：`nextId`、`nextSketchId`、objects/sketches 元数据；base 几何用独立归档条目 `feature-base/bodies/<id>.brep|.stl` 与 `feature-base/sketches/<id>.json`；
  - `features[]`：完整 id/kind/name、SketchForm 字段（sketchId/form/operation/extent/reverse/regions）、ToolApply 字段（kind/vector/axis/value/count/elements/keep）、`edgeRefs[]`（originalIndex/midpoint/length/start/end/straight）、target/result、broken/error。
- 严格校验：新 kind/字段类型/有限数/范围/缺失字段/数组长度/ harmed base 条目、schema>6、v5 携带 featureHistory、条目数不符、未知字段/kind 等均拒绝且原文件字节不变；v6 读取后不自动执行重建（保留 broken/error 供 UI 处理）。
- 无特征历史的普通文档可省略 `featureHistory`；v6 当前约束（R17）与新特征兼容。

## 故障/边界矩阵

| 场景 | 实测 | 结论 |
|---|---|---|
| 草图成型特征记录 | 空白 base 上 SketchForm NewBody：隐藏草图、result/body id、base 快照、next ids、撤销一步；Merge/CutDepth/ThroughCut 与旋转变体重放 | 通过 |
| 工具特征记录 | 圆角/倒角捕获边指纹；复制/线性/圆周/镜像 keep/移动/旋转/抽壳按原参数重放并校验 result id | 通过 |
| 上游参数编辑 | 改拉伸 extent（6→12）→ 拉伸体体积按 40×30×12 变化，竖直棱上的圆角按支撑线指纹重放成功；改圆角半径→体积变化；特征/结果 id 稳定 | 通过 |
| 断引用（丢失） | 破坏 Fillet edgeRefs（错误中点/起终点）→ rebuild 返回 false，error 非空，模型/revision 不变，feature.broken=true，特征页显示失败原因 | 通过 |
| 断引用重选 | 特征页视口点击另一条直线边（缓存 target/edge），captureEdgeReferences + updateFeature → 圆角恢复、体积减小、引用索引更新、broken 清除；核心另覆盖圆弧边重新捕获与恢复 | 通过 |
| 草图修改后重建 | putSketch 修改被特征引用的草图 → needsRebuild=true 且不 detached，当前几何未替换；rebuildFeatureHistory 使用新草图层重建，needsRebuild 清除 | 通过 |
| 直接建模分离 | 历史活跃时 combine/add/remove/apply 等 → detached=true；updateFeature 返回 false 并解释；不崩溃，模型保留直接编辑结果 | 通过 |
| Undo/Redo | SketchForm/ToolApply 记录后 undo 恢复旧 bodies/sketches 且特征列表回退，redo 恢复；updateFeature 成功后 undo 恢复旧参数几何、redo 恢复新参数；失败重建不产生 undo 步 | 通过 |
| 多特征与 ID 稳定 | base box → 拉伸新体 → 切孔 → 圆角；重放后 body/sketch/feature id 一致，特征数/结果正确 | 通过 |
| 失败不污染 | 无效草图/目标/边、闭合边不足、参考丢失、重建失败等均不替换当前模型；保存失败的历史仍可打开显示 broken | 通过 |
| 工程复制 | 含特征工程经 Library.copy → 新 documentId/revision 0，保留特征/历史/base；副本 extent 重建独立，源工程字节与源历史不变 | 通过 |
| v6 往返 | 特征记录/基础快照/几何/圆角引用/duplicate 状态/错误文本/next ids/needsRebuild 全字段保持；重开后 extent 编辑重建继续成功 | 通过（363 项） |
| 拒绝矩阵 | 截断归档、坏 manifest、schema 7、v5 带 featureHistory、未知 kind/tool、缺 base/字段、错类型、越界 id、非有限数、条目数不符等均拒绝且原文件未改写 | 通过 |
| 回归 | S3 样件 A、S4/S5/S6、约束/区域/项目/恢复/预览全部通过；CTest 22/22；viewer 202 PASS | 通过 |

## 已知限制与后续

- 参数化历史覆盖**新的草图成型特征与工具应用**；直接布尔 `combine`、基元 `add/append`、阵列/复制若在历史活跃时直接调用会分离历史（UI 的草图/工具 Apply 均走特征入口）。基元体只能作为历史开始前的基础体，不能作为新的可编辑特征；特征删除/重排/抑制/分组尚未提供。
- 稳定引用仅 Fillet/Chamfer 的**边**（直线按支撑线，圆弧按中点/长度，容差 0.05 mm）；Shell 的面引用、切孔/拉伸的目标拓扑若 ID 改变不支持稳定重映射；圆弧几何变化不满足中点/长度容差时会按断引用处理。参考丢失/歧义会明确失败而非静默选错。
- 参数编辑仅覆盖拉伸距离/旋转角度与圆角半径/倒角距离/抽壳壁厚；工具页中的移动方向、旋转轴、阵列数量/间距等未在特征页开放编辑；特征页重选只支持圆角/倒角边与 merge/cut/through 目标体；草图编辑需通过现有草图界面保存（Finish 或 Apply），再在特征页点“重试重建”（或 Apply 自动 putSketch+重建），无独立草图直连面板。
- 直接元数据变更（重命名/显隐/隔离）不分离历史并在重建时保留；删除/替换特征不提供；同一位置多特征引用歧义或拓扑重排可能按规则失败。
- 特征历史/底快照随 undo 快照复制（共享几何负载，但 undo 栈持有 FeatureHistory 结构）；未做大历史/大模型内存与性能基线；`features_io` 测试大文档/损坏包较充分，但未做真实磁盘配额/多实例。
- v6 旧应用不兼容；v1–v5 只读迁移（应用 legacy 提示另存）已实现，窗口测试未逐一走旧版文件对话框路径；核心 fixtures/IO 覆盖。项目库 copy 保留历史，但 rename/recycle/restore 保持同一文件；copy 后的 detached/broken 状态一并复制。
- 下一轮 S8 计划实现 R19 放样/扫掠与 R20 颜色/材质/缩略图/3MF；R21 中英文/插件/发布候选与移动端 P1 仍待后续。
