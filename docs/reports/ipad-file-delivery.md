# iPad 文件交付首轮：系统「文件」工程副本与失败注入

2026-12-22 · [执行计划](../engineering/plan.md) · [iPad 计划](../guides/ipad.md) · [真机验收](ipad-m4-device-acceptance.md) · [当前状态](../../STATUS.md)

## 范围

本轮对应 [执行计划](../engineering/plan.md) 的「iPad 可独立完成真实建模与文件交付」里程碑，先补 I4 文件交付中可由代码与自动夹具验证的部分：

1. 「文件 → 另存到「文件」…」：把当前已提交工程写成独立临时 `.rad3d` 副本，再交给系统 `UIDocumentPicker` 导出；不改变当前工程的文件关联、不把预览写入工程。取消/失败时删除临时副本。
2. 「文件 → 从「文件」导入工程…」：通过 SwiftUI `fileImporter` 选择 `.rad3d`，校验能由共享核心打开后复制到应用 `Projects`，同名自动生成 `-导入2` 等不覆盖副本，再打开；原件不改。导入前若有未保存修改，沿用「放弃未保存的更改？」确认。
3. `--verify-file-delivery` 自动夹具：用同一份快照/导入/保存代码检查导出、回读、冲突、非法文件、覆盖保护、过期 revision、只读目标、恢复副本和 STEP/STL 文件生成。它已并入 `test-ipad.sh` 和 `test-ipad-device.sh`。

**没有人工操作系统文件选择器**：`.rad3d` 导出 picker、导入 picker 的可见交互、取消路径、iCloud/第三方文件 provider、键盘输入文件名、中文/长文件名和权限拒绝仍需人在 iPad 上走一遍。自动夹具验证的是 picker 背后同一套快照/导入/校验/保护逻辑，不等价于系统 UI 人工验收。

## 代码

