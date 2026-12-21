# S6 R17 约束扩展、剩余自由度与 v5 工程 · Windows 验证报告

日期：2026-12-21 · 版本：Rad3D 0.0.7 · 平台：Windows x64 Release

[开发计划](../04-development-plan.md) · [S5 验证报告](s5-windows.md) · [产品需求 R17](../01-product.md)

## 环境与复现

- MSVC 14.44（VS 2022 Build Tools 17.14）、CMake 3.31.6-msvc6、OpenCASCADE 8.0.2（`.deps/occt`）。
- 构建：`cmake --preset windows-x64`、`cmake --build --preset windows-release`；三个目标全部成功。
- 全量：`ctest --preset windows-release` → **19/19 通过，41.71 秒**（[日志](../../build/windows-x64/ctest-0.0.7.txt)）。
- 主程序：`build/windows-x64/app/0.0.7/Release/Rad3D.exe`，经 [Rad3D.cmd](../../Rad3D.cmd) 启动。
- 核心复现（在 `build/windows-x64`，PATH 前加入 `.deps/occt/Library/bin`）：

```powershell
.\Release\rad3d_verify.exe constraints
.\Release\rad3d_verify.exe constraints_r17
.\Release\rad3d_verify.exe constraints_io
```

## 自动化结果

| 场景 | 结果 | 覆盖 |
|---|---|---|
| `geometry.constraints` | **293 项 PASS** | 既有 Coincident/Horizontal/Vertical/Length 行为逐项无回归 |
| `geometry.constraints_r17` | **730 项 PASS** | 7 种新约束的求解、投影、重复/冲突回滚、拖动/尺寸保持、清除引用、剩余自由度、无效引用、既有约束组合 |
| `geometry.constraints_io` | **100 项 PASS** | v5 11 种约束完整往返；v4 夹具读取与原字节不变；v4 新 kind 拒绝、v5 字段严格校验、未知/未来版本；v1/v2/v3 可读 |
| `viewer.windows` | **189 项 PASS** | 既有 174 项回归 + 15 项 R17 原生窗口断言：新约束按钮、双对象两步选择、数值输入、圆/线-圆/圆-圆操作、DOF 标题、列表与错误反馈 |
| `geometry.projects` | **229 项 PASS** | 项目库 v5 创建/复制/恢复；v4 夹具 `open` 返回 4、list 旧版显示、`copy` 生成 v5 且原件字节不变 |
| 其余 14 项 | 全部通过 | plate/step/invalid/modeling/files/tools/sketch/sketch_objects/regions/s3/s4/s5/recovery/preview 回归 |

## 实现摘要

### 1. 七种新约束（R17）

`ConstraintKind` 新增 **Parallel、Perpendicular、EqualLength、Concentric、Tangent、Angle、Radius**；`Constraint` 增加 `edgeB` 供第二条直线引用，`value` 对 Radius 为 mm、对 Angle 为度（0–180）。引用约定：

- Parallel / Perpendicular / EqualLength / Angle：`a.contour+edge` 与 `b.contour+edgeB` 两条非圆弧直线段；Angle 为两直线无向夹角。
- Radius：`a.contour` 必须为圆轮廓；目标半径 `value` mm。
- Concentric：`a.contour`、`b.contour` 两个圆轮廓，圆心重合。
- Tangent：`a.contour+edge` 直线与 `b.contour` 圆（线-圆，无限支撑线距离 = r，不要求切点在线段内）；或 `a.contour` 与 `b.contour` 均圆（外切，圆心距 = r1+r2）。

实现要点：

