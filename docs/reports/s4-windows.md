# S4 自动保存、恢复与项目列表 · Windows 验证报告

日期：2026-12-21 · 版本：Rad3D 0.0.5 · 平台：Windows x64 Release

[开发计划](../04-development-plan.md) · [S3 验证报告](s3-windows.md) · [产品需求 R01/R14/Q04/样件 C](../01-product.md)

## 环境与复现

- MSVC 14.44（VS 2022 Build Tools 17.14）、CMake 3.31.6-msvc6、OpenCASCADE 8.0.2（项目内 `.deps/occt`）。
- 配置：`cmake --preset windows-x64`（含 `RAD3D_VIEWER_TEST` 时包含原生隐藏视口测试）。
- 构建：`cmake --build --preset windows-release`，`rad3d_core`、`rad3d_verify`、`Rad3D` 全部 Release 通过且无编译警告。
- 全量：`ctest --preset windows-release` → **15/15 通过，35.45 秒**，日志见 [ctest-0.0.5.txt](../../build/windows-x64/ctest-0.0.5.txt)。
- 主程序：`build/windows-x64/app/0.0.5/Release/Rad3D.exe`，经 [Rad3D.cmd](../../Rad3D.cmd) 启动；标题为“未命名 — Rad3D 0.0.5 · 草图与实体建模”，启动后 3 秒与再等 2 秒均 `Responding=True`，正常关闭。
- 项目页入口：按 `P`，或“文件 → 项目列表…”。窗口回归通过 `WM_KEYDOWN 'P'` 打开项目页，不依赖系统文件对话框。

## 自动化结果

| 场景 | 结果 | 覆盖 |
|---|---|---|
| `geometry.s4` | 28 项 PASS | Document 唯一标识与 revision；save/inspect/open v4；受保护保存、备份轮转、锁、旧写入拒绝、损坏/未来版本保护、失败写入不留半成品 |
| `geometry.projects` | 220 项 PASS | 名称校验与规范化、list、create、copy 独立身份、rename、recycle/restore、回收站 sidecar、主文件损坏回退 `.bak`、路径越界拒绝、v3 夹具读取 |
| `geometry.recovery` | 173 项 PASS | 快照/sidecar/备份轮转、损坏主快照回退、损坏/缺失 sidecar 容错、discard、非法 id、v3 样件 A 快照往返、**真实强杀子进程恢复** |
| `viewer.windows` | 144 项 PASS | 全部 S1–S3 回归 + 项目页、自动保存计时、手动保存、旧写入拒绝、复制/重命名/回收站/恢复、损坏备份载入、失败重试、恢复候选另存、导出回读、失败状态提示 |
| 其余 11 项 | 全部通过 | v1→v4、v2→v4、v3→v4 迁移（`sketch_objects`），plate/step/invalid/modeling/files/tools/sketch/constraints/regions/s3 回归 |

核心测试可单独复现（在 `build/windows-x64`，PATH 前加入 `.deps/occt/Library/bin`）：

```powershell
.\Release\rad3d_verify.exe s4
.\Release\rad3d_verify.exe projects
.\Release\rad3d_verify.exe recovery
.\Release\rad3d_verify.exe sketch_objects
```

## 实现摘要

### 文档身份、v4 格式与受保护保存

- `Document` 现在持有唯一 `documentId` 和单调递增 `revision`（提交、撤销、重做均 +1；`restore` 可恢复身份与修订）。工程当前为 **schemaVersion 4**，`manifest.json` 写入 `documentId`、`revision`，继续保存 `profiles`/`constraints` 及 exact BREP、网格与对象清单。
- `files::save` 新增 `SaveOptions` 与 `SaveReceipt`：可在锁文件内校验期望 revision 与 documentId、`mustNotExist` 防同名覆盖、保留 `.bak` 上一有效版本；临时文件同目录 `FlushFileBuffers` 后原子替换。锁被占用、写入/备份失败、显式损坏目标均拒绝并保留旧文件。`files::inspect` 不抛异常地返回存在/有效/版本/身份/修订/大小；`files::open` 支持 v1–v4，旧版打开时生成新身份、修订为 0，保存即迁移为 v4。
- 单一旧写入（过期 revision 或不同 documentId）不能覆盖磁盘上的较新版本；旧文件保持逐字节不变。应用层手动保存使用受保护保存，并在失败时保持脏状态、显示“保存失败，工程未写入”。

### 项目库与项目页

- [projects.cpp](../../core/storage/projects.cpp) 实现 `Library`：根目录（默认 `%LOCALAPPDATA%\Rad3D\projects`）直接存放活动工程，`trash/` 保存回收站负载与 JSON sidecar；`list` 读取每个工程的 schema/revision/有效性/备份可用性并按修改时间倒序；`create`/`copy` 生成全新 documentId、revision 0 的 v4 工程；`rename` 同步 `.bak`；`recycle`/`restore` 保存原显示名并可改名恢复；名称规范化并拒绝非法/保留名、大小写不敏感同名冲突；`open` 在主文件损坏时回退有效 `.bak`，不写任何文件。
- 应用左侧“项目列表”页显示活动工程、回收站和自动保存候选，支持新建、打开、复制、重命名、移入回收站、恢复、刷新、恢复另存、打开上次手动版本和放弃恢复。[projects.cpp](../../apps/windows/projects.cpp) 中显示错误反馈，不覆盖同名工程；复制后修改副本互不影响。
- 打开损坏主工程时优先读取有效 `.bak`，载入为“未命名”脏副本并要求另存，损坏主文件和备份字节均保持不变；未来 schema 或坏包在核心层拒绝，当前工程不被替换。

