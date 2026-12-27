# ARCH-P0.2 / T4 待重建导出复现与修复记录

2026-12-27。基线为 `19f3eaf` 加已有未提交工作区，再叠加本次修改；未创建提交或发布候选。平台为 macOS Apple Silicon，AppleClang 21.0.0，OCCT 8.0.2，RapidJSON 1.1.0；iPad 证据来自 iPad (A16) / iPadOS 27.3 模拟器，不是真机或人工验收。工作单见[执行计划](../engineering/plan.md)，场景 T4 见[生产架构第 7.2 节](../10-production-architecture.md)。

## 结论

- **已复现（修复前）**：通过 `rad3d_sketch_next` 的 `action:"put"` 修改被引用草图后，实体会话保留旧实体并标记 `needsRebuild`。`rad3d_save_project` 已拒绝该中间状态，但 `rad3d_export` 没有检查：STEP 与 STL 均返回 0，覆盖已有目标并创建新目标，写出的都是旧 12000 mm³ 几何。新增回归断言在修复前记录 11 项失败。
- **已修复**：`rad3d_export` 在分配临时文件或触碰目标前拒绝待重建历史，错误说明先重建特征。保存与导出共用同一 `needsRebuild` 判据，但保留内部 `files::save` 的诊断副本能力。iPad 导出入口把内核错误映射为双语提示并保留原始诊断；导出面板不会出现。自动保存检查点同样失败关闭，不产生无效恢复文件。
- **修复后**：STEP/STL 对已有与新建目标均被拒绝，旧文件字节不变，会话 revision、历史步数、可见实体和旧体积不变；显式 `action:"rebuild"` 应用新草图为 18000 mm³（多一步撤销），已有/新建目标导出回读均为新尺寸；iPad 模拟器通过共享 C ABI 与 UI 导出入口检查，并通过“更新特征参数”的 UI 路径完成重建恢复。

## 复现输入与结果

合成样件：XY 平面 `(0,0)–(40,30)` mm 矩形沿 +Z 拉伸 10 mm，体积 12000 mm³。以 `action:"put"` 将同一被引用草图改为 `(0,0)–(60,30)` mm 后，会话仍是旧 40×30 实体（12000 mm³）且需要重建；`{"action":"rebuild","id":<草图 id>}` 后为 60×30×10 = 18000 mm³，撤销步数增加 1。目标为已有 `.step`/`.stl` 文件和新路径；另设已提交导出与重建后导出两个正常对照组。

| 入口与目标 | 修复前 | 修复后 |
|---|---|---|
| `rad3d_save_project`，已有工程 | 已拒绝（既有 `save_rejects_pending_rebuild_and_recovers`），旧字节不变 | 保持拒绝，旧字节不变 |
| `rad3d_save_project`，新路径 | 已拒绝，未创建文件 | 保持拒绝，未创建文件 |
| `rad3d_export` STEP，已有目标 | **失败**：返回 0，旧目标被旧几何覆盖 | 返回非零，错误含“重建”，目标字节逐字节不变 |
| `rad3d_export` STL，已有目标 | **失败**：返回 0，旧目标被旧几何覆盖 | 返回非零，错误含“重建”，目标字节逐字节不变 |
| `rad3d_export` STEP/STL，新路径 | **失败**：返回 0 且创建含旧几何的新文件 | 返回非零，且不创建文件、不遗留 `rad3d-export-*` 临时文件 |
| 重建后的 STEP/STL，已有目标与新路径 | 未到达（流程在导出检查处失败） | 返回 0；STEP 回读 18000 mm³（容差 0.01），STL 回读 18000 mm³（容差 1.0），历史仅增加重建一步 |

修复前命令与关键输出（日志 `/tmp/rad3d-pending-before.log`，仅本机流水）：

```text
cmake --build build/docs-host --target rad3d_beta_c_api_test --parallel 4
./build/docs-host/rad3d_beta_c_api_test   # exit 1
FAIL [files_reopen] ... pending-rebuild STEP export is refused | last_error=
FAIL [files_reopen] ... pending-rebuild STL export is refused | last_error=
FAIL betaCApi assertions=1202 failures=11 cases=32
```

修复后同一测试 `PASS betaCApi assertions=1202 cases=32`。

## 改动范围

