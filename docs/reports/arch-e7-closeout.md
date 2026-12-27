# ARCH-E7 工程收口交接报告

2026-12-28 · [E0 审查稿](../engineering/e0.md) · [执行计划](../engineering/plan.md) · [工程地图](../engineering/structure.md) · [当前状态](../../STATUS.md) · [冻结清单](../engineering/e0-files.md)

## 结论与签收状态

**ARCH-E7 工程实施及 QA 已完成，独立验收人 Codex 于 2026-12-28 独立验收通过；尚未由维护者各角色签收，不代表 Beta 锁定或公开发布，也未代签。** E0 历史审查状态单列保留。E1–E6 已按各批记录验收；E7 仅完成文档、状态、索引与活动链接收口，业务代码、测试、公开头、冻结迁移表和历史结论未改。

同批实现提交 `207f4d4`，返修提交 `f97f9bdf277ccf3edf93c9c4463d2ceb26290d04`。代码与 CI 基线仍为上述返修提交 `f97f9bdf277ccf3edf93c9c4463d2ceb26290d04`；E7 最终文档提交号由验收人提交后在交接消息给出，本报告不预造。E7 输入工作区指纹为 `2b3207904f2c6aa8229ceb37246e6439fa992c2e97aba34cf62877423d11ff42`（228 文件；范围与算法见[指纹脚本](../../scripts/workspace-fingerprint.py)）。E6 前基线 `12079942ff3a315e756d1c1f9a9a7d545d69ee12f876123f26c01985733b7960`（227）→ E6 后 `2fb151bd6d4316cb4f13182896f8c5a7a90dfad53ac06199d1fbba8130dbe8d9`（228）→ CI 返工后/E7 输入 `2b3207904f2c6aa8229ceb37246e6439fa992c2e97aba34cf62877423d11ff42`（228），前后指纹均保留。

