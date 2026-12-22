# 视口复用优化：避免每次提交重建 MTKView，并做 5 分钟内存对照

2026-12-22 · [长稳内存归因](ipad-soak-diagnostic.md) · [30 分钟长稳](ipad-soak-30min.md) · [帧率探针](ipad-frame-rate.md) · [移动端交付计划](../07-mobile-delivery-plan.md) · [当前状态](../../STATUS.md)

## 改动

此前 `ContentView` 用 `.id(viewportState.id)` 让每次提交都新建 `Viewport`/`PlateView`，从而重新创建 Metal 管线、手势、观察者与缓冲。长稳里每约 2 秒就有一次提交，这被怀疑是 resident/phys_footprint 增长的来源之一。

本次改为：

- [Viewport.swift](../../apps/ipad/Viewport/Viewport.swift)：
  - `PlateView.prepare(_:identity:)` 只做一次 Metal 管线、命令队列、手势、观察者与辅助层搭建；
  - `loadMesh(_:identity:)` 只重新上传 vertices/faces/points/segments/edges、metrics 与 centerRadius，并清空不再存在的点/边缓冲；
  - `setMesh(_:identity:)` 按 `PlateState.id` 判断是否需要更新；
  - 新增 `Viewport.identity: UUID`。
- [Rad3DApp.swift](../../apps/ipad/Rad3D/Rad3DApp.swift)：传入 `identity: viewportState.id`，移除 `Viewport` 的 `.id(viewportState.id)`。

## 回归验证

- 视口复用后完整套件通过：
  - iPad 模拟器：kernel、pick（`navigation=true`）、reopen、fileDelivery、generalModeling、crashResume、undoDepth、frameRate、startupProbe、memoryProbe、stepImport、ui-flow、Bambu/Gmsh 独立回读；samples 在 `build/ipad-samples/9B0165F0-BADE-49F1-8C8E-FE9C24552E5A`。
  - iPad Air 11-inch (M4) 真机：同一套件通过；`frameRate frames=182 fps=60.3 p50ms=16.7 p95ms=20.7 seconds=3.00`，`memoryProbe ... frames=181 fps=60.1 p50ms=16.7 p95ms=16.9`，报告在 `build/ipad-device/A0C283C1-E8B1-41C8-9AE7-8CC266C56A08/`。
  - 主机 CTest **35/35**、interaction **7/7**（未改 C++ 几何）。
- 手势/2D 草图路径未改；验证的是 3D 视口 mesh 更新、选择/拾取和推拉预览；真实手指导航仍需人工触摸复验。

## 5 分钟内存对照（真机，300 秒）

两次使用相同 12 实体/小网格场景、相同 2 秒节奏 pushpull ±1；均 `undo30=1 redo30=1`、自动保存 <5 s。

| 指标 | 复用前 `B7006A32…` | 复用后 `0A397C84…` |
| --- | ---: | ---: |
| 运行 | 303.7 s / 148 edits | 304.6 s / 147 edits |
| resident 基线 → 结束 | 113.8 → 121.3 MB（+7.5） | 112.4 → 120.5 MB（+8.1） |
| phys_footprint 基线/峰值/结束 | 240.9 / 270.7 / 239.3 MB | 253.7 / 253.7 / 193.0 MB |
| historySteps | 12 → 50 | 12 → 50 |
| historyBytes | 9,450,100 | 9,450,100 |
| 最大 autoSave | 0.092 s | 0.088 s |

复用后 `phys_footprint` 不再在 5 分钟内超过基线峰值，且结束明显回落（193.0 MB）；但 `resident_size` 仍以近似速度缓慢上升（+8.1 MB/5min，对比 +7.5 MB）。因此：

- 视口复用**没有解决 resident 慢增长**，不能宣称内存已无增长；
- 它可能降低了视口重建带来的瞬时物理足迹/缓存压力；需要完整 30 分钟（带 footprint/history 采样）和 Instruments 才能定论；
- 复用后的 30 分钟长稳尚未运行；上一次 30 分钟是复用前（`ipad-soak-30min.md`）。

## 30 分钟复跑：完成（复用后）

复用后的完整 30 分钟真机长稳（2026-12-22，设备保持解锁）已完成：

```text
PASS soak seconds=1804.3 edits=881 volume=99612.704 residentBaselineMB=112.5 residentPeakMB=149.3 residentEndMB=149.3 physFootprintBaselineMB=253.7 physFootprintPeakMB=253.7 physFootprintEndMB=198.2 historyBaselineSteps=12 historyEndSteps=50 historyEndBytes=9450100 maxAutoSaveSeconds=0.104 autoSaveUnder5=1 undo30=1 redo30=1 bodies=12 smallMeshes=1
```

- 881 次真实编辑、无崩溃；`autoSaveUnder5=1`（最大 0.104 s）；30 Undo/30 Redo 通过。
- `resident_size` 112.5 → 149.3 MB（**+36.8 MB**），与复用前 30 分钟的 113.7→149.7（+36.0 MB）几乎相同；视口复用没有消除 resident 慢增长。
- `phys_footprint` 基线/峰值 253.7 MB、结束 **198.2 MB**（低于基线）；本次 30 分钟里物理足迹没有持续超过初始化水平。
- `historySteps` 12→50、`historyBytes` 9,450,100（约 9.0 MiB）；与 5 分钟诊断一致，历史步数/字节已封顶。
- 结论不变：不能宣称内存无泄漏；resident 慢增长仍存在，但复用的物理足迹峰值不再恶化；还需要 Instruments/分配归因。复用后完整 30 分钟数据已补齐，不再只有 5 分钟对照。

### 历史中断尝试（未完成，保留）

复用后还曾尝试过两次未完成的 1800 秒运行：

- **真机**：进度到 **949 秒/466 次编辑**（resident 133.4 MB、phys_footprint 241.5 MB、history 50 步/9.45 MB）后停止更新；设备随后处于锁屏/挂起状态，应用进程仍在但不再推进，脚本在等待最终报告时超时（无 `soak.txt`）。部分进度在 `build/ipad-soak/141D4142-063F-474C-950B-58F2906C0D03/`。
- **模拟器**：新增 `scripts/test-ipad-simulator-soak.sh` 后在模拟器复跑 1800 秒；在 **1213 秒/586 次编辑**时一次编辑的 `waitForIdle` 超过 12 秒超时，报告为 `FAIL soak soak edit 598 failed: timeout`（`soak.txt`），`soak-progress` 最后为 resident 114.1 MB、phys_footprint 39.5 MB、history 50 步/9.45 MB；未完成 30 分钟，不能据此判断 30 分钟内存曲线。日志 `build/m24-ipad-simulator-soak-1800.log`，结果 `build/ipad-simulator-soak/3ED080E7-750D-41DD-A703-455D80A1C559/`。

这两次失败尝试不能替代 30 分钟数据；上方的 `5C8B89C0…` 才是复用后的完整 30 分钟。模拟器长跑后一次编辑超时的原因仍待调查。

## 尚未完成

- Instruments Allocations/Leaks 与 GPU/VM 资源归因；模拟器 1213 秒处一次编辑超时的原因（真机复用后完整 30 分钟已完成，证据见上）。
- 真实手指导航/Apple Pencil、系统 picker/强杀、Q01–Q06 其余项、异构 CAD 内核与 Android 真实工程编辑范围。