| 位置 | 行为 |
|---|---|
| [Rad3DApp.swift:230](../../apps/ipad/Rad3D/App/Rad3DApp.swift#L230) `exportProjectCopy(named:)` | 在独立临时目录写 `.rad3d`；失败清理目录；返回 URL 供 `ExportPicker` 导出 |
| [Rad3DApp.swift:247](../../apps/ipad/Rad3D/App/Rad3DApp.swift#L247) `importProject(from:)` | 取得 security-scoped 访问；只接受 `.rad3d`；先用新 bridge 打开校验；复制到 `Projects`；文件名冲突用 `-导入N`；不改源文件 |
| [Rad3DApp.swift:1203](../../apps/ipad/Rad3D/App/Rad3DApp.swift#L1203) `ContentView.importProject(_:)` | 导入期间显示进度；有未保存修改时进入既有放弃确认；无修改则直接加载 |
| [Rad3DApp.swift:1324](../../apps/ipad/Rad3D/App/Rad3DApp.swift#L1324) / [:1331](../../apps/ipad/Rad3D/App/Rad3DApp.swift#L1331) | 文件菜单新增「另存到「文件」…」和「从「文件」导入工程…」 |
| [Rad3DApp.swift:1366](../../apps/ipad/Rad3D/App/Rad3DApp.swift#L1366) | `fileImporter` 使用 `.item` 便于选 `.rad3d`；返回后做扩展名与核心校验 |
| [Rad3DApp.swift:884](../../apps/ipad/Rad3D/App/Rad3DApp.swift#L884) `verifyFileDelivery()` | 自动夹具；不打开系统 picker |
| [Rad3DApp.swift:2805](../../apps/ipad/Rad3D/App/Rad3DApp.swift#L2805) | `--verify-file-delivery` 启动验证入口，写 `tmp/file-delivery-<run>.txt` |
| [test-ipad.sh](../../scripts/test-ipad.sh) / [test-ipad-device.sh](../../scripts/test-ipad-device.sh) | 在原有 kernel/pick/reopen/ui-flow 之间增量运行文件交付夹具 |

原有「保存 / 另存为…」仍写入应用内 `Projects`，打开本地工程/恢复副本不受影响。另存到「文件」是**副本导出**，不会把当前编辑切换到外部副本；从「文件」导入是**复制进应用库**，后续编辑不直接写外部原件。这样保持既有「应用可写目录内编辑、导出临时文件并校验后再交给系统选择器」的规则。

## 自动夹具覆盖

`PASS fileDelivery export=1 readback=1 import=1 collision=1 invalid=1 overwrite=1 stale=1 readonly=1 recovery=1 step=1 stl=1`

> 后续 R01 项目管理层已在该夹具追加 `copy=1 rename=1 trash=1 restore=1` 与长中文文件名检查；当前完整输出见 [iPad 本地工程管理首轮](ipad-project-management.md)。

| 标记 | 检查 |
|---|---|
| export | 当前 A 样件（80×50×6，Ø10 通孔，R3）写出独立临时副本且与本地文件不同目录 |
| readback | 新 bridge 打开外部副本，stage=3、1 实体、体积 23482.407105 mm³ |
| import | 从外部副本导入，应用 Projects 可读回同一几何 |
| collision | 连续导入同一名称生成不同文件，不覆盖已存在工程 |
| invalid | 非 `.rad3d`/坏文件在复制前被拒，Projects 文件数不变 |
| overwrite | 对已存在文件以 create=true 保存失败，原文件字节不变 |
| stale | 过期 disk revision 保存失败，原文件字节不变 |
| readonly | 只读目录保存抛出错误、没有假成功；目录/权限测试后清理 |
| recovery | `checkpoint` 生成恢复副本，用新会话打开仍为 A 样件 |
| step/stl | 通过同一导出入口生成非空 STEP/STL 文件（回读验证仍在 `verifyKernel`/`verifyReopen`） |

## 验证结果（2026-12-22）

- `./scripts/test-ipad.sh`：iPad 模拟器 Release 完整套件通过；R01 增量后的完整输出：
  `PASS fileDelivery export=1 readback=1 import=1 collision=1 copy=1 rename=1 trash=1 restore=1 invalid=1 overwrite=1 stale=1 readonly=1 recovery=1 step=1 stl=1`
- `./scripts/test-ipad-device.sh <UDID> <TEAM>`：iPad Air 11-inch (M4)，iPadOS 27.2.1 (24B156)，Debug iphoneos 重新构建、安装后，kernel、pick、reopen、**file-delivery**、ui-flow 全部通过；最新报告在 `build/ipad-device/B6EBA169-881C-4B72-B9D7-C103167EA6AC/`（首轮文件交付报告在 `43DDF728-...`）。`file-delivery.txt` 含 R01 增量后的同一行 PASS。
- 既有完整套件（含 M3/M4 共享交互、`pushPull=ok`、`projection=true`）继续通过；本轮没有修改共享 C++ 数学。
- iPhoneOS Release 编译随本轮 Debug 真机构建之外的 Release 目标未单独改动；Debug 真机编译通过。

## 仍未完成 / 下一步

- **系统 picker 人工验收**：在模拟器/真机实际点击两个新菜单、选 Files 位置、取消、选已有同名文件、导入后继续建模、导出后从 Files 重开 `.rad3d`，以及中文/长文件名、iCloud/本地/第三方位置、权限拒绝。
- **真实失败场景**：本轮用只读目录模拟写入失败；没有覆盖真实磁盘满、后台挂起、app 被杀、写入中拔电源、文件 provider 延迟或取消。
- **独立工具回读**：仍只有核心在应用内回读 STEP/STL，独立 CAD/切片器复核未在本轮重做。
- **R01 项目管理其余部分**：工程复制/重命名/回收站/恢复已在本轮之后的增量加入（见 [工程管理首轮](ipad-project-management.md)）；空回收站/永久删除、项目页缩略图、导入前冲突提示和人工菜单操作仍待实现。
- **B 任务（英寸 STEP 导入、切槽、隐藏原件、仅导出新体）与 C 的 30 分钟长稳/Q 指标**不在本轮范围，仍见 [执行计划](../engineering/plan.md)。
- 人工 Apple Pencil、Android 实体触笔和性能分位数仍未验证。
