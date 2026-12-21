# S3 几何约束、多轮廓与贯穿 · Windows 验证报告

日期：2026-12-21 · 版本：Rad3D 0.0.4 · 平台：Windows x64 Release

[开发计划](../04-development-plan.md) · [产品需求与样件 A](../01-product.md)

## 环境与复现

- MSVC 14.44（VS 2022 Build Tools 17.14）、CMake 3.31.6-msvc6、OpenCASCADE 8.0.2（项目内 `.deps/occt`）。
- 配置：`cmake --preset windows-x64`（启用 `RAD3D_VIEWER_TEST` 时包含原生隐藏视口测试）。
- 构建：`cmake --build --preset windows-release`，`rad3d_core`、`rad3d_verify`、`Rad3D` 全部 Release 通过，无编译警告。
- 全量：`ctest --preset windows-release` → **12/12 通过，24.15 秒**，日志见 [ctest-0.0.4.txt](../../build/windows-x64/ctest-0.0.4.txt)。
- 主程序：`build/windows-x64/app/0.0.4/Release/Rad3D.exe`，经 [Rad3D.cmd](../../Rad3D.cmd) 启动；标题为“未命名 — Rad3D 0.0.4 · 草图与实体建模”，启动后 3 秒与再等 2 秒均 `Responding=True`，关闭请求被接受并退出。

## 自动化结果

| 场景 | 结果 | 覆盖 |
|---|---|---|
| `geometry.constraints` | 293 项 PASS | 重合、水平、竖直、固定长度；欠约束、拖动、尺寸编辑；重复与冲突回滚；封口重合；删除图元后的约束清理与重映射 |
| `geometry.regions` | 155 项 PASS | 圆/直线链/三点弧；开口、退化、自交、重叠/接触定位；多外轮廓、内孔、同心环、多个岛与四层嵌套；面积 |
| `geometry.s3` | 33 项 PASS | 多区域拉伸与孔、多实体、方向/区域选择、贯穿（正向/反向/跨平面/未相交回滚）、合并与撤销重做、v3 读写、保存后继续约束编辑 |
| `viewer.windows` | 112 项 PASS | 全部旧回归 + S3 界面、重合封口、拖动、区域列表、多轮廓内孔、合并、贯穿、样件 A、保存重开与 STEP/STL 回读 |
| 其余 8 项 | 全部通过 | 旧 plate/step/invalid/modeling/files/tools/sketch/sketch_objects 回归；v1/v2 迁移纳入 `sketch_objects` |

核心测试结果可单独复现（在工作目录 `build/windows-x64`，PATH 前加入 `.deps/occt/Library/bin`）：

```powershell
.\Release\rad3d_verify.exe constraints
.\Release\rad3d_verify.exe regions
.\Release\rad3d_verify.exe s3
.\Release\rad3d_verify.exe sketch_objects
```

## 实现摘要

- **约束求解**（[constraints.cpp](../../core/sketch/constraints.cpp)）：把各轮廓顶点（闭合链首尾为同一变量）作为变量，Coincident 两条方程，Horizontal/Vertical/Length 各一条；采用带 Tikhonov 正则的 KKT / 阻尼 Gauss-Newton 与线搜索。欠约束系统保留自由度；拖动顶点先钉住 preferred 再最小调整其余点；固定长度用于直线段；重复约束（同边同类型、同边同值长度、无序点对）返回 `Duplicate`，矛盾或退化返回 `Conflict`，失败不消耗 id、不改几何与约束。开口链首尾 Coincident 封口后被闭合拓扑吸收，旧末点引用归一到 0。删除图元会清理引用该轮廓的约束并重映射轮廓索引。
- **区域识别**（[regions.cpp](../../core/geometry/regions.cpp)）：支持圆、直线链、三点圆弧和混合曲线；逐轮廓校验退化与开口，边级 bbox 剪枝 + OCCT 距离判定自交与跨轮廓相交/接触；用解析边界点与 OCCT 面分类建立包含层级。偶数层为外边界，奇数层为内孔，支持下层岛再形成独立区域（四层同心/矩形嵌套已测）。面积由 Green 公式解析积分（圆、直线、优/劣弧），1000 边多边形含孔约 34 ms。
- **拉伸、合并与贯穿**（[sketch.cpp](../../core/geometry/sketch.cpp)、[document.cpp](../../core/document/document.cpp)）：按区域构面（含孔、自动统一外环/内孔方向），多个不相交区域可一次拉伸为一个含多个实体的 Body；定深切除/合并保留带符号拉伸方向。`mergeSketch` 与源草图隐藏在同一撤销步骤中，未增加材料时拒绝且无副作用。`formThrough` 将目标顶点投影到草图法向求贯穿范围，起点与终点各留余量，支持顶面反向、底面反向以及草图平面穿过目标时覆盖两侧；方向未穿过目标或切除无交时拒绝，文档、草图与撤销栈保持原状。
- **v3 工程格式**：`sketches/<id>.json` 写入 `profiles` 数组与 `constraints` 数组，`schemaVersion=3`；保留 v1/v2 读取，v2 夹具保存在 [tests/fixtures/v2](../../tests/fixtures/v2)。应用打开旧版工程后要求另存为新文件，`legacy` 保护原文件不被覆盖；保存重开仍可继续约束编辑。
- **界面**：[sketch.cpp](../../apps/windows/sketch.cpp) 增加“新增轮廓 / 图元与约束 / 封闭区域”区域列表（可 Ctrl/Shift 多选）与六种成型动作；约束列表显示 id、类型与引用，支持删除约束；冲突/重复在“图元与约束”中给出中文定位并保留上次可行解；拖动顶点实时求解。贯穿动作默认沿 −法向，勾选“反向（+法向）”切换方向并禁用距离输入；合并/切除要求可见精确实体目标。

