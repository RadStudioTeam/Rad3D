# C 跨进程恢复：新应用进程读取 `.recovery` 并导出通用建模状态

2026-12-22 · [通用建模 C 首轮](ipad-general-modeling-c.md) · [通用建模 A](ipad-general-modeling-a.md) · [移动端交付计划](../07-mobile-delivery-plan.md) · [当前状态](../../STATUS.md)

## 结论

在 C 首轮（同进程内用新 `PlateSession` 读取 `.recovery`）之后，新增 `--verify-crash-resume`：

1. `--verify-general-modeling` 正常执行到 pushpull +1 mm（6 → 7 mm）并写出 `.recovery` 检查点，然后结束本次应用进程。
2. 测试脚本以**新的应用进程**启动 `--verify-crash-resume`（模拟器 `simctl launch --terminate-running-process`；真机 `devicectl device process launch --terminate-existing`）。
3. 新进程通过 `session.snapshots()` 找到磁盘上最新的 `.recovery`，调用 `loadProject(recovery)` —— 与「文件 → 恢复副本」菜单相同的加载路径。
4. 断言：1 个实体、体积 **27396.14162279794 mm³**（`23482.407105255377 × 7/6`）、`file == nil`、无活动草图；再把恢复状态导出为 STEP 并用新会话读回，仍为 1 个同体积实体。

输出：

```text
PASS crashResume recovered=1 volume=27396.14162279794 export=1
```

## 实现

- [Rad3DApp.swift](../../apps/ipad/Rad3D/Rad3DApp.swift)：`recoveryResumeSelfCheck(run)` 与 `writeCrashResumeReport`；`--verify-crash-resume` 启动分支；该模式也使用 `.tests/<run>` 隔离目录（`directory()` 条件）。
- [test-ipad.sh](../../scripts/test-ipad.sh)：在 generalModeling 成功后终止并重启应用进程，再运行 `--verify-crash-resume`，检查 `PASS crashResume ` 前缀；随后才运行 stepImport 和 ui-flow。
- [test-ipad-device.sh](../../scripts/test-ipad-device.sh)：在 general-modeling 之后用 `launch_test crash-resume`（`--terminate-existing` 新进程）并 `read_report crash-resume 'PASS crashResume '`。

## 验证

- `./scripts/test-ipad.sh`：iPad 模拟器 Release 全套通过；`PASS crashResume recovered=1 volume=27396.14162279794 export=1`；samples 在 `build/ipad-samples/4CECABB8-A4FE-46C3-A680-18A3598A4F8F`。
- `./scripts/test-ipad-device.sh <UDID> <TEAM>`：iPad Air 11-inch (M4)、iPadOS 27.2.1 (24B156)，Debug 重建/安装后 kernel、pick、reopen、fileDelivery、generalModeling、**crashResume**、stepImport、ui-flow 全部通过；报告在 `build/ipad-device/35EBD68B-1524-429A-B1AE-ED10F60EBE59/`。
- 同轮 `geometry.step_import` 仍通过，macOS CTest **35/35**；`interaction` CTest **7/7**。

## 尚未完成 / 边界

- 这是**正常检查点后重新启动新进程**：`--verify-general-modeling` 是正常退出流程，脚本再以 terminate-existing 启动新进程；不是写盘中途 `kill -9`、系统因内存压力杀进程、锁屏/后台挂起或电量中断。没有验证写到一半的 `.rad3d` 原子替换/备份回退在真机异常断电时的行为。
- 没有人工点击「恢复副本」菜单；`loadProject(recovery)` 与菜单加载是同一函数，但菜单 UI 本身未点。
- 没有覆盖 30 分钟连续编辑、最近 30 次撤销/重做、满盘/只读目标（文件交付夹具覆盖只读目录）、后台恢复、多文件 provider 延迟。
