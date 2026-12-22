# 通用建模 C：过大圆角拒绝、自动保存与恢复副本自动验收

2026-12-22 · [通用建模 A](ipad-general-modeling-a.md) · [移动端交付计划](../07-mobile-delivery-plan.md) · [iPad 计划](../05-ipad-plan.md) · [当前状态](../../STATUS.md)

## 范围

在 `--verify-general-modeling` 的通用 A 路径（空白草图→矩形→拉伸→顶面圆→贯穿→四边圆角→测量→撤销重做→保存重开→STEP/STL）之后，追加 C 的首轮自动检查：

1. **过大圆角拒绝**：对 A 的四条竖边再提交 `fillet amount=100`，要求核心返回错误、`committed` 的 revision、特征数和体积都不变，不产生部分修改。
2. **有效修改与自动保存**：在 A 上通过共享 `pushPull` 把顶面 +1 mm（6→7 mm，体积应为 `expected × 7/6 ≈ 27396.141623 mm³`），从 `runModel` 开始到 `checkpoint()` 完成计时，要求 < 5 秒。
3. **恢复副本**：取 `session.snapshots()` 中最新的 `.recovery` 副本，用全新的 `PlateSession().load` 打开，确认仍为 7 mm 实体；从恢复会话再导出一个非空 STEP 文件。

`--verify-general-modeling` 现在输出：

```text
PASS generalModeling freeBlank=1 extrude=1 faceSketch=1 through=1 fillet=1 measureThickness=1 measureDiameter=1 undoRedo=1 saveReopen=1 step=1 stl=1 invalidFillet=1 historyUnchanged=1 autoSave=1 recovered=1 cExport=1 autoSaveSeconds=0.041 volume=23482.407105255377
```

`autoSaveSeconds` 是本次小模型从开始提交到检查点副本写完的实测值（iPad Air 11-inch (M4) 真机 0.041 秒，模拟器 0.043 秒）；它不是多设备/大模型/存储压力下的 P95，也不是 Q02 的预览或 Q04 的 30 分钟记录。

## 实现

- [Rad3DApp.swift](../../apps/ipad/Rad3D/Rad3DApp.swift) `generalModelingSelfCheck`：在 A 的保存/重开/导出后：
  - 用 `ModelEdit(op: .fillet, body: body, amount: 100, data: edgeIDs)` 走 `runModel`，断言 `failure != nil` 且 `committed.revision`、`committed.items.count`、`committed.volume` 与操作前一致；
  - 用 `ModelEdit(op: .pushPull, ... amount: 1)` 做有效修改；`runModel` 成功后其内部 `await checkpoint()` 写 `.recovery`，计时包含该路径；
  - `session.snapshots().first` → 新 `PlateSession().load` → 体积检查 → 导出恢复 STEP。
- 同一入口由 `test-ipad.sh` 与 `test-ipad-device.sh` 运行；报告写 `tmp/general-modeling-<run>.txt`。

**术语边界**：这里的“过大圆角”是核心拒绝一次无效提交（`failure` + 原状态不变），不是人工点击“取消”正在运行的预览；自动保存是 `runModel` 成功后的 5 秒内首次检查点，不是实际强杀应用进程后的重启；`recovered` 是用新会话读取磁盘上的 `.recovery`，没有在真机上执行系统级 force quit。真实 30 分钟连续编辑、最近 30 次撤销、磁盘满/后台中断、真实强退仍待人工或后续自动注入。

## 验证

- `./scripts/test-ipad.sh`：iPad 模拟器 Release 完整套件通过，`autoSaveSeconds=0.043`。
- `./scripts/test-ipad-device.sh <UDID> <TEAM>`：iPad Air 11-inch (M4)、iPadOS 27.2.1 (24B156)，Debug 重建/安装后 kernel、pick（`navigation=true`）、reopen、fileDelivery、generalModeling（含 C 标记）、stepImport、ui-flow 全部通过，`autoSaveSeconds=0.041`；报告在 `build/ipad-device/6B169F59-B9FE-4992-BF8F-A0BC23CD73BE/`。

## 未完成 / 下一步

- 在真实 UI 里触发过大圆角并点「取消」，检查预览与历史；重新打开被系统强杀后的真实 `.recovery`；连续 30 分钟、至少 30 次撤销；满盘/后台挂起/文件 provider 延迟下的自动保存。
- 真实文件选择器人工验收、多实体/第三方 STEP、独立 CAD/切片器回读；B 首轮自动路径见 [B 报告](ipad-step-import-b.md)。
- 人工 Apple Pencil、帧率/内存/发热、Android 真实工程读取与实体触笔。