- [c_api.cpp](../../core/src/api/c_api.cpp)：`rad3d_export` 在任何目标检查、临时文件分配或写出之前拒绝 `featureHistory().needsRebuild`；错误为“工程存在待重建的特征历史（被引用草图已修改，实体尚未更新），请先重建特征后再导出”。
- [c_api.h](../../core/include/rad3d/c_api.h)：记录导出在待重建时拒绝且不触碰目标字节。
- [beta_c_api.cpp](../../tests/core/beta_c_api.cpp)：新增 `pending_rebuild_blocks_exports_until_rebuilt`，覆盖 STEP/STL、已有/新目标、失败后状态不变、无临时文件、成功重建后覆盖与回读对照组。
- [CoreIssue.swift](../../apps/ipad/Rad3D/Localization/CoreIssue.swift)、[ContentView+Files.swift](../../apps/ipad/Rad3D/Projects/ContentView+Files.swift)、[UI.xcstrings](../../apps/ipad/Resources/UI.xcstrings)：内核导出错误在“草图无效”分类之前识别为待重建，界面显示双语说明并保留诊断；`prepareFileExport` 对内核错误走统一的本地化映射。
- [ContentView+VerifyFlow.swift](../../apps/ipad/Rad3D/Verification/ContentView+VerifyFlow.swift)、[ContentView+VerifyBootstrap.swift](../../apps/ipad/Rad3D/Verification/ContentView+VerifyBootstrap.swift)、[test-ipad.sh](../../scripts/test-ipad.sh)：新增 `--verify-pending-rebuild`，在 iOS 桥接和 UI 状态路径上验证 T4，并纳入完整 iPad 模拟器套件。

## 实际验证

| 检查 | 命令 | 结果 |
|---|---|---|
| 主机完整构建与测试 | `cmake --build build/docs-host --parallel 4`；`ctest --test-dir build/docs-host --output-on-failure --no-tests=error` | 40/40 通过，含更新后的 `geometry.beta_c_api` |
| 共享交互最小套件 | `ctest --test-dir build/docs-quickstart --output-on-failure --no-tests=error` | 7/7 通过 |
| iPad 静态检查 | `python3 scripts/check-ipad-i18n.py`；`python3 scripts/check-i18n-keys.py`；`python3 scripts/check-sketch-style.py` | 通过；`Files=94, InfoPlist=3, UI=661 keys, 842 AppText calls` |
| iPad 模拟器构建 | `RAPIDJSON_INCLUDE_DIR="$(brew --prefix rapidjson)/include" ./scripts/build-ipad.sh iphonesimulator` | 通过（exit 0） |
| iPad T4 定向检查 | 安装应用后 `SIMCTL_CHILD_RAD3D_RUN_ID=<run> xcrun simctl launch --terminate-running-process booted org.rad3d.ipad --verify-pending-rebuild` | `PASS pendingRebuild step=1 stl=1 existingTarget=1 freshTarget=1 save=1 rebuild=1 readback=1 uiExport=1 uiRecovery=1 recoveryGuard=1` |
| iPad 完整模拟器套件 | `./scripts/test-ipad.sh` | 通过（exit 0）；含 `PASS pendingRebuild`、既有 kernel/reopen/fileDelivery/generalModeling/crashResume/undoDepth/inputLatency/frameRate/startupProbe/memoryProbe/stepImport/ui-flow、中英文 routing 及 Bambu Studio/Gmsh 独立回读；一次 `betaProjects100 projects100Ms=47` 为模拟器计时，不代表真机性能 |

`--verify-pending-rebuild` 覆盖：iOS `Rad3DCoreBridge` 直接调用共享 C ABI，验证已有目标字节不变、新路径不创建、失败后 revision/历史/实体/旧体积不变、重建后双格式回读；`ContentView` 的铅笔式笔画提交使被引用草图进入待重建，自动保存检查点失败关闭且不新增恢复文件，`exportModelToFiles` 对 step/stl 均以本地化提示拒绝且不设 `exporting`；随后通过 `editFeature` + 预览确认更新特征参数完成重建到 18000 mm³，`session.export` 双格式回读通过。这是模拟器上的产品状态入口检查，不是真人 Pencil、系统文件选择器人工点选或真机验收。

## 未覆盖与后续

