# 通用建模 A 样件端到端自动验收（无向导/无预制板坯）

2026-12-22 · [方向纠正](https://github.com/RadStudioTeam/Rad3D/blob/19f3eafd7a1445d7b79fe63677cf67551197cbfd/docs/reports/ipad-general-modeling-direction.md) · [执行计划](../engineering/plan.md) · [iPad 计划](../guides/ipad.md) · [当前状态](../../STATUS.md)

## 结论

新增 `--verify-general-modeling`：从空 `PlateSession` 和空白 XY 草图开始，**不使用安装板向导、板坯步骤或 `rad3d_create_mounting_plate`/`rad3d_plate_next`**，通过产品 UI 使用的同一组 `ContentView` 状态方法完成 A 样件：

```text
blank XY sketch
  → freehand 80×50 rectangle (Draft.addSegment + persistStroke)
  → Extrude (begin(.extrude) + runModel; 6 mm default)
  → pick top planar face + startFace + circle Ø10 at face (40,25)
  → Through cut from face sketch
  → select four outer vertical edges from scene IDs + Fillet R3
  → measure top/bottom face gap and hole diameter
  → Undo / Redo fillet
  → save / reopen a new PlateSession
  → export STEP and STL
```

输出：

```text
PASS generalModeling freeBlank=1 extrude=1 faceSketch=1 through=1 fillet=1 measureThickness=1 measureDiameter=1 undoRedo=1 saveReopen=1 step=1 stl=1 invalidFillet=1 historyUnchanged=1 autoSave=1 recovered=1 cExport=1 autoSaveSeconds=0.041 volume=23482.407105255377
```

这补上了 [方向纠正报告](https://github.com/RadStudioTeam/Rad3D/blob/19f3eafd7a1445d7b79fe63677cf67551197cbfd/docs/reports/ipad-general-modeling-direction.md) 指出的缺口：此前 free modeling 的矩形/拉伸、独立圆草图、面上圆贯穿和四边圆角分别由 `uiFlowSelfCheck`、`sample()`/kernel 测试覆盖，现在有一条**同一空白工程开始、同一状态流结束**的 A 样件路径。

> 后续已在该路径追加 C 的过大圆角拒绝、自动保存、恢复副本读取和恢复 STEP 导出，见 [通用建模 C 自动验收](ipad-general-modeling-c.md)。上面的输出行是当前包含 C 标记的完整结果。

> 通用 A 导出的 STL 已由独立切片器 Bambu Studio 回读并切片（`manifold=yes`、1 part、80×50×6 mm、524 facets、网格体积 23482.912 mm³、30 层 gcode），见 [独立切片器回读](ipad-independent-readback.md)。Bambu Studio 不能读 STEP；STEP 的独立应用回读见下。

> 通用 A 的 STEP 已由独立 Gmsh 4.15.2 回读为 1 个实体、80×50×6 mm、23482.407105 mm³，见 [独立 STEP 回读](ipad-independent-step.md)。

## 与旧夹具的区别

- **不是**旧 `createMountingPlate()`：没有 `Mounting plate` 模板实体，没有三步板坯参数 UI。
- 起点是 `makeDraft(plane: 0)` 的空白草图；矩形由四段 `addSegment` 组成（`freehand rectangle`），拉伸命令由 `begin(.extrude)` 产生（默认 6 mm；`ModelEdit` 的默认 amount 与旧向导无关）。
- 顶面圆：从 Extrude 后的 `SceneMesh.metrics` 找到 `nz>0.99` 的平面，`startFace` 进入面草图；`addCircle` 半径 5，`persistStroke` 后 `begin(.through)` 生成贯穿切除。
- 圆角：从切除后的 `SceneMesh.buffers["segments"/"edges"]` 识别四条 x∈{0,80} 的竖边，按真实 `PickID` 放入 `Selection`，`begin(.fillet)` 带四条边、`amount=3`。
- 仍走真实核心命令：`rad3d_sketch_next`、`rad3d_sketch_form`、`rad3d_edit_next`、`rad3d_save_project`/`rad3d_open_project`、`rad3d_export`；不是只校验算术。
- 测量使用 `SceneMesh.measurement`（UI 选中后显示的同一函数）：`间距 6.000 mm` 和 `直径 Ø10.000 mm`。
- Undo/Redo 是真实 `ModelEdit(op:.undo/.redo)` 一步历史；保存/重开用新的 `PlateSession` 且检查 1 实体/体积；STEP/STL 由共享导出生成非空文件。

## 代码位置

- [Rad3DApp.swift](../../apps/ipad/Rad3D/App/Rad3DApp.swift) `generalModelingSelfCheck`（位于 simulator/device 自检块）与 `writeGeneralModelingReport`。
- `ContentView.startupTasks` 新增 `--verify-general-modeling` 入口，写 `tmp/general-modeling-<run>.txt`。
- [test-ipad.sh](../../scripts/test-ipad.sh) 与 [test-ipad-device.sh](../../scripts/test-ipad-device.sh) 在 kernel/pick/reopen/fileDelivery 之后、ui-flow 之前运行并检查 `PASS generalModeling ` 前缀。
- 产品 UI 的安装板向导入口/板坯参数面板已在本轮之前移除，见 [方向纠正报告](https://github.com/RadStudioTeam/Rad3D/blob/19f3eafd7a1445d7b79fe63677cf67551197cbfd/docs/reports/ipad-general-modeling-direction.md) 和提交 `59f195f`；旧板件命令只出现在 `--verify-kernel`/`--verify-reopen`/旧文件交付夹具中，不在通用 A 路径中调用。

## 验证

- `./scripts/test-ipad.sh`：iPad 模拟器 Release 完整套件通过；新增：
  `PASS generalModeling freeBlank=1 extrude=1 faceSketch=1 through=1 fillet=1 measureThickness=1 measureDiameter=1 undoRedo=1 saveReopen=1 step=1 stl=1 volume=23482.407105255377`
- `./scripts/test-ipad-device.sh <UDID> <TEAM>`：iPad Air 11-inch (M4)，iPadOS 27.2.1 (24B156)，Debug 重建/安装后 kernel、pick（`navigation=true`）、reopen、fileDelivery、**generalModeling**、ui-flow 全部通过；报告在 `build/ipad-device/AC274EC9-10BD-4AEF-AD00-02C8E219F8D9/`。

## 仍然没有完成

- 这是 **ContentView 状态方法级**的端到端自动验收（与 `uiFlowSelfCheck` 同级），**不是真实触摸/Apple Pencil 事件注入**：没有验证手指/笔事件到状态的完整 UIKit→SwiftUI 路径，也没有人工手感、掌触、压力/倾角、延迟或帧率。
- 系统 Files picker、工程子菜单、重命名/回收站的新 UI 人工操作；真实磁盘满、后台挂起/强退；异构内核 CAD 回读（STL 已由 [独立切片器](ipad-independent-readback.md)、STEP 已由 [Gmsh](ipad-independent-step.md) 回读，二者均非异构内核）。
- B 首轮（英寸 STEP 导入、复制、副本切槽、隐藏原件、仅导出新体）已由 [B 报告](ipad-step-import-b.md) 自动覆盖，但真实 Files picker、多实体装配/第三方 STEP 和人工 B 仍待签收；C 的拒绝、自动保存和恢复副本读取已由 [C 报告](ipad-general-modeling-c.md) 覆盖首轮，真实 UI 取消/强杀/30 分钟长稳仍待办。
- Android 真实工程读取范围仍待修；实体 Android 触笔无设备。
- 旧 `安装板验证.rad3d`、kernel 板件夹具和 `--show-free` 的 `sample()` 仍是测试/调试辅助，不在产品入口；是否彻底移除由后续决定。
