# 长稳内存归因诊断：history 步数/字节、resident 与 phys_footprint

2026-12-22 · [30 分钟长稳](ipad-soak-30min.md) · [视口复用对照](ipad-viewport-reuse.md) · [Allocations 补记](ipad-memory-instruments.md) · [内存探针](ipad-memory-12.md) · [移动端交付计划](../07-mobile-delivery-plan.md) · [当前状态](../../STATUS.md)

## 结论

为解释 30 分钟长稳中 `resident_size` 的 +36 MB 增长，新增共享 C ABI `rad3d_history_stats`（返回撤销/重做步数与历史载荷估算 `historyBytes()`），并让 `--verify-soak` 同时采样 `task_vm_info.phys_footprint` 与历史统计。真机 5 分钟诊断（303.7 s、148 次编辑、12 实体）：

```text
PASS soak seconds=303.7 edits=148 volume=98322.384 residentBaselineMB=113.8 residentPeakMB=121.3 residentEndMB=121.3 physFootprintBaselineMB=240.9 physFootprintPeakMB=270.7 physFootprintEndMB=239.3 historyBaselineSteps=12 historyEndSteps=50 historyEndBytes=9450100 maxAutoSaveSeconds=0.092 autoSaveUnder5=1 undo30=1 redo30=1 bodies=12 smallMeshes=1
```

- `historySteps`：baseline 12 → 在 92 秒/46 次编辑时达到上限 **50**，之后一直是 50；`historyBytes` 在同一点达到 **9,450,100 字节（约 9.0 MiB）**并保持不变。说明 50 步历史预算已经填满，之后不是历史步数继续积累。
- `resident_size`：113.8 → 121.3 MB（+7.5 MB，303.7 秒）；慢速上升仍在。
- `phys_footprint`：基线 240.9 MB，峰值 270.7 MB（约 +29.8 MB，发生在历史填充期间），结束回落到 **239.3 MB**（低于基线）。这次 5 分钟运行中，物理足迹峰值可回收，不能仅凭 `resident_size` 判定为泄漏。
- 历史载荷只有约 9 MiB，远低于 128 MiB 字节预算，因此 30 分钟里 +36 MB 的 resident 增长不能主要归因于历史快照大小；更可能来自 Metal/CA/SwiftUI 视口重建与分配器保留。随后已做[视口复用](ipad-viewport-reuse.md)并在真机复跑 5 分钟：phys_footprint 峰值不再高于基线、结束 193.0 MB，但 resident 仍 +8.1 MB/5min；之后又完成了复用后的完整 30 分钟（`5C8B89C0…`）：resident 112.5→149.3 MB（+36.8 MB）、phys_footprint 基线/峰值 253.7 MB、结束 198.2 MB、history 50 步/9.45 MB，仍不能宣称无增长；30 分钟带诊断采样已完成，Instruments/分配归因仍待做。

## 实现

- [c_api.h](../../core/include/rad3d/c_api.h) / [c_api.cpp](../../core/api/c_api.cpp)：`rad3d_history_stats(session, int* steps, uint64_t* bytes)`，暴露 `Document::historySteps()/historyBytes()`；只读，失败返回错误。
- [Rad3DCoreBridge.h](../../apps/ipad/Bridge/Rad3DCoreBridge.h) / [Rad3DCoreBridge.mm](../../apps/ipad/Bridge/Rad3DCoreBridge.mm)：`historySteps`/`historyBytes` 属性；[Rad3DApp.swift](../../apps/ipad/Rad3D/Rad3DApp.swift) `PlateSession.historyStats()`。
- `soakSelfCheck`：新增 `memoryFootprintMB()`（`task_vm_info` 的 `phys_footprint`）；进度与最终报告增加 `physFootprint*`、`historyBaselineSteps`、`historyEndSteps`、`historyEndBytes`。
- 主机 macOS CTest 仍 **35/35**；新增 C ABI 不改变既有写入/撤销语义。

## 证据

- 真机 5 分钟诊断：`build/ipad-soak/B7006A32-8370-49A0-9E56-C571BC078822/soak.txt` 与 `soak-progress.txt`；命令 `./scripts/test-ipad-soak.sh <UDID> <TEAM> 300`；日志 `build/m20-ipad-soak-300.log`。
- 该次同样完成 30 undo/30 redo（`undo30=1 redo30=1`），最大自动保存 0.092 s。
- 30 分钟基线证据仍是 `ipad-soak-30min.md` 的 1804.2 s / 881 edits（无 footprint 采样）；复用后 30 分钟带诊断采样已完成：`build/ipad-soak/5C8B89C0-99CA-40C1-A6D5-210B93E59CC5/soak.txt`（1804.3 s / 881 edits，resident 112.5→149.3，phys_footprint 253.7→198.2，history 50/9.45 MB）。

## 尚未完成

- Allocations 10 秒空闲补记（[报告](ipad-memory-instruments.md)）：heap persistent 13.53 MB / 81,211 allocations，resident 约 272–303 MB，VM Tracker 空；仍不能解释 +36–37 MB resident。需要更长/真机 trace 与 VM/GPU 分解。
- 若确认视口重建（`.id(viewportState.id)` 每次提交新建 MTKView）带来的缓存增长，优化为复用 MTKView 并做同条件对照。
- 真实混合建模/Apple Pencil 的 30 分钟、Q01–Q06 其余项、系统 picker/强杀、异构 CAD 内核与 Android 真实工程编辑范围。
