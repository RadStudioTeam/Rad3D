# 工程结构与依赖规则

[文档中心](../README.md) · [总体设计](../02-architecture.md) · [目标契约](../10-production-architecture.md)

**迁移审查** · [E0 目标目录](e0.md) · [现有文件逐项去向](e0-files.md)。下表仍描述工作区现状，每批验收后只更新已落地部分。

## 当前目录与职责

| 目录 | 负责 | 对应检查 |
|---|---|---|
| [core/include/rad3d](../../core/include/rad3d) | 公开 .h 为 C ABI，.hpp 为 C++ 接口；ARCH-E2 保持 23 个公开头原位且内容不变 | C11 头自包含、beta_c_api、两端桥接 |
| [core/src/api](../../core/src/api)、[core/src/document](../../core/src/document)、[core/src/execution](../../core/src/execution) | API 转换、对象/特征/历史、依赖查询、私有引用快照及修复预演、异步预览任务；`preview_job.cpp` 仍仅非 Android 编译 | features、preview、undo、失败不变 |
| [core/src/interaction](../../core/src/interaction) | 共享命中、选择、运动、识别、数值、三维意图及私有几何 helper；不依赖 OCCT 或客户端 | interaction.* 和两端探针 |
| [core/src/sketch](../../core/src/sketch)、[core/src/geometry](../../core/src/geometry) | 草图关系与约束、编辑工具、几何构造、区域和实体运算、拓扑来源与演化证据 | constraints、regions、geometry、失败样件 |
| [core/src/storage](../../core/src/storage)、[core/src/exchange](../../core/src/exchange) | 工程归档、恢复与交换；STEP 实现还涉及 `geometry/solid.cpp` 与 `api/c_api.cpp` | files、recovery、features_io、STEP/STL 回读 |
| [core/src/i18n](../../core/src/i18n)、[core/src/plugins](../../core/src/plugins) | 内核文案与受限开发插件（`plugins.cpp` 仍仅 WIN32 编译）；原生插件不作为 Agent 执行沙箱 | i18n、plugins、许可 |
| [apps/ipad](../../apps/ipad) | App 入口，Home 首页，Editor 会话/建模/草图画布与工具，Projects 文件/存储，Adapters/Interaction 共享适配，DesignSystem 样式/图标，Localization 双语，Licenses 许可，Verification 自检，Bridge 转换，Viewport 渲染，Resources 资源 | [iPad 构建清单](../../apps/ipad/CMakeLists.txt)、模拟器、真机 |
| [apps/android](../../apps/android) | 原生输入、UI、JNI（`apps/android/app/src/main/cpp/rad3d_jni.cpp`）与有限编辑 | Gradle、AVD、互读、实体触笔 |
| [CMakeLists.txt](../../CMakeLists.txt)、[cmake/](../../cmake) | 根入口保留 project、选项、顺序控制与仅交互/iOS 预览提前返回；[Dependencies.cmake](../../cmake/Dependencies.cmake) 管依赖，[Core.cmake](../../cmake/Core.cmake) 管交互与内核目标，[Platforms.cmake](../../cmake/Platforms.cmake) 管平台分支/插件/Windows 历史目标，[Tests.cmake](../../cmake/Tests.cmake) 管测试注册；`enable_language(RC)` 在根作用域 `WIN32 AND NOT CMAKE_CROSSCOMPILING` 条件内 | 交互 7 项、主机 42 项、配置与目标/编译参数对比 |
| [tests](../../tests)、[scripts](../../scripts)、[CI](../../.github/workflows/ci.yml) | `tests/core` 主机核心/几何/存储/API 测试，`tests/interaction` 共享交互测试，`tests/release` 发布脚本回归；`tests/fixtures` 夹具原位只读保留；构建产物留在 build/ | 根 CMake 注册、脚本入口与实际日志 |
| [website](../../website)、[licenses](../../licenses)、[plugins](../../plugins)、[apps/windows](../../apps/windows) | 对外内容、第三方声明、样例和历史工程 | 发布口径与许可。桌面历史不扩展移动承诺 |

