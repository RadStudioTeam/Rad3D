# 首轮 Q02 帧时间探针：真实 MTKView 绘制调用（小模型）

2026-12-22 · [独立 STEP 回读](ipad-independent-step.md) · [移动端交付计划](../07-mobile-delivery-plan.md) · [iPad 计划](../05-ipad-plan.md) · [当前状态](../../STATUS.md)

## 结论

新增 `--verify-frame-rate`：在 iPad 上导入 524 面片的英寸板，显示真实 3D 视口，用约 120 Hz 的 SwiftUI 相机 yaw 更新驱动旋转 3 秒；在 `PlateView.draw` 中记录**真实 MTKView 绘制调用**的时间戳，而不是只看定时器触发次数。

```text
PASS frameRate frames=181 fps=60.1 p50ms=16.7 p95ms=16.9 seconds=3.00 importSeconds=0.01 bodies=1 smallModel=1
```

- iPad Air 11-inch (M4) 真机：181 次绘制 / 3.00 秒，平均 **60.1 FPS**，帧间隔中位数 **16.7 ms**，P95 **16.9 ms**。
- iPad 模拟器（Release）：180 次 / 3.00 秒，平均 **59.7 FPS**，P50 **16.7 ms**，P95 **18.5 ms**。
- 同一轮小模型 STEP 导入耗时：真机 **0.01 s**，模拟器 0.10 s（只作参考，不是 Q05/Q06）。

这是 Q02 的**首轮小模型探针**，不等于 Q02 验收完成：Q02 还要求约 10 万三角面、连续 60 秒、真实手指旋转，且目标 P95 接近 16.7 ms；本探针只有 524 面片、3 秒、合成状态驱动的相机变化，P95 16.9 ms 略高于 16.7 ms 的单帧预算，且不同运行会波动。

## 实现

- [Viewport.swift](../../apps/ipad/Viewport/Viewport.swift)：仅测试构建内新增 `ViewportFrameProbe`（`begin`/`record`/`finish`）；`PlateView.draw` 末尾记录一次真实 draw 时间戳。
- [Rad3DApp.swift](../../apps/ipad/Rad3D/Rad3DApp.swift)：`frameRateSelfCheck` 导入 `inch-plate.step`、显示 3D 视口，`frameRateAnimation` 每约 8.33 ms 更新 `camera.yaw` 持续 3 秒；统计真实 draw 间隔的帧数、均值、P50/P95，并报告导入耗时与 `smallModel=1`。
- [test-ipad.sh](../../scripts/test-ipad.sh) 在 undoDepth 之后运行 `--verify-frame-rate` 并检查 `PASS frameRate ` 前缀；[test-ipad-device.sh](../../scripts/test-ipad-device.sh) 用 `launch_test frame-rate` / `read_report frame-rate`。

## 证据

- 真机套件（`build/m18-ipad-device-run.log`）：`PASS frameRate frames=181 fps=60.1 p50ms=16.7 p95ms=16.9 seconds=3.00 importSeconds=0.01 bodies=1 smallModel=1`；设备报告在 `build/ipad-device/35EBD68B-1524-429A-B1AE-ED10F60EBE59/`。
- 模拟器套件（`build/m18-ipad-simulator-test.log`）：`PASS frameRate frames=180 fps=59.7 p50ms=16.7 p95ms=18.5 seconds=3.00 importSeconds=0.10 bodies=1 smallModel=1`；samples 在 `build/ipad-samples/4CECABB8-A4FE-46C3-A680-18A3598A4F8F`。
- 同一套件同时通过 kernel、pick、reopen、fileDelivery、generalModeling、crashResume、undoDepth、frameRate、stepImport、ui-flow、STL/STEP 独立回读；主机 CTest **35/35**、interaction **7/7**。

## 尚未完成 / 边界

- **不是完整 Q02**：没有约 10 万三角面的模型、没有连续 60 秒、没有真实 1 指触摸事件或 Apple Pencil 输入；相机由合成 SwiftUI 状态驱动。没有采集 GPU 时间、掉帧/卡顿原因、CPU 占用或温度。
- **Q01**（Pencil 笔迹到可见反馈的端到端输入延迟）没有测；本探针只测渲染帧间隔。
- **Q03**（12 实体/约 12 万面旋转内存）、**Q04**（30 分钟编辑内存/稳定性）、**Q05**（冷启动/冷开工程 ≤3 s）、**Q06**（100 MB 工程打开）均未测；`importSeconds` 仅是小 STEP 导入耗时。
- 仍缺真人 A/B 建模、系统 Files picker/确认框人工操作、写盘中途强杀、30 分钟长稳与 Android 真实工程编辑范围。
