# iPad 本地工程管理首轮（R01 复制/重命名/回收站）

2026-12-22 · [执行计划](../engineering/plan.md) · [文件交付首轮](ipad-file-delivery.md) · [iPad 计划](../guides/ipad.md) · [当前状态](../../STATUS.md)

## 范围

本轮继续「iPad 可独立完成真实建模与文件交付」里程碑，补 R01 本地工程管理的文件级操作：

- 复制：生成 `名称-副本.rad3d`，同名已存在时 `-副本2`…；原件不改，副本可独立打开。
- 重命名：只改当前应用 Projects 内的 `.rad3d` 文件名；目标名已存在时拒绝并提示，不覆盖；当前打开的工程重命名后切换新路径，标题随之更新。
- 移入回收站：将工程移入 `Projects/.trash`，不再出现在「打开本地工程」；回收站保留可恢复。当前打开的工程有未保存修改时拒绝移入并提示先保存；无修改时移入后新建空工程。回收站内同名自动 `-2`…。
- 恢复：从「文件 → 回收站」移回 `Projects`；若已有同名活动工程则 `-已恢复2`…，不覆盖。
- 文件菜单的「打开本地工程」改为每个工程的子菜单：打开 / 复制 / 重命名… / 移入回收站；有回收站内容时显示「回收站 → 恢复 …」。

**没有人工点击这些新菜单**：重命名 alert、回收站确认、子菜单、空名/同名/脏状态提示的触屏操作尚未验收。自动夹具验证的是背后的文件操作和 URL 关联。

## 实现

| 位置 | 行为 |
|---|---|
| [Rad3DApp.swift:177](../../apps/ipad/Rad3D/App/Rad3DApp.swift#L177) `trashDirectory` / `trashedProjects` | `.trash` 隐藏目录；只列 `.rad3d`；按名称排序 |
| [Rad3DApp.swift:270](../../apps/ipad/Rad3D/App/Rad3DApp.swift#L270) `copyProject(_:)` | 复制到唯一 `-副本N` 名称；不改源文件 |
| [Rad3DApp.swift:289](../../apps/ipad/Rad3D/App/Rad3DApp.swift#L289) `renameProject(_:to:)` | 校验名称；同路径 no-op；已存在目标拒绝；移动到新文件名 |
| [Rad3DApp.swift:306](../../apps/ipad/Rad3D/App/Rad3DApp.swift#L306) `moveProjectToTrash(_:)` / `restoreProject(_:)` | 移入/移出 `.trash`；不覆盖重名，分别 `-N`/`-已恢复N` |
| [Rad3DApp.swift:208](../../apps/ipad/Rad3D/App/Rad3DApp.swift#L208) `projectStem` | 清洗非法字符，并按 180 UTF-8 字节截断，避免中文长名超过文件名上限 |
| `ContentView` `copyProject` / `beginRenameProject` / `commitProjectRename` / `beginTrashProject` / `commitTrashProject` / `restoreProject` | 菜单动作、当前文件关联更新、脏状态保护、列表刷新和错误提示 |
| [Rad3DApp.swift:1288](../../apps/ipad/Rad3D/App/Rad3DApp.swift#L1288) 附近 `fileMenu` | 工程子菜单、回收站菜单、重命名/回收站 alert |
| [Rad3DApp.swift:884](../../apps/ipad/Rad3D/App/Rad3DApp.swift#L884) `verifyFileDelivery()` | 增加 copy、rename、trash、restore、长中文名检查 |

## 自动夹具

`verifyFileDelivery` 在原有文件交付/失败注入之外新增：

- `copy=1`：复制当前 A 工程；原件仍在，副本可被新 bridge 打开且体积为 23482.407105 mm³。
- `rename=1`：重命名副本；旧路径消失、新路径可读回；用已存在的活动工程同名重命名被拒，原副本仍存在。
- `trash=1`：移入回收站；活动列表不再包含，回收站列表包含；旧路径消失。
- `restore=1`：恢复后活动列表包含、回收站列表清空、几何仍可读回。
- 长中文名：100 个汉字的名称经清洗/UTF-8 截断后导出与导入成功，文件名 ≤ 220 字节。

输出：

```text
PASS fileDelivery export=1 readback=1 import=1 collision=1 copy=1 rename=1 trash=1 restore=1 invalid=1 overwrite=1 stale=1 readonly=1 recovery=1 step=1 stl=1
```

## 验证

- `./scripts/test-ipad.sh`：iPad 模拟器 Release 完整套件通过（kernel、pick、reopen、fileDelivery、ui-flow）。
- `./scripts/test-ipad-device.sh <UDID> <TEAM>`：iPad Air 11-inch (M4)、iPadOS 27.2.1 (24B156)，Debug 重建/安装后 kernel、pick、reopen、fileDelivery、ui-flow 全部通过；最新报告在 `build/ipad-device/B6EBA169-881C-4B72-B9D7-C103167EA6AC/`。
- 真机故障记录：第一次真机运行在 `FAIL delivery project trash` 失败，而模拟器通过。原因是 iOS 真机 URL 的 `/var` 与 `/private/var` 表现不一致，回收站列表项的 URL 与 `moveProjectToTrash` 返回值做直接 `contains` 比较失败。增加 `sameFilePath`（`standardizedFileURL.resolvingSymlinksInPath`）用于工程比较、重命名同路径判断、当前文件判断和夹具；重跑模拟器与真机通过。这说明真机文件路径比较必须按真实路径处理，不能依赖 URL 字面相等。

## 未完成

- 人工触屏验收：子菜单、重命名输入/取消/非法名/同名提示、回收站确认、关闭当前工程后新建、恢复后的选择和高亮。
- 空回收站/永久删除、撤销一次误删、工程页缩略图/最近项目、外部「文件」文件的重命名（导入后在应用库内可重命名，外部原件不改）。
- 当前打开工程重命名后继续建模并保存的完整 UI 流程尚未自动化；夹具只验证了重命名文件的打开与几何。
- B/C 任务、独立 CAD/切片器回读、真实磁盘满/后台中断、性能与 Android 相关范围仍未完成，见 [执行计划](../engineering/plan.md)。