ARCH-E1 构建配置验收通过（Windows 实机未测）；ARCH-E2 核心迁移验收通过；ARCH-E3 iPad 迁移验收通过（模拟器、M4 自动回归与独立回读通过；未人工持笔）；ARCH-E4 Android 迁移验收通过（三次构建、26 个 JNI 导出匹配、AVD 只读与草图切换及跨端互读含 sweep 重建通过），详见 [E4 交接记录](plan.md#arch-e4-交接记录)；ARCH-E5 测试迁移验收通过（验收人提供），详见 [E5 交接记录](plan.md#arch-e5-交接记录)；ARCH-E6 工程边界检查验收通过（独立验收人 Codex；同 SHA 第 3 轮 CI 52122359444 六项全过），详见 [E6 交接记录](plan.md#arch-e6-交接记录)；ARCH-E7 收口已交验，待维护者签收，详见 [ARCH-E7 交接报告](../reports/arch-e7-closeout.md)；Beta 未锁定、未发布。

### ARCH-E3 打开/预览/确认/取消调用链与写入点

以下记录 iPad 应用层的实际入口。

- 会话由 [DocumentSession](../../apps/ipad/Rad3D/Editor/Session/DocumentSession.swift) 串行持有核心。板件参数与命令转换见 [PlateRecipe](../../apps/ipad/Rad3D/Editor/Session/PlateSession.swift)。板件、通用体和交互草图共享一个候选位置。正式保存、替换核心或丢弃候选后，旧快照不能通过 `confirm`。
- 打开：`ContentView.receiveDocument(_:picker:)`（[ContentView+Files.swift](../../apps/ipad/Rad3D/Projects/ContentView+Files.swift)）经 `StagedDocument.read`（[FileIntake.swift](../../apps/ipad/Rad3D/Projects/FileIntake.swift)）生成私有临时副本；[ProjectCoordinator](../../apps/ipad/Rad3D/Projects/ProjectCoordinator.swift) 捕获发起时的会话与正式快照标识。普通工程由新实例调用 `DocumentSession.load(url)`（[DocumentSession.swift](../../apps/ipad/Rad3D/Editor/Session/DocumentSession.swift)）打开候选并生成 `PreparedOpen`。有未保存修改时只保留 `incoming` 与放弃确认；`cancelIncoming()` 清理临时副本、清空 `incoming/openingSource`，不调用 `publishProject`、不改 `session`。确认经 `installDocument(_:)` 调 `PreparedOpen.publish` → `DocumentSession.publishProject` → `ProjectStorage.publishProject`（[ProjectStorage.swift](../../apps/ipad/Rad3D/Projects/Storage/ProjectStorage.swift)）将副本移入 Projects，再由 `editor.install(_:state:)` 与 `adoptProject(...)` 发布正式状态；项目库打开、恢复和空工程同样先准备新实例，通过发起会话和快照校验后再调用 `adoptProject`。检查点返回时同样校验，过期结果不改当前工程状态。
- [EditorStore](../../apps/ipad/Rad3D/Editor/EditorStore.swift) 在主线程将会话与快照作为一个整体发布。正式命令先复核来源，跨 actor 返回后再次复核。模拟器与设备自检专用的工作区恢复入口只用于合成样件。
- [PreviewCoordinator](../../apps/ipad/Rad3D/Editor/PreviewCoordinator.swift) 持有模型、配对、拖动任务及各工具票据。[建模视图](../../apps/ipad/Rad3D/Editor/Tools/Modeling/ContentView+Modeling.swift) 同目标拖动保留上一帧，采纳要求命令和展示快照匹配。旧票据只能释放自己的候选。普通保存成功后重新预演活动输入。
- 确认时 `runModel` 和 `commitProfilePair` 经 `EditorStore.execute` 调 `DocumentSession.confirm`，不可用的候选拒绝采纳。可见性可直接执行。草图正式写入经 `EditorStore.sketch`，STEP 追加经 `EditorStore.appendStep`。正式编辑成功后由宿主发起检查点。
- [拉伸](../../apps/ipad/Rad3D/Editor/Tools/Modeling/ExtrusionTool.swift)和[旋转](../../apps/ipad/Rad3D/Editor/Tools/Modeling/RotationTool.swift)将草图或选区转成命令。[草图编辑](../../apps/ipad/Rad3D/Editor/Tools/Sketch/SketchEditTool.swift)借用 SwiftUI 任务，尺寸与轮廓按原命令和票据调用 `confirmSketch`。画布采集 Pencil 事件，[SketchEditor](../../apps/ipad/Rad3D/Editor/Tools/Sketch/SketchEditor.swift) 核对触点、工具与坐标系，[PencilStroke](../../apps/ipad/Rad3D/Editor/Tools/Sketch/PencilStroke.swift) 调用共享识别。
- [SketchProjection](../../apps/ipad/Rad3D/Editor/Tools/Sketch/Canvas/SketchProjection.swift) 统一草图点、标注向量与手柄定位。[SketchRenderer](../../apps/ipad/Rad3D/Editor/Tools/Sketch/Canvas/SketchRenderer.swift) 生成轮廓路径并绘制网格和轴，[画布](../../apps/ipad/Rad3D/Editor/Tools/Sketch/Canvas/SketchSurface+Drawing.swift) 负责叠层和临时反馈。设计系统持有 [DimensionPad](../../apps/ipad/Rad3D/DesignSystem/DimensionPad.swift) 及[计算与布局](../../apps/ipad/Rad3D/DesignSystem/SketchFloatingLayout.swift)。
- [三维视口](../../apps/ipad/Viewport/Viewport.swift) 连接 SwiftUI 与 Metal。[输入](../../apps/ipad/Viewport/ViewportInput.swift) 记录轻点与拖动，[手势](../../apps/ipad/Viewport/PlateView+Gestures.swift) 负责导航互斥及中断。[绘制](../../apps/ipad/Viewport/PlateView+Rendering.swift) 共用显示与标识通道，[拾取](../../apps/ipad/Viewport/PlateView+Picking.swift) 读取命中，[选择](../../apps/ipad/Viewport/PlateView+Selection.swift) 经[策略适配](../../apps/ipad/Viewport/ViewportSelection.swift) 调用共享规则。
- [历史工具](../../apps/ipad/Rad3D/Editor/Tools/Modeling/HistoryTool.swift)将撤销、重做交给 `EditorStore.history`，根据上下文恢复草图或更新相机，成功后写检查点。特征列表从绘制时的工程快照生成参数编辑命令，仍通过模型预演和确认。
- 取消：模型 `cancelEditCommand()` 取消模型任务并 `resetModelPreviewState`，`stopProfilePair()` 清除配对预览；草图 `closeDimension()`、`closeProfileEdit()` 清除临时预览/校验状态；`PreparedOpen` 取消只清理临时副本。以上取消路径不调用非预览 `apply`/`applySketch`/`run` 或 `publishProject`，不写正式 `core`、`committed` 或项目文件。

### ARCH-E5 测试布局与夹具隔离

`tests/core` 承载 31 个主机核心/几何/存储/API 测试，`tests/interaction` 承载 8 个共享交互测试，`tests/release/ipad_release_checks.py` 以 `ROOT` 指向仓库根；`tests/fixtures` 与 `docs/examples` 原位保留且字节不变。测试通过编译定义只读打开夹具；写盘与加锁测试使用临时目录、副本或构建目录，`docs/examples` 回放/STEP 输入不在源树写入。既有 `tests/fixtures/arch-p1.1-broken.rad3d.lock` 原位保留，`.gitignore` 忽略 `*.rad3d.lock`。

### ARCH-E4 Android JNI 注册与关闭顺序

[画布入口](../../apps/android/README.md#画布开发入口)将事件、投影、会话、绘制与合成验证分开。Activity 在暂停时取消拖动，销毁前解除画布绑定。

[NativeEngine.java](../../apps/android/app/src/main/java/org/rad3d/android/NativeEngine.java) 以 `System.loadLibrary("rad3d_android")` 加载库；[rad3d_jni.cpp](../../apps/android/app/src/main/cpp/rad3d_jni.cpp) 使用 `Java_org_rad3d_android_NativeEngine_native*` 导出符号名解析（无 `JNI_OnLoad`/`RegisterNatives`）。`nativeCreate`/`nativeOpen` 返回句柄；`NativeEngine.close()` 先清零 Java 句柄再调用 `nativeDestroy`，C++ `Engine` 析构先销毁活动 drag 再销毁 C API session；[MainActivity.java](../../apps/android/app/src/main/java/org/rad3d/android/MainActivity.java) 在 `onDestroy` 先取消活动拖动再关闭 engine，重置/重开先建立新 engine、关闭旧 engine 再替换。范围与限制见 [Android 读写范围](../reports/android-read-scope.md)、[M4 互读报告](../reports/m4-shared-picking-interop.md) 与 [多草图切换](../reports/android-sketch-switch.md)。

### ARCH-E6 结构边界检查与 CI

- [scripts/check-structure.py](../../scripts/check-structure.py) 在干净检出执行静态边界检查：CMake 源清单存在/重复/大小写、动态 beta suite、正式 iPad 43 个 Swift 与预览 2 个 Swift 逐目标缺失/重复、公开/私有头与 include 解析、内核反向依赖、目标链接图无环与 `rad3d_interaction` 独立链接、Android/网站结构、遗留路径、Markdown 本地目标与 CI 接入。
- 已知依赖例外精确到文件/头对，输出 source、target、reason、owner、configs、ptask、review；当前为 12 项依赖例外与 1 项公开头冻结注释例外，无目录豁免。历史报告 `ipad-beta-recheck-2026-12-25.md` 的 10 个 `build/` 日志链接改为行内代码路径并保留结论；本地链接校验不豁免 `build/`、`.deps/`。
- [CI](../../.github/workflows/ci.yml) 在 interaction-and-guards、ipad-core、ipad-release、ipad-simulator 与新增 android-structure 任务调用检查；website-build 按锁文件执行 `npm ci`、`npm run build` 并核对 `assets/js/site.js`。CI 运行结果由验收人复验。

### ARCH-E7 收口与责任边界

[ARCH-E7 收口交接报告](../reports/arch-e7-closeout.md) 汇总目标树、契约兼容表、迁移差异、未解除依赖例外、平台日志、责任人与逐批回退。E7 仅做文档、索引、状态与活动链接收口，项目负责人已接受工程交付；E0 目标树与冻结清单的历史记录保留，Beta 候选未锁定、未发布，发布候选长稳、MPL 逐文件声明、签名与人工验收等阻塞保留。

### ARCH-E2 跨域私有依赖

下表记录 E2 保留的跨域私有头依赖；公开头与 C ABI 为外部入口，`core/src` 不加入公开 include。

| 调用者 | 提供者 | 用途 | 公开替代 | 复核阶段 |
|---|---|---|---|---|
| `core/src/api/c_api.cpp` | `core/src/execution/transaction.hpp` | 已证明等价的独立会话拉伸 | 沿用 C ABI | P4 |
| `core/src/execution/plan.cpp` | `core/src/document/references.hpp` | 捕获、复核 P2 来源 | 不向外暴露拓扑索引 | P3.7 |
| `core/src/api/c_api.cpp` | `core/src/geometry/occt_display.hpp` | `OcctDisplay::shape/facePlane`：导出与拓扑展示的 B-rep 转换 | 无公开 C++ 替代；对外仅 C ABI | E2 保留，P2/P3 评估 |
| `core/src/api/c_api.cpp` | `core/src/geometry/spline_curve.hpp` | `spline::definition/samples`：样条轮廓读取与采样 | 无公开 C++ 替代 | E2 保留，P3/P4 评估 |
| `core/src/api/c_api.cpp` | `core/src/sketch/edit_tools.hpp` | 草图编辑命令、阵列同步、extendLine/unlink | 外部经 C ABI；内部无公开替代 | E2 保留，P3/P4 评估 |
| `core/src/api/c_api.cpp` | `core/src/sketch/pattern_json.hpp` | 阵列记录 JSON 读写 | 无公开替代 | E2 保留，P2 评估 |
| `core/src/document/document.cpp` | `core/src/sketch/edit_tools.hpp` | `sameProfileGeometry`：特征构建比较轮廓几何 | 无公开替代 | E2 保留，P2/P4 评估 |
| `core/src/storage/files.cpp` | `core/src/sketch/pattern_json.hpp` | 工程载入/保存阵列记录 JSON | 无公开替代 | E2 保留，P2 评估 |
| `core/src/storage/files.cpp` | `core/src/sketch/edit_tools.hpp` | 载入后 `syncPatterns` 同步阵列来源 | 无公开替代 | E2 保留，P2 评估 |
| `core/src/sketch/edit_tools.cpp` | `core/src/geometry/occt_display.hpp` | `OcctDisplay::outline`：偏移边/轮廓构造 | 无公开替代 | E2 保留，P3 评估 |
| `core/src/sketch/constraints.cpp` | `core/src/interaction/sketch_geometry.hpp` | 弧/轮廓几何与数值换算 helper（`mapArcThrough`、`arcGeometryFromPoints`、`arcNumericTarget`） | 无公开 C++ 替代；C ABI 仅外部编辑 | E2 保留，P3/P4 评估 |
| `tests/core/verify.cpp`、`tests/core/appearance_io.cpp`、`tests/core/constraints_io.cpp`、`tests/core/features_io.cpp`、`tests/core/files.cpp`、`tests/core/projects.cpp`、`tests/core/s4.cpp`、`tests/core/sketch_objects.cpp`、`tests/core/sketch_style.cpp`（`rad3d_verify`） | `core/src/storage/archive.hpp` | `archive::pack/unpack` 构造/校对归档夹具 | 无公开替代（测试白盒断言） | E2 PRIVATE include；E5 隔离夹具复核 |
| `tests/core/verify.cpp`、`tests/core/features_io.cpp`（`rad3d_verify`） | `core/src/sketch/edit_tools.hpp` | 直接验证草图几何与工具编辑 | 外部经 C ABI；内部无公开替代 | E2 PRIVATE include；E5 复核 |
| `tests/core/beta_storage.cpp`（`rad3d_beta_storage_test`）、`tests/core/beta_sketch.cpp`（`rad3d_beta_sketch_test`） | `core/src/storage/archive.hpp` | 构造/校对归档与 schema 夹具 | 无公开替代 | E2 PRIVATE include；E5 复核 |
| `tests/core/beta_sketch.cpp`（`rad3d_beta_sketch_test`） | `core/src/sketch/edit_tools.hpp` | 草图形变/阵列/修剪/延伸工具回归 | 外部经 C ABI；内部无公开替代 | E2 PRIVATE include；E5 复核 |
| `tests/core/topology_readback.cpp`（`rad3d_topology_readback_test`） | `core/src/storage/archive.hpp` | 构造旧版本/未来版本归档夹具 | 无公开替代 | E2 PRIVATE include；E5 复核 |
| `tests/interaction/interaction_motion.cpp`（`rad3d_motion_test`）、`tests/interaction/interaction_slot.cpp`（`rad3d_slot_test`） | `core/src/interaction/sketch_geometry.hpp` | 直接测试共享弧几何/数值辅助 | 无公开替代；C ABI 覆盖产品路径 | E2 PRIVATE include；E5 复核 |
| `apps/windows/viewport.cpp`（`rad3d_viewer`） | `core/src/geometry/occt_display.hpp` | 历史 Windows 查看器形状/网格/轮廓显示 | 无公开替代；仅历史目标私有 include | E2 保留，E6 边界复核 |

## 从行为定位实现

- 草图拖动从 [SketchSurface+Touches](../../apps/ipad/Rad3D/Editor/Tools/Sketch/Canvas/SketchSurface+Touches.swift) 与 [SketchModel](../../apps/ipad/Rad3D/Editor/Tools/Sketch/SketchModel.swift) 追踪到 SharedDrag、SharedMotion 和共享 motion.cpp，再看草稿与确认。不要在 Kotlin 和 Swift 同步复制修复。
- 实体编辑从 [ContentView+Modeling](../../apps/ipad/Rad3D/Editor/Tools/Modeling/ContentView+Modeling.swift) 到 [DocumentSession](../../apps/ipad/Rad3D/Editor/Session/DocumentSession.swift)、[Bridge](../../apps/ipad/Bridge/Rad3DCoreBridge.mm)、C ABI、Document 和 Solid。先找正式采纳位置，再查预览缓存。
- 文件从 [ContentView+Files](../../apps/ipad/Rad3D/Projects/ContentView+Files.swift) 到 FileIntake、PreparedOpen、ProjectStorage 与 `core/src/storage`。区分当前会话 revision、磁盘版本和恢复副本。
- Android 先核对 [JNI](../../apps/android/app/src/main/cpp/rad3d_jni.cpp) 与[读写范围](../reports/android-read-scope.md)。允许查询并不自动授予编辑能力。

## 文档归属与边界

当前 iPad 目录按上表定位。目标职责见[生产架构第 6 节](../10-production-architecture.md)，不据此假设目录已迁移。文档中的路径以仓库根为起点。

| 资料 | 存放位置 | 更新条件 |
|---|---|---|
| 对外介绍与参与 | 根目录 README、DEVELOPMENT、CONTRIBUTING、STATUS | 支持范围、安装条件、版本状态或贡献流程变化 |
| 产品与跨端约定 | docs 下现行编号专题、术语表、样式规范 | 需求、约束或验收标准变化。说明适用平台与生效状态 |
| 可重复操作 | docs/guides 与平台 README | 构建、部署、验收步骤或恢复方式变化 |
| 团队日常工作 | docs/engineering | 目录归属、接手任务、责任、验证入口变化 |
| 长期取舍 | docs/decisions | 影响多个模块、工程兼容或权限边界的决策。后续决策引用并取代原记录 |
| 可复核事实 | docs/reports | 每次验收保留当时条件。纠错注明时间与来源，后续结果单独链接 |
| 可复制格式 | docs/templates | 工作单、决策或证据字段发生变化 |
| 历史资料 | Git 历史 | 过期排期和发布手册通过历史修订查阅。保留仍用于回归的证据 |

文件名使用简短英文小写及连字符，已有编号、README、AGENTS 等沿用原名。链接使用相对路径。仅记录公开复现所需信息，不提交设备标识、签名、私有路径、原始用户工程和笔迹。