- **iPad UI 仍缺少显式“重建待重建历史”的独立小图标/入口**：本次验证的恢复路径是撤销草图改动或更新特征参数（UI 的 `editFeature` 路径）触发重建；共享 C ABI 已有 `action:"rebuild"`。按交互规范增加画布内重建入口需另立交互任务并做样式/截图/真机验收。
- 本次只处理 T4 的“被引用草图已修改但未重建”分支。T4 中“超大圆角导致重建失败”和 T2/T7 等交付场景未在本次重新取证；已有相关拒绝测试不替代独立审查。
- Android 未运行：改动位于共享 C ABI 导出入口，但未验证 Android JNI、模拟器探针或实体触笔；后续按 [Android README](../../apps/android/README.md) 的平台指南执行。
- 未做独立 CAD/切片器回读、真机、人工 Pencil、VoiceOver 或签名发布；主机的 `rad3d_import_step`/`rad3d_import_stl` 回读只证明本内核读回一致，不替代外部应用验证。
- 内部 `files::save` 仍允许写入待重建诊断工程以保留恢复能力；若新增其他正式保存/导出入口，必须复用同一 `needsRebuild` 交付前检查，纳入后续 P1 统一交付防线。

回退办法：仅回退 `rad3d_export` 的待重建检查、iPad 映射与 `--verify-pending-rebuild` 检查即可恢复原行为；保留新增回归测试作为已知缺陷记录。旧工程文件不受本改动改写。

## ARCH-P1.1 续测 · T4 超大圆角与诊断副本

本节更新上文“未覆盖”中的超大圆角分支。基线为 19f3eaf 加当前未提交工作区，尚未锁定发布版本。

- **复现**。在 tests/features_io.cpp 的三特征工程中将第 3 个圆角半径调至 1000 mm，重建失败，旧实体体积和 revision 保持不变。通过内部 files::save 保留诊断副本，再经公开 C API 打开。修复前 geometry.features_io 在 “broken history refuses fresh delivery” 失败，旧 STEP 进入写出流程。
- **边界**。Document::requireDeliverableHistory 检查 needsRebuild 和 broken 标记。正式 C API 保存和 STEP/STL 导出、C++ 单体及可见体导出、3MF 写入共用此判据。保留内部诊断归档与打开能力，诊断副本不标作当前有效结果。此检查针对特征历史，不替代几何与工艺验证。
- **回归**。新路径不创建文件，已有路径保持原字节，拒绝时返回 Broken feature #3。修复特征后再打开，正式保存与 STEP/STL 导出成功。C++ 直接导出 STEP/STL/3MF 的拒绝路径也检查已有目标不变。若回退，应先保留这些拒绝断言，停用可能写出旧几何的入口。
- **实测**。cmake --build build/docs-host --parallel 4 后 ctest --test-dir build/docs-host --output-on-failure --no-tests=error 40/40 通过。build/interaction 7/7，bash scripts/test-step-hole.sh build/docs-host、iPad 文案与草图样式检查、tests/ipad_release_checks.py 的 5 项检查通过。Android 重建 app 后在 Android 15 AVD 跑 ./scripts/test-android.sh 通过，日志 build/p1-android-final.log。Android 探针不覆盖真实损坏工程的界面修复流程。

### Beta 构建与验证边界

- iPad 模拟器重建后 ./scripts/test-ipad.sh 退出 0，pendingRebuild 既有检查及失败编号映射断言通过。后者使用合成 NSError，超大圆角诊断副本的完整打开与修复在主机验证。通用 A 的 STL 通过 Bambu Studio 切片，STEP A/B 通过独立 Gmsh 回读。日志 build/p1-ipad.log。
- ./scripts/build-ipad.sh iphoneos 后执行 python3 scripts/check-ipad-beta.py，首次因旧开发描述文件被拒绝。脚本现在在无签名 Release 构建前隔离含签名材料的旧输出，保留在 Git 忽略的本地 build/previous-iphoneos.*，不修改新包或降低检查标准。重跑通过，0.0.1 build 1，signing=unchecked，日志 build/p1-device-clean.log。尚无本候选的签名归档或 TestFlight 证据。
- 本地工作区输入指纹为 SHA-256 `53fc7742e4211a94d3766a99ea53384fabc5c57cfe120776036f4303593a443b`。范围为 Git 已跟踪及未忽略新增文件中的 CMakeLists.txt、core、apps/ipad、apps/android、scripts、tests、docs/examples、.github/workflows 共 217 项。仓库相对路径升序逐项拼接 UTF-8 路径、一个 NUL 字节和文件 SHA-256 原始 32 字节再计算 SHA-256。该记录不含工具链、权限位及外部依赖，不能替代正式候选提交或包签名。
- ./scripts/test-interop.sh 退出 0。iPad 和 Android 模拟器双向编辑、保存与重开通过，扫掠经 Android 回存后在 iPad 重建为 282.743339 mm³，revision 4。日志 build/p1-interop.log。仅证明共享文件接口。