- **半径变量**：变量映射改为每轮廓 2×顶点数 + 每个圆 1 个半径未知量（单圆 3、矩形 8、矩形+圆 11）。`readGeometry`/`writeGeometry` 读写 `profile.radius`；求解写回非正/非有限半径视为失败并回滚。旧约束不引用半径变量，293 项回归保持。
- **方程与解析雅可比**：Parallel/Perpendicular/Angle 用有符号方向角并取最近满足分支（避免 90° 驻点退化）；EqualLength `|d1|−|d2|`；Radius `r−value`；Concentric 两个圆心差；Tangent 线-圆为有符号距离绝对值 − r，圆-圆为圆心距 − (r1+r2)。解析雅可比经数值差分核对。
- **add()**：严格校验对象类型与值域；对称边对/圆对重复返回 Duplicate；初始不满足时把几何投影到最近满足配置（Parallel 保持中点、EqualLength 均分长度差、Angle 关于中点对称旋转、Concentric 取中点、Tangent 按权重分配移动/半径等）。求解失败或残差超标返回 Conflict，只在副本上试算，失败不改几何/约束、不消耗 id，`involved` 给出相关约束 id（含连通分量扩展）。
- **编辑与清除**：`editPoint` 拖动顶点/圆心保持全部新约束；`editDimension` 对圆会把驱动该圆的 Radius 约束同步到新半径（多个不同值 Radius 返回 Conflict）；`eraseElement` 删除引用被编辑轮廓的新约束并按旧规则重映射剩余轮廓。
- **诊断**：`constraints::analyze()` 以中心差分构造约束 Jacobian 并做列均衡完全主元消元求秩：`remainingDof = variables − rank`；`violated` 列出残差超容差/无效的约束；`overConstrained = !violated.empty() || rank < equations`（一致但冗余也算）。空草图 0 DOF；空白矩形 8 DOF；矩形 + H/V + 两 Length 降到 2 DOF（全为平移不变约束，非空草图最小 2 DOF）；冗余矩形（上下边都 40）报告 rank 5/6、DOF 3、overConstrained=true。
- `Sketch::validate()` 同步支持新引用组合（直线/圆/两直线/两圆/线-圆），保留旧规则；`kindName` 提供 平行/垂直/等长/同心/相切/角度/半径。

### 2. 约束 UI 与自由度显示

- “图元与约束”面板重排为三行约束按钮：
  - 单对象：水平、竖直、固定长度（选中直线边）；半径（选中圆轮廓，右侧输入框填 mm 后点击）。
  - 两点：重合（原有）。
  - 双对象：平行、垂直、等长、角度（选第 1 条直线 → 点按钮 → 选第 2 条直线 → 再点按钮；角度先填右侧 0–180°）；相切（直线→圆，或圆→圆；先选第 1 个对象点按钮，再选第 2 个点按钮，圆在前/线在前均可自动规范化为线-圆）；同心（选第 1 个圆 → 点按钮 → 选另一个圆 → 再点按钮）。
- 右侧输入框同时用于角度（度）与半径（mm），下方提示说明；第 1 个对象的类型/轮廓/边显示在“图元与约束”反馈中；列表显示每条约束的轮廓、边、角度/半径或两对象关系。
- 约束标题动态显示 **剩余自由度** 与未满足约束 id；`constraintLabel` 对新 kind 给出中文标签；冲突/重复/无效反馈沿用 `involved` 列表和类型提示。面板现有竖排布局重排为三行按钮，保持 292 px 宽左栏，所有既有测试与布局可操作。
- 窗口测试覆盖：平行/垂直/等长/角度（90°）/半径（圆 r10→12）/同心（移动第二圆心）/线-圆相切；圆上尝试直线约束被拒且约束数不变；DOF 标题持续显示；约束列表与返回流程。

### 3. 工程格式 v5 与兼容

- 保存 manifest 的 `schemaVersion` 升为 **5**；`open` 接受 v1–v5。v4 及更早文件保持原件只读：项目库 `open` 返回原版本并生成新身份/修订，`copy` 产出独立 v5；应用打开旧版（v1–v4）时走 legacy 路径并提示另存为 v5，原路径不被覆盖。
- v5 新约束 JSON：
  - `parallel` / `perpendicular` / `equal_length`：`contour`、`edge`、`contourB`、`edgeB`。
  - `angle`：上述四字段 + `value`（度）。
  - `radius`：`contour`、`edge`（写 0）、`value`（mm）。
  - `concentric`：`contour`、`contourB`（附 `edge:0`、`edgeB:0`）。
  - `tangent`：`contour`、`edge`（圆-圆写 0）、`contourB`，不写 value。
  - 旧 4 种 kind 的 v5 编码保持紧凑（不额外写 `edgeB`/`contourB`），旧版约束可继续被新应用读取。
- 读取严格校验：新 kind 仅允许 `schema>=5`；字段类型/有限数值/缺失必填字段被拒；未知 kind、未来 schema、未知 requiredFeatures 仍拒绝且不写文件；读取后仍执行 `constraints::check` 保证值域/几何合法。
- 已加入 [v4 夹具](../fixtures/v4)：`sample-a.rad3d`（9000 B，单实体 23482.4071053 mm³ + 两隐藏草图）与 `constrained.rad3d`（1028 B，6 条旧约束）。测试验证 v4 打开版本=4、原字节不变、重新保存为 v5 且几何/约束保留；v4 夹具经 Library `copy` 生成独立 v5 工程。

