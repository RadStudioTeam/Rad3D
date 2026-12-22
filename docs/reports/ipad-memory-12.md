# 30 分钟长稳相关首轮探针：12 个独立实体的驻留内存与视口绘制

2026-12-22 · [帧率探针](ipad-frame-rate.md) · [启动/打开探针](ipad-startup-open.md) · [长稳内存归因](ipad-soak-diagnostic.md) · [移动端交付计划](../07-mobile-delivery-plan.md) · [当前状态](../../STATUS.md)

## 结论

新增 `--verify-memory`：导入英寸板后，通过 11 次真实 `ModelEdit(op:.copy)`（每次 +60 mm X）建立 **12 个独立实体**（12 × 524 个 STL 三角面 ≈ 6288 面），在每一步后采样 `mach_task_basic_info.resident_size`，再用真实 3D 视口做 3 秒合成相机旋转的 `MTKView.draw` 帧时间探针。

真机（iPad Air 11-inch (M4)）输出：

```text
PASS memoryProbe bodies=12 volume=98322.38399999996 residentBaselineMB=135.8 residentAfterImportMB=144.1 residentPeakMB=144.1 residentAfterMB=112.7 deltaFromBaselineMB=8.4 frames=182 fps=60.3 p50ms=16.7 p95ms=22.4 smallMeshes=1
```

- 12 个实体、总体积 **98322.384 mm³**（12 × 8193.532）。
- 驻留内存：建立 probe 会话后 **135.8 MB** → 导入后 **144.1 MB** → 12 实体后的采样峰值 **144.1 MB**，结束时 112.7 MB；相对基线峰值增量 **+8.4 MB**。
- 12 实体场景 182 次真实绘制 / 约 3 秒，平均 **60.3 FPS**，P50 16.7 ms，P95 **22.4 ms**。

模拟器（Release）输出：

```text
PASS memoryProbe bodies=12 volume=98322.38399999996 residentBaselineMB=280.2 residentAfterImportMB=304.6 residentPeakMB=304.6 residentAfterMB=278.2 deltaFromBaselineMB=24.4 frames=179 fps=59.6 p50ms=16.6 p95ms=22.0 smallMeshes=1
```

## 边界（不是完整 Q04 长稳）

- **不是约 12 万三角面**：每块板是 524 面的网格，12 块约 6288 面；没有高面数装配 STEP/曲面。
- **不是 60 秒持续旋转**：只做了 3 秒合成相机 yaw 更新，没有真实手指/触笔输入；没有 GPU 时间、CPU/温度、掉帧原因或 Instruments 采样。
- 内存是 `resident_size` 快照/采样峰值，不是 VM footprint/physical footprint；结束值低于基线说明分配器回收了临时缓冲，不能用单点 after-before 代表峰值。不同运行会波动（模拟器基线约 280 MB，真机约 136 MB；之前单块板空闲探针也有约 270 MB 的模拟器值）。
- 没有 30 分钟连续编辑（Q04 仍未完成）、Q01 10 万面/60 秒、Q02 输入延迟、Q05 离线/读屏/主题、Q06 用户测试或 100 MB 工程打开；没有真机手工建模。

## 实现

- [Rad3DApp.swift](../../apps/ipad/Rad3D/Rad3DApp.swift)：`memoryProbeSelfCheck`、`residentMemoryMB()`、`writeMemoryProbeReport`；`--verify-memory` 启动分支；每步 copy 后检查 `bodies` 数和总体积；复用 `frameRateAnimation`/`ViewportFrameProbe`。
- [test-ipad.sh](../../scripts/test-ipad.sh) 在 startupProbe 之后运行 `--verify-memory`；[test-ipad-device.sh](../../scripts/test-ipad-device.sh) 用 `launch_test memory` + `read_report memory-probe 'PASS memoryProbe '`。
- `residentMemoryMB()` 在 iOS 上调用 `task_info(mach_task_self_, MACH_TASK_BASIC_INFO, …)`；如果返回失败会抛错，不能静默通过。

## 证据

- 真机套件（`build/m18-ipad-device-run.log`）：报告在 `build/ipad-device/35EBD68B-1524-429A-B1AE-ED10F60EBE59/`。
- 模拟器套件（`build/m18-ipad-simulator-test.log`）：samples 在 `build/ipad-samples/4CECABB8-A4FE-46C3-A680-18A3598A4F8F`。
- 同一套件通过 kernel、pick、reopen、fileDelivery、generalModeling、crashResume、undoDepth、frameRate、startupProbe、**memoryProbe**、stepImport、ui-flow、STL/STEP 独立回读；主机 CTest **35/35**、interaction **7/7**。

## 尚未完成 / 下一步

- 约 12 万三角面真实装配、60 秒持续旋转、真实手指/触笔、GPU/CPU/温度与掉帧分析。
- Q04 30 分钟长稳与内存增长曲线；Q02 输入延迟；多轮冷启动；100 MB 工程打开。
- 真人 A/B 建模、系统 picker/确认框、写盘中途强杀、异构 CAD 内核与 Android 真实工程编辑范围。
