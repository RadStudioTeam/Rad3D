# C 撤销深度：30 次有效修改、30 次撤销、30 次重做

2026-12-22 · [通用建模 C 首轮](ipad-general-modeling-c.md) · [跨进程恢复](ipad-crash-resume.md) · [移动端交付计划](../07-mobile-delivery-plan.md) · [当前状态](../../STATUS.md)

## 结论

新增 `--verify-undo-depth`，用通用路径验证最近 30 次操作可完整撤销/重做：

1. 空白 XY 草图绘制 80×50 矩形，拉伸 6 mm（体积 24000 mm³）。
2. 连续 30 次在顶面 `pushPull +1 mm`（高度 6→36 mm，体积每次增加 4000 mm³，最终 **144000 mm³**）。
3. 连续 30 次 `Undo`：每一步体积按 `80×50×(36−step)` 回退，第 30 次回到 **24000 mm³**（拉伸仍在）。
4. 连续 30 次 `Redo`：每一步体积按 `80×50×(6+step)` 前推，第 30 次回到 **144000 mm³**。
5. 每一步都是真实的 `runModel`/`ModelEdit` 文档提交与检查点（不是只操作一个本地计数）。

iPad 模拟器与 iPad Air 11-inch (M4) 真机输出：

```text
PASS undoDepth edits=30 undo=30 redo=30 volume=144000 editSeconds=1.27 undoRedoSeconds=2.54
```

（真机 `editSeconds=1.27`、`undoRedoSeconds=2.54`；模拟器为 `1.30`、`2.53`。计时包含每步 OCCT 操作与 `.recovery` 检查点写入，仅这一次 80×50 草图/拉伸/推拉小模型的一条样本，不是 Q01–Q06 或 30 分钟长稳的 P95。）

## 实现

- [Rad3DApp.swift](../../apps/ipad/Rad3D/Rad3DApp.swift)：`undoDepthSelfCheck` 与 `writeUndoDepthReport`；`--verify-undo-depth` 启动分支；`.tests/<run>` 隔离目录条件。
- 复用通用 `makeDraft(plane:0)` → `persistStroke` → `begin(.extrude)`/`runModel` → 顶面 `ModelEdit(op:.pushPull)` → `ModelEdit(op:.undo/.redo)`，不调用安装板向导/板件命令。
- [test-ipad.sh](../../scripts/test-ipad.sh)：在 crashResume 之后启动并等待 `undo-depth` 报告，检查 `PASS undoDepth ` 前缀（最多等 90 秒）。
- [test-ipad-device.sh](../../scripts/test-ipad-device.sh)：`launch_test undo-depth` + `read_report undo-depth 'PASS undoDepth '`。

## 验证

- `./scripts/test-ipad.sh`：iPad 模拟器 Release 全套通过；`PASS undoDepth edits=30 undo=30 redo=30 volume=144000 editSeconds=1.30 undoRedoSeconds=2.53`；samples 在 `build/ipad-samples/4CECABB8-A4FE-46C3-A680-18A3598A4F8F`。
- `./scripts/test-ipad-device.sh <UDID> <TEAM>`：iPad Air 11-inch (M4)、iPadOS 27.2.1 (24B156)，Debug 重建/安装后 kernel、pick、reopen、fileDelivery、generalModeling、crashResume、**undoDepth**、stepImport、ui-flow 全部通过；报告在 `build/ipad-device/35EBD68B-1524-429A-B1AE-ED10F60EBE59/`。
- 主机侧既有 macOS CTest **35/35**、interaction **7/7**（本轮未改共享 C++）。

## 尚未完成 / 边界

- 这是 **30 次相同推拉操作**的合成深度测试，不是“连续 30 分钟编辑”；没有测真实手写笔/触摸、不同特征类型混合、内存/磁盘增长、后台挂起、满盘/只读目标中断。
- 没有验证重做栈在一次新的有效操作后被清空的边界（既有 C++ 回归有该类断言，但本 iPad 夹具未另测）。
- 仍缺真实 UI 的过大圆角取消/写盘中途强杀、人工恢复菜单、异构 CAD 内核回读（STL/STEP 已由 [Bambu Studio](ipad-independent-readback.md) 与 [Gmsh](ipad-independent-step.md) 回读）、Q01–Q06 性能与 Android 真实工程编辑范围。