## 样件 A（从空白工程）

窗口测试 `Panel::verifyS3` 从空文档开始，通过界面动作完成：

1. 绘制 80 × 50 mm 矩形，拉伸 6 mm。
2. 选顶面新建草图，以 (40, 25) mm 为圆心、5 mm 为半径画圆，贯穿切除，方向默认 −法向。
3. 在等轴测视口选取四条 6 mm 竖向边，增加 3 mm 等半径圆角。
4. 保存工程并重开；导出 STEP、STL 并读回。

| 指标 | 实测 | 验收 |
|---|---|---|
| 实体数 / 包围盒 | 1 个实体；80 × 50 × 6 mm | 一个有效闭合实体，包围盒一致 |
| 最终体积 | **23482.4071053 mm³**，与 `6 × [4000 − (4−π)×9 − 25π]` 的偏差 < 1e-3（数值积分/内核容差） | 解析基准 |
| 贯穿孔 | 去除 150π mm³；从 z=6 顶面贯穿到 z=0，预览体积 24000 − 150π | 一个贯穿孔 |
| STEP 回读 | 1 个实体；各轴尺寸与 80/50/6 偏差 < 0.01 mm；体积相对偏差 < 0.1% | R15/Q03 |
| STL 回读 | 精细导出 524 个三角形，可重新读为网格 | R16 基础回读；闭合/切片器复核留待 S6 |
| 保存/重开 | v3 包体积与几何一致；源草图隐藏保留 | R14 / S3 门禁 |

截图：[样件 A 完成图](../../build/windows-x64/s3-sample-a.png) · [贯穿切除预览](../../build/windows-x64/s3-through.png) · [多轮廓双内孔预览](../../build/windows-x64/s3-multi-hole.png)。样件文件为 `build/windows-x64/s3-sample-a.rad3d`、`s3-sample-a.step`、`s3-sample-a.stl`；这些本地产物每次复测会覆盖。

## 已知限制与后续

- 约束使用会话内轮廓/边索引引用，删除某轮廓的边会移除该轮廓上的约束；稳定引用、依赖图与重建属于 S10（R17/R18）。本阶段只实现重合、水平、竖直、固定长度，不含相切、同心、等长、角度、半径约束或自由度计数。
- 区域列表选择是“多不相交区域”的选择入口，尚未实现视口内区域点选高亮；同一草图多个不相交区域拉伸形成一个多实体 Body（`solid_count > 1`），仍作为单个文档对象参与撤销与保存。
- 首尾 Coincident 封口会转化为闭合链的隐式首尾同一顶点，该条约束不保留在约束列表；后续拖动与尺寸仍保持闭合。
- 删除图元对约束的清理策略较保守（整轮廓约束丢弃），跨轮廓保留的约束会随轮廓索引重映射。
- 圆/弧不能施加固定长度（改半径用尺寸编辑）；H/V/Length 引用圆弧或圆会被明确拒绝。
- 贯穿切除按目标包围盒投影计算范围并加余量；切割工具不保留为特征。合并产生不相连的多实体仍可成功（体积增加即可），未限制必须接触。
- 自动窗口回归使用隐藏原生视口和程序化消息，不手动点击系统文件对话框；STL 尚未做闭合/法向/切片器复核，P1 移动端仍待真机验证。