## 故障/边界矩阵

| 场景 | 实测 | 结论 |
|---|---|---|
| 每种新约束的初始投影 | 两线不平行/不等长→Parallel/Perpendicular/EqualLength；60°/90°/150° Angle；两圆不同心→Concentric；r=5 与 r=3 圆心距 20 → 外切；线-圆短线段/过圆心等无解情形 | 通过 |
| 重复与冲突 | 对称边对/圆对、重复 Radius、反向平行等 Duplicate；Parallel+Perpendicular、Parallel+Angle60、Angle60+H/V 矩形、EqualLength+矛盾 Length、Concentric 固定跨度、Tangent 固定跨度、过圆心直线相切等 Conflict；逐字段无副作用、不消耗 id、`involved` 含相关约束 | 通过 |
| 拖动/尺寸编辑保持 | editPoint 拖动新约束下的边/圆心；圆拖动保持 Radius/同心/相切；`editDimension` 改圆半径同步 Radius；矛盾半径编辑回滚并给出 involved | 通过 |
| 删除引用 | 矩形删边、圆/线段/相切圆、3 边链→2 边→整删；约束被移除，剩余引用重映射，`check` clean | 通过 |
| 剩余自由度 | 空草图/矩形/H+V/Length/Parallel/Perpendicular/Angle/Radius/Tangent/Concentric/组合的 variables、rank、DOF、overConstrained、violated 与扰动恢复 | 通过 |
| 无效引用与值域 | 越界 contour/edge、圆当直线、直线/圆弧当圆、Radius≤0/NaN/Inf、Angle 0/180/负/>180、Concentric 非圆、Tangent 反向/线线/弧/越界 | InvalidReference/InvalidGeometry 且不改草图 |
| v5 往返 | 一个合法草图覆盖全部 11 种约束（12 条，含两 Tangent），逐字段精确往返，`check` clean；可选字段默认值 | 通过（100 项） |
| v4 拒新 kind | 手写 v4 中 7 种新 kind 全部 `Unknown constraint`；未知 kind、schema 6、缺 documentId/revision、类型错误、缺必填字段、坏值/坏几何均拒绝且原文件字节不变 | 通过 |
| v4 夹具迁移 | v4 `sample-a`/`constrained` 版本=4、原字节不变；重新保存 v5 保留 id/revision/几何/约束；Library copy 生成独立 v5 | 通过 |
| UI 新约束流 | 15 项窗口断言：双对象选择、角度输入、半径/同心/相切、圆上非法约束拒绝、DOF 标题、列表、返回 | 通过 |
| 既有回归 | 约束 293、S3/S4/S5、v1–v3 迁移、项目/恢复/异步预览、viewer 189 PASS 全通过；CTest 19/19 | 通过 |

## 已知限制与后续

- 所有新约束都是平移不变的：非空草图剩余自由度最小为 2（无人为锚定/Fix 约束；空草图为 0）。`overConstrained` 用 `violated` 或 `rank<equations` 表达，因此“一致但冗余”也标为 over；未提供自由度方向/奇异向量显示。
- Radius 仅支持完整圆轮廓（`profile.radius>0`），不适用于三点弧；Tangent 线-圆使用无限支撑线距离、圆-圆仅外切；Angle 为无向 0–180°，不支持定向角/弧度输入；方向类残差以弧度计并按 1e-6 容差判定。
- 新约束引用仍是会话内 `contour/edge` 索引；删除边会移除受影响约束而不是迁移到稳定命名；稳定引用、特征历史与上游尺寸重建属于 R18（S7）。冲突 `involved` 为相关约束集合，可能宽于严格最小冲突集。
- v5 新 kind 仅能被 0.0.7+ 读取；旧应用不能读取 v5。v1–v4 由核心读取并迁移到 v5；应用 legacy 提示（另存）已加入文件打开/项目打开路径，但窗口测试没有逐一走系统文件对话框验证所有 v4 打开分支；核心与项目库测试已覆盖。
- 约束求解仍为小规模稠密数值方法；未做大草图/上千约束性能基线；异步预览仍只覆盖工具/草图预览，约束求解本身同步。未做真实触屏/鼠标延迟测量与移动端验证。
- 下一轮 S7 将处理 R18 特征历史、参数编辑、重建与断引用重选；交换/单位与性能基线安排在 1.0 发布验证轮（S9/S10）。