独立验收人 Codex 确认 E6 通过；`f97f9bdf277ccf3edf93c9c4463d2ceb26290d04` 的 [CI 52122359444](https://github.com/RadStudioTeam/Rad3D/actions/runs/52122359444) 在运行器短缺后同 SHA 第 3 轮总结果 **success，六项全过**。历史失败记录保留：[CI 52113721706](https://github.com/RadStudioTeam/Rad3D/actions/runs/52113721706)（`207f4d4`）中主机 42 项通过后出现 Gmsh 库缺失、模拟器两轮性能超限；旧 Air 模拟器超限和 Gmsh 失败链接均保留，**不宣称 Air 模拟器性能问题已解决**。

## 盘点、迁移差异与目标树

E0 原盘点 434 项：排除锁 1 项，保留 323 项，迁移 110 项（E2 35、E3 34、E4 1、E5 40；E1/E6/E7 不移动文件）。随后新增四个 `cmake/` 模块与 `scripts/check-structure.py` 共 5 文件，交付盘点为 **438 文件**；本报告另计 1 份，验收实测工作区为 **439 文件**（其中 Markdown 90 份）。E0 目标树已落地：根 [CMakeLists.txt](../../CMakeLists.txt) 只装配模块，[cmake/Dependencies.cmake](../../cmake/Dependencies.cmake)、[Core.cmake](../../cmake/Core.cmake)、[Platforms.cmake](../../cmake/Platforms.cmake)、[Tests.cmake](../../cmake/Tests.cmake) 分责；`core/include/rad3d` 保留 23 个公开头，`core/src` 按领域存放实现与私有头；iPad Swift 按 `App/Home/Editor/Projects/Adapters/DesignSystem/Localization/Licenses/Verification` 归组；Android JNI 位于 `app/src/main/cpp`；测试分入 `tests/core`、`tests/interaction`、`tests/release`；`tests/fixtures` 与 `docs/examples` 原位；历史 Windows、示例插件、website、licenses 保留。

| 批次 | 迁移/新增 | 验收记录 | 回退边界 |
|---|---|---|---|
| E1 | 根 CMake 拆为四个模块，指纹范围加入 `cmake/` | 主机 42、交互 7、预览/模拟器/iphoneos/Android 配置与编译参数对比；Windows 实机未测 | 恢复根 CMake、四个模块与指纹脚本，保留既有未提交工作 |
| E2 | 35 项实现/私有头迁入 `core/src`；23 公开头原位 | 文件哈希/模式、公开头与全局符号不变，C11、7 交互、42 主机、STEP、模拟器和 Android AVD 通过 | 将 35 项移回原路径并恢复构建/test include 引用 |
| E3 | 34 项 Swift 按职责归组；预览补 `SketchStyle.swift` | 结构验收通过；模拟器/M4 自动回归与独立回读通过；无人工持笔 | 将 34 项 Swift 移回，恢复 iPad CMake、扫描脚本与链接 |
| E4 | 1 项 JNI 移入 `apps/android/app/src/main/cpp` | 三次构建、26 个 JNI 导出匹配、AVD 只读/草图切换、跨端互读含 sweep 重建通过 | 将 JNI 移回并恢复 `Platforms.cmake` 与文档引用 |
| E5 | 40 项测试迁入 `tests/core`、`tests/interaction`、`tests/release` | 两次运行 host 42、interaction 7、release 5、STEP 孔位正反例通过，源哈希/mtime 稳定 | 将 40 项移回并恢复测试路径、CI 与 `.gitignore` 规则 |
| E6 | 新增 `scripts/check-structure.py`、CI 接入与隔离 Gmsh/模拟器环境 | 本地干净副本、11 项违规注入拒绝、CMake File API、网站构建、最终 CI 六项全过；旧 Air/Gmsh 失败记录保留 | 移除检查器并恢复 CI/文档步骤；不改变业务代码、测试、冻结映射或历史结论 |
| E7 | 仅文档、索引、状态与四个官网 HTML 的失效分支链接 | 本报告与入口链接核对；维护者签收待办 | 回退本文档批次并重新核对索引/链接；不影响 E1–E6 产物 |

## 契约兼容表

| 契约 | 核对结果 | 主要证据 |
|---|---|---|
| 公共 C/C++ 头与 ABI | 23 个 `core/include/rad3d` 头原位、E2 内容不变；C ABI 符号、调用约定、错误与所有权边界不变；C11 自包含通过 | E2 验收、`c_api` 测试、[ADR 0002](../decisions/0002-readonly-dependency-queries.md) |
| 工程文件与数据 | `.rad3d` schema/读写契约不变，旧 v1–v6 夹具原位、源字节未改，失败保留原文件和撤销语义 | E5 夹具/原子性回归、E6 严格检查 |
| 构建目标与产物 | `rad3d_interaction`、`rad3d_core`/`Rad3D::Core`、`rad3d_android`、`Rad3D`、插件/测试目标及 CTest 名称保留；链接/警告参数、平台条件、产物路径不变 | E1/E2/E3/E4/E6 配置与编译命令对比、[CI](../../.github/workflows/ci.yml) |
| 客户端边界 | iPad Bridge/Android JNI 仅使用公开头；`rad3d_interaction` 7 个源无外部依赖、无 OCCT；无内核反向 include | E2/E6、CMake File API |
| 测试集合 | 40 项测试在迁移时保持原样，测试名称与断言保留；随后仅 `tests/release/ipad_release_checks.py` 的 `ROOT` 调整为 `parents[2]`、`tests/core/recovery.cpp` 修正路径注释；夹具只读打开，写盘/锁使用临时副本或构建目录；`*.rad3d.lock` 忽略 | E5 验收、`check-structure.py` |
| 平台行为 | iOS 预览源集合修复仅属 CMake；iPad 会话实现未改；Android 包名/ABI/JNI 字节未改 | E3/E4 验收、[结构地图](../engineering/structure.md) |
| 网站 | `website/package-lock.json` 隔离 `npm ci`/`npm run build` 产物一致；四个活动 HTML 的已删除分支链接改指 `develop`；本地目标与锚点存在 | 独立验收记录、E7 链接核对 |

## E0 关键边界核对

- **iPad 打开、预览、确认、取消与正式写入点**：沿用 E3 已核对实现，页面见[调用链与写入点](../engineering/structure.md#arch-e3-打开预览确认取消调用链与写入点)：打开经 `ContentView.receiveDocument`/`StagedDocument.read`，未保存时保留 `PreparedOpen`，取消只清理临时副本；确认由 `installDocument`/`PlateSession.publishProject` 发布；预览经 `updateModelPreview`/`applySketch(... previewOnly:true)` 不写正式 `core`；确认在 `PlateSession.apply`/`applySketch`/`run` 非预览分支写 `core` 并 `checkpoint`；取消路径不调用正式提交。E7 未改会话实现。
- **Android JNI 注册与关闭顺序**：已核对 [rad3d_jni.cpp](../../apps/android/app/src/main/cpp/rad3d_jni.cpp)、[NativeEngine.java](../../apps/android/app/src/main/java/org/rad3d/android/NativeEngine.java)、[MainActivity.java](../../apps/android/app/src/main/java/org/rad3d/android/MainActivity.java)：Java `NativeEngine` 通过 `System.loadLibrary("rad3d_android")` 加载，JNI 导出采用 `Java_org_rad3d_android_NativeEngine_native*` 符号名解析（无 `JNI_OnLoad`/`RegisterNatives`）；`nativeCreate`/`nativeOpen` 返回句柄，`NativeEngine.close()` 先清零 Java 句柄再调用 `nativeDestroy`，C++ `Engine` 析构先销毁活动 drag 再销毁 C API session；`MainActivity` 创建 engine 后绑定 `SketchView`，重置/重开时先建立新 engine、关闭旧 engine 再替换，`onDestroy` 先取消活动拖动再关闭 engine。Android 完整交互 UI、实体触笔、真机与独立 Beta 发布仍不在已验范围；相关记录见 [Android 读写范围](android-read-scope.md)、[M4 互读报告](m4-shared-picking-interop.md)、[多草图切换](android-sketch-switch.md)。

## 依赖例外（未解除）

以下为 `scripts/check-structure.py` 输出的精确文件/头对例外；没有目录级豁免。新增循环、重复写入口、私有信息入包或错误模型不适用例外规则。

| 来源路径 | 目标 | 用途 | 责任人 | 配置 | 对应 P 任务 | 复核时点 |
|---|---|---|---|---|---|---|
| `core/src/api/c_api.cpp` | `core/src/geometry/occt_display.hpp` | B-rep 形状/平面转换 | 内核维护者 | host,ipad,android | P2/P3 | P2/P3 评估，E7 复核 |
| `core/src/api/c_api.cpp` | `core/src/geometry/spline_curve.hpp` | 样条轮廓读取与采样 | 内核维护者 | host,ipad,android | P3/P4 | P3/P4 评估，E7 复核 |
| `core/src/api/c_api.cpp` | `core/src/sketch/edit_tools.hpp` | 草图编辑命令与阵列同步 | 内核维护者 | host,ipad,android | P3/P4 | P3/P4 评估，E7 复核 |
| `core/src/api/c_api.cpp` | `core/src/sketch/pattern_json.hpp` | 阵列 JSON 读写 | 内核维护者 | host,ipad,android | P2 | P2 评估，E7 复核 |
| `core/src/document/document.cpp` | `core/src/sketch/edit_tools.hpp` | 特征构建轮廓几何比较 | 内核维护者 | host,ipad,android | P2/P4 | P2/P4 评估，E7 复核 |
| `core/src/storage/files.cpp` | `core/src/sketch/pattern_json.hpp` | 工程载入/保存阵列记录 | 内核维护者 | host,ipad,android | P2 | P2 评估，E7 复核 |
| `core/src/storage/files.cpp` | `core/src/sketch/edit_tools.hpp` | 载入后阵列来源同步 | 内核维护者 | host,ipad,android | P2 | P2 评估，E7 复核 |
| `core/src/sketch/edit_tools.cpp` | `core/src/geometry/occt_display.hpp` | 偏移边/轮廓构造 | 内核维护者 | host,ipad,android | P3 | P3 评估，E7 复核 |
| `core/src/sketch/constraints.cpp` | `core/src/interaction/sketch_geometry.hpp` | 弧/轮廓几何与数值换算 | 内核维护者 | host,ipad,android | P3/P4 | P3/P4 评估，E7 复核 |
| `apps/windows/viewport.cpp` | `core/src/geometry/occt_display.hpp` | 历史 Windows 查看器显示 | 工程维护者 | windows | P5 前保留 | E6/E7 边界复核 |
| `core/include/rad3d/i18n.hpp` | `core/i18n/strings_*.cpp`（注释文字） | E2 公开头冻结保留的原注释 | 内核维护者 | all | E7 | E7 复核 |

另有 `tests/core`、`tests/interaction` 通过各自目标的 PRIVATE include 目录引用私有头（16 项已登记在检查器输出），属于测试内部路径，不走公开 include。

## 平台日志与验证记录

| 范围 | 层级与环境 | 实际结果 | 未测/边界 |
|---|---|---|---|
| 主机与共享交互 | 2026-12-27 `f97f9bd` CI 52122359444 | host 42/42、interaction 7/7、release 5 项；STEP 孔位 6/8 与镜像反例、双 STEP/STL 回读通过 | Windows 实机未测；E7 实施方仅文档，未重跑构建 |
| E7 独立复核（本地） | 2026-12-28，Codex 从 `f97f9bdf277ccf3edf93c9c4463d2ceb26290d04` 的 `git archive` 干净副本按 DEVELOPMENT.md | `docs-quickstart` 交互 7/7，单跑 `interaction.selection` 1/1；复用已构建 OCCT 8.0.2 的 `docs-host` 42/42；`ipad_release_checks.py` 5/5；`scripts/test-step-hole.sh build/docs-host` 厚 6、8 与镜像拒绝通过；日志在 `build/qa-e7-clean-ZjpTBffp/build/quick-ctest.log`、`host-ctest.log`、`step-hole.log` | 本地 12 月 28 日，独立于 12 月 27 日 CI；不替代人工、Windows 实机与发布验收 |
| iPad 模拟器 | 最终 CI：iPad mini (A17 Pro) / iOS 26.5；本地 Codex 复核另有 iOS 27.3 记录 | 完整回归通过；100 样本 P95：input 27.450、drag 42.136、cut 50.570 ms；双样件独立回读通过 | 旧 Air 模拟器两轮超限与 Gmsh 失败记录保留，未宣称 Air 性能已解决；无人工持笔 |
| M4 真机（本轮 E3 回归） | 本机日志 `build/qa-e3-device.log`（E3 验收记录） | 自动回归与独立回读通过（非 E7 实施方重跑） | 与本次 iPad mini 模拟器结果分开；无人工 Apple Pencil/系统文件选择器等人工验收 |
| M4 真机旧报告 | 既有 [M4 真机报告](ipad-m4-device-acceptance.md)（2026-12-22） | 当次自动验收与独立回读通过 | 历史记录单列，不替代本轮 E3 回归；无人工 Apple Pencil/系统文件选择器等人工验收 |
| Android | E4 验收；AVD/互读 | 三次构建、26 个 JNI 导出匹配、AVD 只读与草图切换、跨端互读含 sweep 重建通过 | 完整交互 UI、实体触笔、Android 真机与独立 Beta 发布未验 |
| 网站 | 独立 Codex 本地 `npm ci`/`npm run build`；CI website-build | 生成 `assets/js/site.js` 与库内文件一致；CI 六项全过包含网站构建 | 官网视觉/部署与真实下载入口未做发布验收 |
| E6 结构边界 | Codex 本地干净副本、负向注入 | 索引导出副本通过；11 项违规注入拒绝；CMake File API 核对 interaction 7 源无外部依赖 | 仍需维护者最终审核；检查器不替代运行时/构建测试 |

本地 QA 证据日志（仅本机留档，不建 Markdown 链接；E3/E4 为 `build/qa-e3-preview.log`、`build/qa-e3-release.log`、`build/qa-e3-ipad.log`、`build/qa-e3-device.log` 与 `build/qa-e4-android-test.log`、`build/qa-e4-interop.log`；E7 本地复核日志为 `build/qa-e7-clean-ZjpTBffp/build/quick-ctest.log`、`host-ctest.log`、`step-hole.log`）。本地复核日期 2026-12-28，CI 验收日期 2026-12-27，二者分别记录。

## E7 独立验收（QA）结论

2026-12-28，独立验收人 Codex 独立验收通过，**ARCH-E7 工程实施及 QA 完成**。维护者各角色签收仍待办、未代签；E0 历史审查状态保留，Beta 未锁定、未发布。验收实测与检查结果如下：

- 文件与迁移：110 项迁移无新旧双份；大小写/Unicode 冲突 0；23 个公开头与 E1 一致。
- 目录与引用：`docs/catalog.md` 与 90 份 Markdown 一一对应；本地链接、锚点、72 处仓库引用与网站 8 页 274 个站内引用检查无缺失。站内无后缀目标按 `.html` 映射核对，不代表线上部署已验证。
- 网站与许可：隔离副本执行 `npm ci --offline --no-audit --no-fund && npm run build`，`assets/js/site.js` 与仓库一致；rapidjson、zlib 许可副本逐字节一致。
- 结构边界：`python3 -B scripts/check-structure.py` 通过；独立临时副本 11 组违规注入全部被拒。
- 提交基线：代码与 CI 基线仍为 `f97f9bdf277ccf3edf93c9c4463d2ceb26290d04`；E7 最终文档提交号由验收人提交后在交接消息给出，本报告不预造。

## 责任人与未解除阻塞

| 角色 | 责任 | 当前状态 |
|---|---|---|
| 产品维护者 | 审核 E7 范围、发布口径和 Beta 候选 | 待维护者各角色签收；本报告未代签 |
| 工程维护者 | 工程布局、构建分拆、文档/CI/边界检查 | E1–E7 实施与交接材料已交付 |
| 内核维护者 | 公共接口、核心边界、依赖例外复核 | E2/E6 记录通过；E7 最终确认待办 |
| iPad 维护者 | Swift 归组、CMake/扫描与调用链 | E3 验收记录通过；人工持笔仍待办 |
| Android 维护者 | JNI 路径、包名/ABI、AVD/互读 | E4 验收记录通过；完整 UI/实体触笔仍待办 |
| QA/独立验收人 Codex | 干净副本、注入拒绝、CI 与平台验证证据 | E6 独立验收通过；2026-12-28 E7 独立验收通过；维护者签收待办 |
| 发布维护者 | 锁定候选、签名归档、TestFlight 与公开发布 | 未锁定、未发布 |

未解除阻塞（保留，不能在 E7 声称关闭）：已知真机 **mixedSoak** 在推拉特征 #5 的面引用失效需复现、定位并完成全时长重测；**MPL 逐文件声明**缺口仍存在，`check-licenses.py` 不作为通过项、不放宽；签名 Archive/IPA/TestFlight、真实 Apple Pencil 与人工验收、系统文件选择器、真机 30 分钟长稳与大型网格性能、Q05 飞行模式/VoiceOver、离线及独立用户测试均未完成。Android 完整 UI/实体触笔/真机、Windows 实机、旧 Air 模拟器性能均未验证或未解除。Beta 锁定与发布不在本报告结论内。

## 回退边界

E7 只改 Markdown 与四个官网 HTML 的失效分支链接，回退仅撤销本批文档/链接即可，不影响业务代码、测试、夹具、构建产物或冻结迁移表。各批回退按上表边界和[执行计划](../engineering/plan.md)中对应交接记录执行；不得用批量重置覆盖既有未提交成果，历史报告保持原结论和原修订。
