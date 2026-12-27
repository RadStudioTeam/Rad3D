# 通用建模 B：英寸 STEP 导入、副本切槽、隐藏原件与仅导出新体

2026-12-22 · [通用建模 A](ipad-general-modeling-a.md) · [通用建模 C](ipad-general-modeling-c.md) · [执行计划](../engineering/plan.md) · [iPad 计划](../guides/ipad.md) · [当前状态](../../STATUS.md)

## 结论

补齐了 B 任务的关键产品能力与自动验收：

- **STEP 导入**：新增共享 C ABI `rad3d_import_step(source, revision, path)`，把 `.step`/`.stp` 的实体导入当前通用工程，返回候选 session；源 session 与源文件都只读。OCCT 按文件声明单位转换到 mm。
- **英寸样件**：新增 [inch-plate.step](../examples/inch-plate.step) —— 2 × 1 × 0.25 **英寸**记录的板，文件内带 `CONVERSION_BASED_UNIT('INCH', …)`。导入后为 **50.8 × 25.4 × 6.35 mm**，体积 **8193.532 mm³**（未换算会差 25.4³ 倍）。
- **iPad 产品入口**：文件菜单新增「导入 STEP 模型…」，先显示「导入 STEP 的装配关系可能丢失」确认框（多实体将展开为独立实体；装配树、实例约束与 PMI 不保留），确认后选择文件并导入当前工程；完成后提示 `已导入 N 个实体（当前共 M 个；STEP 装配关系不保留）`。导入会使当前工程变脏，需要保存；不改当前工程文件关联，也不写源 STEP。
- **B 自动路径** `--verify-step-import`：导入英寸板 → 复制一份（+60 mm X）→ 在副本顶面画 20 × 5 矩形草图 → 贯穿切槽 → 隐藏原件 → 导出可见新体 → 重新读回导出文件验证只含 1 个新体，并确认源文件字节前后不变。
- **多实体展开**：新增 [inch-pair.step](../examples/inch-pair.step)（2 × 1 × 0.25 in 的板 + 1 × 0.5 × 0.25 in 的块，第二块位于 x=3 in），导入为 **2 个独立实体**，体积和 **10241.915 mm³**，位置保持在 mm 坐标（中心 25.4,12.7,3.175 与 88.9,6.35,3.175）。

输出（iPad 模拟器与 iPad Air 11-inch (M4) 真机均通过）：

```text
PASS stepImport unitMM=1 bounds=1 sourceUnchanged=1 copy=1 slot=1 hidden=1 onlyNewExport=1 exportBodies=1 multiImport=1 multiBodies=2 multiVolume=10241.914999999999 volume=8193.532 newBody=7558.531999999999
```

其中 `volume` 是导入板体积，`newBody` 是切槽后的新体体积 = `8193.532 - 20×5×6.35 = 7558.532`。

仅新体的 `step-import-B.step` 已由独立 Gmsh 4.15.2 回读为 1 个实体、包围盒 60,0,0→110.8,25.4,6.35 mm、体积 7558.532 mm³，见 [独立 STEP 回读](ipad-independent-step.md)。

## 实现

- [c_api.h](../../core/include/rad3d/c_api.h) / [c_api.cpp](../../core/src/api/c_api.cpp)：新增 `rad3d_import_step`。校验源 revision 与扩展名，复制 session 后调用共享 `files::importFile` → `Solid::importStep`；失败返回 null 并设置 `rad3d_last_error()`。成功后实体经 `Document::append` 追加进当前文档，生成新实体 ID 并保留原有实体与历史（导入后的撤销行为未单独验收）。
- [Rad3DCoreBridge.h](../../apps/ipad/Bridge/Rad3DCoreBridge.h) / [Rad3DCoreBridge.mm](../../apps/ipad/Bridge/Rad3DCoreBridge.mm)：新增 `importSTEP:revision:error:`。
- [Rad3DApp.swift](../../apps/ipad/Rad3D/App/Rad3DApp.swift)：`PlateSession.importStep(from:)`（security-scoped 读取、扩展名校验、成功更新 core 并清空旧恢复）；文件菜单「导入 STEP 模型…」；导入前装配关系确认 alert；成功文案含新增数量、当前总数量和装配关系不保留提示；`stepImportSelfCheck` 增加双实体展开检查。
- [CMakeLists.txt](../../apps/ipad/CMakeLists.txt)：把 `docs/examples/inch-plate.step` 与 `docs/examples/inch-pair.step` 作为 App Bundle 资源（同现有 `sketch-drag-v1.json` 方式），供 `--verify-step-import` 读取。
- [step_import.cpp](../../tests/core/step_import.cpp) + `geometry.step_import`：主机 C ABI 测试（单位换算、双实体数量/体积、`Solid::importStep` 位置中心保持、源 session 不变、旧 revision/错误扩展名拒绝、导入工程保存重开）；macOS CTest 现为 **35/35**。
- `test-ipad.sh` 与 `test-ipad-device.sh` 在 generalModeling 之后运行 `--verify-step-import` 并检查 `PASS stepImport ` 前缀。

## 证据

- `./scripts/test-ipad.sh`：iPad 模拟器 Release 全套通过；`PASS stepImport …`；samples 在 `build/ipad-samples/4CECABB8-A4FE-46C3-A680-18A3598A4F8F`。
- `./scripts/test-ipad-device.sh <UDID> <TEAM>`：iPad Air 11-inch (M4)、iPadOS 27.2.1 (24B156)，Debug 重建/安装后 kernel、pick、reopen、fileDelivery、generalModeling、**stepImport**、ui-flow 全部通过；报告在 `build/ipad-device/35EBD68B-1524-429A-B1AE-ED10F60EBE59/`。
  - 首次真机运行 `FAIL stepImport bundled inch-plate.step missing`：`build/iphoneos` 的 Xcode 工程尚未重新生成，fixture 未进 Bundle；`cmake -S . -B build/iphoneos` 后通过。
- `ctest --test-dir build/mac --output-on-failure`：**35/35**，包含新增 `geometry.step_import`。

## 尚未完成 / 边界

- **真实系统 picker 人工操作未签收**：`导入 STEP 模型…` 经同一套 SwiftUI `.fileImporter`，自动夹具直接调用 `PlateSession.importStep`，没有实际点击 Files 选择器；没有测 iCloud Drive / 外置文件 provider 的安全作用域、取消和错误提示 UI。
- **装配**：当前把 STEP 内实体展开为独立 body（名称来自文件名/序号），不保留装配树、实例约束/变换关系和 PMI；导入前确认框只是提示，未验证真人在系统 picker/alert 上的操作。双实体英寸 fixture 已验证数量、体积和位置，但未测真实第三方多实体/嵌套装配 STEP。
- **B 的具体样件是代表性自动路径**：复制体偏移 +60 mm、槽为 20 × 5 通槽；不是用户提供的第三方 STEP 或指定槽位。原文件不变检查针对 Bundle 内只读 fixture 的字节；没有覆盖外部可写目录中的同名文件、原文件被其他程序改写等情形。
- 仍缺异构 CAD 内核回读（STL 已由 [Bambu Studio](ipad-independent-readback.md)、STEP 已由 [Gmsh](ipad-independent-step.md) 回读）、真实 Apple Pencil/触摸手工完成 B、隐藏/导出 UI 人工操作、30 分钟长稳与性能 Q01–Q06。
