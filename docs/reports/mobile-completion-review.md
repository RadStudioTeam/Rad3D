# Rad3D 移动端完成度审查

基线为 `codex/ipad-pencil-modeling` 分支的 `d40e7f3` 加审查时本地修改。按[产品标准](../01-product.md)和[移动交付计划](../07-mobile-delivery-plan.md)判断。尚未发布，允许破坏性更新，旧工程兼容性不计入验收。当前版本生成的工程仍须可保存、重开、恢复与双端交换。

**结论**　共享核心已通过主机回归。iPad 可继续内部试用与人工验收。Android 处于直线草图原型阶段，尚不能独立完成样件。双端公开 Beta 暂不建议签收。

## 主要发现与验收顺序

1. **Android 缺少完整建模路径。** [主界面](../../apps/android/app/src/main/java/org/rad3d/android/MainActivity.java#L102)接入 SketchView。[JNI](../../apps/android/native/rad3d_jni.cpp#L196)筛选可编辑直线草图，对受限内容只读或跳过，支持部分复杂工程的保留。优先接入工程选择、轮廓与尺寸、三维视口、成型及文件交付。用 Android UI 从空白完成 A，再验证外部 STEP 修改 B 和失败恢复 C。共享探针与 A–G 文件脚本不能替代这三项。
2. **iPad 人工复测未闭环。** [第一轮实测](ipad-manual-feedback-round1.md)已有绘图、撤销、保存及导出反馈。A4 多选边、A5 整体选择首轮失败，A2/A3 成型流程和 A8 工程管理有反馈。已有后续修改，未找到当前版本全项人工通过记录。按[清单](ipad-manual-acceptance-checklist.md)重测，再覆盖文件选择器取消、磁盘不足、强退恢复和导出回读。
3. **发布构建无法仅靠当前已跟踪改动复现。** 审查前有 49 个已跟踪文件改动、42 个未跟踪文件。[iPad 构建清单](../../apps/ipad/CMakeLists.txt#L28)引用未跟踪的 OpenSourceLicenses.swift。提交前纳入必需源码、许可、网站和 CI 文件，排除 .wrangler/cache 本地缓存，用干净检出重建。对外 Beta 0.0.1 与 [iPad 0.1.0](../../apps/ipad/CMakeLists.txt#L13)、[Android 0.1.0-m2](../../apps/android/app/build.gradle#L19)不一致，发包前统一或明确映射。
4. **持续集成范围偏窄。** 本地新增的 [CI](../../.github/workflows/ci.yml)覆盖独立交互、样式和 C 头文件。建议加入带 OCCT 的核心测试和两端构建，以发现文件、几何及平台集成回归。

## 验收证据

下表引用历史记录，未在本轮重新部署设备。

| 范围 | 已有证据 | 缺口 |
|---|---|---|
| iPad A/B/C | [空白建模](ipad-general-modeling-a.md)、[STEP 修改](ipad-step-import-b.md)、[恢复](ipad-general-modeling-c.md)自动路径，另有 [Gmsh](ipad-independent-step.md) 和 [Bambu Studio](ipad-independent-readback.md) 回读 | 当前版本真人完整操作与系统文件流程 |
| Q01 帧率 | [Air M4 约十万面](ipad-frame-rate-large.md)合成相机 60 秒，60 FPS、P95 16.9 ms，达到该场景目标 | Android 与真实导航 |
| Q02 延迟 | [合成笔迹](ipad-input-latency.md)覆盖 CPU 处理 | 真实输入至反馈帧、预览、切孔至可见各至少 100 次 |
| Q03 尺寸与交换 | [M4 文件互读](m4-shared-picking-interop.md)和独立回读已有记录 | 同一版本双端分别完成 A/B，双向核对实体数、尺寸、体积 |
| Q04 稳定与恢复 | [真机 30 分钟](ipad-soak-30min.md)完成 881 次合成编辑、30 次撤销重做 | 完整样件 A 的连续操作、双端任务 C |
| Q05 可达性 | [静态审计](ipad-q05-audit.md)及部分界面改动 | 飞行模式、无笔、左右手、主题及读屏实测 |
| Q06 上手 | 有首轮个人反馈 | 各端至少 5 人，合计至少 8 人且每端至少 4 人在 15 分钟内独立完成 A 建模和导出 |

## 本轮实际执行

- `cmake --build build/interaction -j 5` 与 `ctest --test-dir build/interaction --output-on-failure -j 4` 通过 7/7。
- `cmake --build build/mac -j 5` 与 `ctest --test-dir build/mac --output-on-failure -j 4` 通过 36/36，已含上述 7 项。两组均使用本地现有构建目录。
- `python3 scripts/check-sketch-style.py` 通过。逐个公开 .h 头文件用 clang C11、-Wall、-Wextra、-Werror、-fsyntax-only 独立编译通过。
- `git diff --check` 报告 Modeling.swift 第 146 行文件末尾多余空行。
- 未重跑移动构建、模拟器、真机、跨端互读或网站部署。未修改产品代码。
