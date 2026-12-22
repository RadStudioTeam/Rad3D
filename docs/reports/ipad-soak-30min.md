# Q04 首轮：30 分钟连续编辑长稳（真机）

2026-12-22 · [内存探针](ipad-memory-12.md) · [内存归因诊断](ipad-soak-diagnostic.md) · [视口复用对照](ipad-viewport-reuse.md) · [通用建模 C](ipad-general-modeling-c.md) · [撤销深度](ipad-undo-depth.md) · [移动端交付计划](../07-mobile-delivery-plan.md) · [当前状态](../../STATUS.md)

## 结论

在 iPad Air 11-inch (M4) 真机上运行 `--verify-soak`，前台持续编辑 **30 分钟**（1804.2 秒），场景为 12 个独立板件（12 × 524 面 ≈ 6288 面），每约 2 秒在 body 1 顶面做一次真实的 `pushPull +1/-1`（通过 `runModel` → OCCT → `revision` 提交 → `.recovery` 检查点），期间禁用自动锁屏、每 30 秒采样 `resident_size`。

```text
PASS soak seconds=1804.2 edits=881 volume=99612.704 residentBaselineMB=113.7 residentPeakMB=149.7 residentEndMB=149.7 maxAutoSaveSeconds=0.093 autoSaveUnder5=1 undo30=1 redo30=1 bodies=12 smallMeshes=1
```

- **无崩溃**：881 次真实编辑全部成功，无失败/超时；应用保持前台。
- **自动保存**：每次编辑的 `runModel` 会话计时（含 OCCT + 检查点写入）最大 **0.093 s**，全部 <5 s；`autoSaveUnder5=1`。
- **最近 30 次撤销/重做**：长稳结束后对最后 30 次操作连续 Undo、再连续 Redo，全部成功且最终体积回到 `99612.704 mm³`；`undo30=1 redo30=1`。
- **内存曲线**：基线 **113.7 MB** → 峰值/结束 **149.7 MB**，30 分钟 **+36.0 MB**。进度采样显示它从 31 秒的 112.5 MB 逐步上升到 1779 秒的 149.6 MB，并未出现明显平台；因此**不能宣称“内存不增长”或排除泄漏**。后续 5 分钟[诊断](ipad-soak-diagnostic.md)显示 `historySteps` 在 50 步封顶、`historyBytes` 仅 9,450,100 字节（约 9.0 MiB），而 `phys_footprint` 在历史填充期间峰 +29.8 MB 后回落；历史快照大小不足以解释 30 分钟的 +36 MB resident，仍需 30 分钟带诊断复跑与 Instruments 归因；随后[视口复用](ipad-viewport-reuse.md)的 5 分钟真机对照显示 phys_footprint 峰值不再高于基线、结束 193.0 MB，但 resident 仍 +8.1 MB/5min，不能称内存已稳定。

**判定**：按计划 Q04 的三项自动可测条件（30 分钟无崩溃、可撤销最近 30 次、前台提交后 5 秒内自动保存并通过 C），本轮合成路径达成；但它**不是**完整 Q04 人工签收：没有真实触笔/触摸，没有 30 万/12 万三角面大装配，没有后台挂起/系统强杀，没有 30 分钟手绘/混合特征操作；内存增长是待跟进风险，不是已解决的结论。

## 实现

- [Rad3DApp.swift](../../apps/ipad/Rad3D/Rad3DApp.swift)：`soakSelfCheck(run)`；读 `RAD3D_SOAK_SECONDS`（默认 1800，本次脚本传 1800）；导入英寸板 + 11 次真实 copy 建 12 实体；每约 2 秒在 body 1 顶面推拉 ±1，断言开/关时总体积分别为 `98322.384` 或 `99612.704`；每 30 秒写 `soak-progress-<run>.txt`；结束时做 30 Undo + 30 Redo；报告 `soak-<run>.txt`。长稳期间 `UIApplication.shared.isIdleTimerDisabled = true`，结束/失败恢复原值。
- [test-ipad-soak.sh](../../scripts/test-ipad-soak.sh)：接受 `DEVICE_UDID TEAM [SECONDS]`，重建/安装 Debug 应用、传 `RAD3D_SOAK_SECONDS` 启动、每 30 秒通过 `devicectl copy from` 拉取进度，直到拿到最终报告；输出报告路径。
- 该脚本**不**接入日常 `test-ipad-device.sh`（日常套件保持快速）；Q04 单独运行并保留日志/进度/报告。

## 证据

- 运行命令：`./scripts/test-ipad-soak.sh <UDID> <TEAM> 1800`。
- 结果：`PASS soak seconds=1804.2 edits=881 volume=99612.704 residentBaselineMB=113.7 residentPeakMB=149.7 residentEndMB=149.7 maxAutoSaveSeconds=0.093 autoSaveUnder5=1 undo30=1 redo30=1 bodies=12 smallMeshes=1`
- 保存位置：`build/ipad-soak/811A553A-AD2B-467B-8FA9-CCA127E098BD/soak.txt` 与 `soak-progress.txt`；完整脚本日志 `build/m19-ipad-soak-run.log`。
- 同一份应用（同一 commit 的 Debug 构建）的日常套件此前已通过 `35EBD68B…`（kernel、pick、reopen、fileDelivery、generalModeling、crashResume、undoDepth、frameRate、startupProbe、memoryProbe、stepImport、ui-flow、STL/STEP 独立回读）。

## 复用后完整 30 分钟（带诊断）

视口复用后再次完成 1800 秒真机长稳（`5C8B89C0…`）：

```text
PASS soak seconds=1804.3 edits=881 volume=99612.704 residentBaselineMB=112.5 residentPeakMB=149.3 residentEndMB=149.3 physFootprintBaselineMB=253.7 physFootprintPeakMB=253.7 physFootprintEndMB=198.2 historyBaselineSteps=12 historyEndSteps=50 historyEndBytes=9450100 maxAutoSaveSeconds=0.104 autoSaveUnder5=1 undo30=1 redo30=1 bodies=12 smallMeshes=1
```

881 次编辑无崩溃、autoSave 最大 0.104 s、30 Undo/30 Redo 通过；resident 112.5→149.3 MB（+36.8 MB），与复用前 +36.0 MB 几乎相同；phys_footprint 基线/峰值 253.7 MB、结束 198.2 MB（低于基线）；history 50 步/9.45 MB 封顶。详细对照见 [视口复用报告](ipad-viewport-reuse.md)。结论仍是：**resident 慢增长未消除、不能宣称无泄漏；物理足迹本次未持续超基线；需 Instruments 归因**。此前真机 949 秒锁屏与模拟器 1213 秒超时是未完成尝试，不能替代本结果。

## 尚未完成 / 下一步

- 复用后完整 30 分钟已完成（`5C8B89C0…`）；此前两次中断（真机 949 秒锁屏、模拟器 1213 秒 `waitForIdle` 超时）的原因/模拟器长跑稳定性仍待查，见 [视口复用报告](ipad-viewport-reuse.md)。
- 为内存增长做归因：记录 `historyBytes`/`historySteps`、Malloc/VM、GPU 资源与 `SceneMesh` 生命周期；观察是否随 50 步历史预算达到平台，必要时降低历史预算或修缓存/保留环。
- 更贴近真实使用的 30 分钟：真实 Apple Pencil/手指操作、草图/约束/特征混合、多次撤销/重做、切换工程、后台挂起与恢复、系统强杀；真实 12 万面大装配。
- Q01 10 万面/60 秒、Q02 输入反馈、Q05 离线/无上传/无笔/主题/读屏、Q06 10 人可用性测试与 Android 真实工程编辑范围。
