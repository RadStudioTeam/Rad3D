# Q02 首轮内部延迟探针：笔迹跟踪、识别与草图提交的 CPU 路径

2026-12-22 · [帧率探针](ipad-frame-rate.md) · [10 万面探针](ipad-frame-rate-large.md) · [移动端交付计划](../07-mobile-delivery-plan.md) · [当前状态](../../STATUS.md)

## 结论

新增 `--verify-input-latency`，在真机（iPad Air 11-inch (M4)）上对 100 条合成笔迹（50 条带轻微抖动的直线、50 条弧线，每条 60 个屏幕坐标采样）执行与草图 UI 相同的共享 CPU 路径：

```text
PASS inputLatency strokes=100 previewSamples=6000 updateP50ms=0.01 updateP95ms=0.01 recognizeP50ms=0.01 recognizeP95ms=0.01 commitP50ms=0.11 commitP95ms=0.17 feedbackTargetMs=30 previewTargetMs=50 cutMeasured=0 syntheticOnly=1
```

- `PencilArcTracker.update`（逐采样实时预览路径，6,000 次）：P50 **0.01 ms**、P95 **0.01 ms**；
- `PencilStroke.recognize`（抬笔识别，100 次）：P50 **0.01 ms**、P95 **0.01 ms**；
- `PlateSession.applySketch(.put(...))`（共享核心提交 + 快照，100 次）：P50 **0.11 ms**、P95 **0.17 ms**。

**这不是 Q02 验收**。它只测共享 CPU 计算/提交路径，测量不含：UITouch/Apple Pencil 事件投递、UIKit 手势、SwiftUI 状态更新、`SketchPad.draw`/Core Animation 合成到屏幕、真实设备的 120 Hz 扫描节拍、触摸悬停/手掌误触。它也没有测“切孔可见 ≤300 ms”，没有 100 次实际 UI 输入或人工手感。因此只能说明：**共享笔迹识别与草图提交本身不是当前可测的毫秒级瓶颈**；端到端 Q02 仍需在真实 UI 与真实触笔上测量。

## 实现

- [Rad3DApp.swift](../../apps/ipad/Rad3D/Rad3DApp.swift)：`--verify-input-latency` → `inputLatencySelfCheck(run)`；使用 `PencilArcTracker`、`PencilStroke.recognize`、`Draft.addSegment` 与 `PlateSession.applySketch(.put(...))`；不修改正式工程（`.tests` 隔离）；报告 `input-latency-<run>.txt`。
- 报告明确输出 `cutMeasured=0 syntheticOnly=1`，不把内部数字当成输入到屏幕的延迟。
- 尚未做成脚本/日常套件入口；本轮用已安装的 Debug 设备构建手动启动。

## 证据

- 真机报告：`build/ipad-input-latency/009562F0-0483-4845-9F19-75C7B1874059/input-latency.txt`；构建日志 `build/m24-q02-device-build.log`。
- 启动：`xcrun devicectl device process launch --device <UDID> --terminate-existing --environment-variables '{"RAD3D_RUN_ID":"<run>"}' org.rad3d.ipad --verify-input-latency`。
- 主机 macOS CTest **35/35**、interaction **7/7**（未改 C++ 几何/识别代码）。

## 尚未完成

- 真实 Apple Pencil 的触摸到可见反馈 P95 ≤30 ms、预览 P95 ≤50 ms、切孔可见 P95 ≤300 ms（各至少 100 次），需要真实 UI 计时/人工复测；当前探针不涵盖这些。
- 真实触笔、掌触、悬停、导航中断、左右手与 PencilOnly 模式的人工验证；Q01 真实手指旋转、Q04 真实混合长稳、Q05 离线/主题/读屏、Q06 10 人测试。
- 异构 CAD 内核回读与 Android 真实工程编辑范围。