### 自动保存、状态与恢复候选

- 提交修改（`status(true)`）后安排 1 秒防抖自动保存（200 ms 定时器轮询，首脏到落盘约 1.2 秒，小于 5 秒目标）；连续修改不推迟首次到期。快照写入 `%LOCALAPPDATA%\Rad3D\recovery\<documentId>.rad3d`，sidecar 记录标题、原始路径、revision、Unix 时间，自动保留 `.bak` 上一快照。手动保存成功后清除本文档恢复候选。
- 标题与底栏显示状态：未保存、自动保存中、已自动保存（尚未写入工程文件）、自动保存失败、保存中、保存失败、已保存；失败时永不以“已保存”呈现。手动保存失败/自动保存失败后，原手动文件保留上一有效修订，恢复候选或 `.bak` 可回退。
- `recovery::Store` 实现 list/load/discard；主快照损坏时回退 `.bak`，sidecar 缺失/损坏时容错发现候选；无效候选仍列出供“放弃恢复”。强制终止后新进程只依赖磁盘文件即可列出并加载候选。

## 故障与恢复验证矩阵

| 场景 | 实测 | 结论 |
|---|---|---|
| 5 秒内启动自动保存 | 窗口回归实测从首次脏到快照落盘 `S4 autosave_elapsed_ms=1188`；定时器到期设定在 1000 ms，计时器回调经 `WM_TIMER 902` 验证 | 通过 |
| 样件 C：大圆角失败回滚 | 打开 S3 保存的样件 A（体积 23482.407 mm³）；对边 1 施加 1000 mm 圆角被拒绝，`revision` 不变、`canUndo()==false`、体积不变 | 通过（核心 `Document::apply` 路径） |
| 有效操作后自动保存 | 同一工程继续编辑（新增实体、复制/恢复等）后触发自动保存，快照 revision 与文档一致 | 通过 |
| 强制终止后重启恢复 | `geometry.recovery` 父进程 `CreateProcessW` 启动自身，设置子进程环境变量；子进程保存 rev1/rev2 快照后 `TerminateProcess(...,77)`，无析构清理；父进程确认退出码 77，全新 `Store` list 得候选并 load 恢复同 documentId/修订/几何（max rev2，坏主快照回退 rev1 备份） | 通过（真实强杀） |
| 恢复后另存与导出 | 窗口回归从候选“恢复另存”得未命名脏副本；保存为新工程后导出 STEP（5 个实体、体积回读一致）与 STL（可读网格） | 通过 |
| 手动保存失败（模拟磁盘不足/写入失败） | 将 `.bak` 路径占用为目录：保存抛错，状态为“保存失败，工程未写入”，主文件字节与 revision 不变；清除障碍后重试成功并生成备份 | 通过（模拟写失败，非真实磁盘配额耗尽） |
| 自动保存失败 | 将恢复根占用为普通文件：状态为“自动保存失败，请检查磁盘”，标题含失败后缀，手动工程修订不变 | 通过（模拟写失败） |
| 损坏包与备份回退 | 篡改主工程字节：`inspect` 无效、`open` 抛错；项目页/库从有效 `.bak` 载入为未命名脏副本，损坏主文件与 `.bak` 字节均不变；并可从备份 `copy` 出新工程 | 通过 |
| 未来版本 | `schemaVersion=999` 文件 `inspect` 无效、`open` 拒绝且不修改文件 | 通过 |
| 并发旧版本写入 | 同一目标 `CreateFile` 独占锁使第二次保存被拒绝；外部保存 rev3 后，仍持 rev2 的窗口/旧写入保存被拒，磁盘新字节不变、状态失败；重新加载采用 rev3 | 通过 |
| 版本迁移 | v1/v2/v3 夹具均可读取并另存 v4，旧文件字节不变；v3 的样件 A/约束矩形通过 `sketch_objects` 迁移；核心在 v4 中执行严格身份/修订检查 | 通过 |
| 项目同名/复制独立性 | 同名新建/复制/恢复被拒并保留原工程；复制工程 documentId 不同、原件字节不变、独立编辑互不影响；重命名同步 `.bak` | 通过 |

## 已知限制与后续

- 项目页是工作区左栏的模式页（`P` / 文件菜单），不是启动时独立全屏首页；启动仍显示既有安装板样件。恢复候选在手动保存成功后清除，否则保留到用户“放弃恢复”。
- 保存/自动保存仍在主线程同步执行；大工程可能出现等待，异步保存与进度属于 S5 范围。`.lock` 文件保留用于同目标互斥，项目列表自动忽略。
- 磁盘不足以阻塞写入路径模拟（备份路径/恢复根不可写），未真正填满磁盘配额；强杀子进程使用几何盒样件，样件 A 的强杀链路由“A 打开+失败回滚+自动保存/恢复/导出”组件与 core 强杀机制组合覆盖，未做 GUI 任务管理器强杀 A 的单一自动化用例。
- 尚未提供项目缩略图、标签、最近项目跨启动排序缓存或回收站永久清空；回收站条目保留至恢复。
- 从系统覆盖确认框覆盖一个既有任意文件（Save As）时按用户确认执行并备份旧字节；版本/身份保护只对明确打开或库内目标生效。v4 旧应用不兼容，v1–v3 读取后另存为 v4。
- 移动端与真实多进程高并发（多实例同时编辑同一文件）仍未验证；当前锁与修订检查覆盖单机保存互斥与过期写入拒绝。
