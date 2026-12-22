# 启动/打开性能预探针：应用初始化、打开通用工程与小模型时间（非 Q05/Q06）

2026-12-22 · [帧率探针](ipad-frame-rate.md) · [移动端交付计划](../07-mobile-delivery-plan.md) · [iPad 计划](../05-ipad-plan.md) · [当前状态](../../STATUS.md)

## 结论

新增 `--verify-startup-probe`：在一个**新应用进程**中，测量从 `Rad3DApp.init` 到通用工程已打开并验证完成的耗时，以及随后 `PlateSession.load` 单独打开同一工程的耗时。

真机（iPad Air 11-inch (M4)）输出：

```text
PASS startupProbe appInitSeconds=0.16 openSeconds=0.017 volume=23482.407105 project=通用建模A-35EBD68B.rad3d smallProject=1
```

模拟器（Release）输出：

```text
PASS startupProbe appInitSeconds=0.71 openSeconds=0.103 volume=23482.407105 project=通用建模A-4CECABB8.rad3d smallProject=1
```

- 真机：从 App.init 到打开并验证通用 A 工程 **0.16 s**；单独 `session.load` **0.017 s**。
- 模拟器：**0.71 s** / **0.103 s**。
- 工程是通用 A 自动路径保存的小工程（1 实体、23482.407105 mm³），不是 100 MB 工程。

**这不是 Q05/Q06 验收**（计划中 Q05 是离线/无上传/无笔/主题/读屏，Q06 是 10 人可用性测试；本探针也不是正式的启动性能签收）：

- 计时从 `Rad3DApp.init` 开始，不含进程创建/dyld 加载之前的系统时间，也不含首帧呈现；它包含 app 启动任务、项目列表加载与测试探针自身。
- 模拟器在一次“重新安装后的首次运行”中单独测到 `appInitSeconds=3.11`，本次完整套件中为 0.71 s；说明冷启动有波动，不能用一条样本宣称稳定 ≤3 s。
- 没有 100 MB 工程（100 MB 工程打开未测）；没有冷启动保存的 UI 首帧时间；没有多工程/大量恢复副本目录时的启动。
- 真机数据只来自这一台 iPad Air 11-inch (M4)；没有其他 iPad 型号。

## 实现

- [Rad3DApp.swift](../../apps/ipad/Rad3D/Rad3DApp.swift)：测试构建内 `rad3dProcessStamp`（`App.init` 强制初始化），`startupProbeSelfCheck` 从 `.tests/<run>` 找到 `通用建模A-*.rad3d`，用新 `PlateSession.load` 打开并验证 1 实体/体积；报告 `startup-probe-<run>.txt`。
- [test-ipad.sh](../../scripts/test-ipad.sh) 在 frameRate 之后以新进程运行 `--verify-startup-probe`；[test-ipad-device.sh](../../scripts/test-ipad-device.sh) 用 `launch_test startup-probe` / `read_report startup-probe`。
- 同一套件仍运行 generalModeling、crashResume、undoDepth、frameRate、stepImport、ui-flow、STL/STEP 独立回读。

## 证据

- 真机套件（`build/m18-ipad-device-run.log`）：报告在 `build/ipad-device/35EBD68B-1524-429A-B1AE-ED10F60EBE59/`。
- 模拟器套件（`build/m18-ipad-simulator-test.log`）：samples 在 `build/ipad-samples/4CECABB8-A4FE-46C3-A680-18A3598A4F8F`。
- 主机 CTest **35/35**、interaction **7/7**；未改 C++。

## 尚未完成 / 边界

- Q05 需要多次**真正冷启动**（重启设备/清后台/重装后）的 P50/P95 和 UI 首帧时间；当前只是首轮单样本。
- 100 MB/大装配工程打开未测；当前只测到小工程。
- 仍未完成：真实 Apple Pencil/触摸人工 A/B、系统 Files picker/确认框人工操作、写盘中途强杀、30 分钟长稳、Q01–Q06 其余项、异构 CAD 内核与 Android 真实工程编辑范围。
