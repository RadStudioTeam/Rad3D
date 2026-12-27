# 工程结构与依赖规则

[文档中心](../README.md) · [总体设计](../02-architecture.md) · [目标契约](../10-production-architecture.md)

**迁移审查** · [E0 目标目录](e0.md) · [现有文件逐项去向](e0-files.md)。下表仍描述工作区现状，每批验收后只更新已落地部分。

## 当前目录与职责

| 目录 | 负责 | 对应检查 |
|---|---|---|
| [core/include/rad3d](../../core/include/rad3d)、[core/api](../../core/api) | 公开 .h 为 C ABI，.hpp 为 C++ 接口。会话、错误与输入转换 | C11 头自包含、beta_c_api、两端桥接 |
| [core/interaction](../../core/interaction) | 共享命中、选择、运动、识别、数值和三维意图。可脱离 OCCT | interaction.* 和两端探针 |
| [core/sketch](../../core/sketch)、[core/geometry](../../core/geometry) | 草图关系与约束、几何构造、区域和实体运算 | constraints、regions、geometry、失败样件 |
| [core/document](../../core/document)、[core/execution](../../core/execution) | 对象、特征、历史和预览任务。共享事务仍在规划 | features、preview、undo、失败不变 |
| [core/storage](../../core/storage)、[core/exchange](../../core/exchange) | 工程归档、恢复与交换。STEP 实现还涉及 geometry/solid.cpp 与 api/c_api.cpp | files、recovery、features_io、STEP/STL 回读 |
| [core/i18n](../../core/i18n)、[core/plugins](../../core/plugins) | 内核文案与受限开发插件。原生插件不作为 Agent 执行沙箱 | i18n、plugins、许可 |
| [apps/ipad](../../apps/ipad) | Bridge 转换，Rad3D/Session 串行协调，Views 编排，Sketch 画布，Viewport 渲染，Verification 自检，Resources 资源 | [iPad 构建清单](../../apps/ipad/CMakeLists.txt)、模拟器、真机 |
| [apps/android](../../apps/android) | 原生输入、UI、JNI 与有限编辑 | Gradle、AVD、互读、实体触笔 |
| [tests](../../tests)、[scripts](../../scripts)、[CI](../../.github/workflows/ci.yml) | 可复现夹具、构建与自检。构建产物留在 build/ | 根 CMake 注册、脚本入口与实际日志 |
| [website](../../website)、[licenses](../../licenses)、[plugins](../../plugins)、[apps/windows](../../apps/windows) | 对外内容、第三方声明、样例和历史工程 | 发布口径与许可。桌面历史不扩展移动承诺 |

## 从行为定位实现

- 草图拖动从 [SketchSurface+Touches](../../apps/ipad/Rad3D/Sketch/SketchSurface+Touches.swift) 与 [SketchModel](../../apps/ipad/Rad3D/SketchModel.swift) 追踪到 SharedDrag、SharedMotion 和共享 motion.cpp，再看草稿与确认。不要在 Kotlin 和 Swift 同步复制修复。
- 实体编辑从 [ContentView+Modeling](../../apps/ipad/Rad3D/Views/ContentView+Modeling.swift) 到 [PlateSession](../../apps/ipad/Rad3D/Session/PlateSession.swift)、[Bridge](../../apps/ipad/Bridge/Rad3DCoreBridge.mm)、C ABI、Document 和 Solid。先找正式采纳位置，再查预览缓存。
- 文件从 [ContentView+Files](../../apps/ipad/Rad3D/Views/ContentView+Files.swift) 到 FileIntake、PreparedOpen、ProjectStorage 与 core/storage。区分当前会话 revision、磁盘版本和恢复副本。
- Android 先核对 [JNI](../../apps/android/native/rad3d_jni.cpp) 与[读写范围](../reports/android-read-scope.md)。允许查询并不自动授予编辑能力。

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
