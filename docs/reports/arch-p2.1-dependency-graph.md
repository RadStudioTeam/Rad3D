# ARCH-P2.1 只读依赖图首版

2026-12-27。按[生产架构 4.2 与 P2](../10-production-architecture.md)先从当前有序特征生成只读依赖图，不修改工程格式、C ABI 或重建算法。基线为 `19f3eaf` 加当前未提交工作区。

## 交付

- [dependencies.hpp](../../core/include/rad3d/dependencies.hpp)：新增只返回值的 `DependencyGraph / DependencyNode / DependencyEdge` 数据结构：
  - `DependencyKind`：草图、实体、特征；`DependencyRelation`：使用草图、目标实体、产出实体。
  - 特征节点记录 `featureOrder`、`broken`、UTF-8 `error`；草图/实体节点记录 `producedByFeature`（首个产出它的特征，基线/独立对象为 0）。
  - 顶层记录快照 `revision`、`hasFeatureHistory`、`detached`、`needsRebuild`、`detachReason`。
  - `DependencyGraph::affectedFeatures(kind,id)`（[dependencies.cpp](../../core/src/document/dependencies.cpp)）按回放顺序返回受影响的下游特征闭包：使用草图的特征、依赖已产出/被改实体的后续特征都会传播；只在更晚的回放步骤传播，不回写更早的原地特征。支持从草图、实体或特征出发。
- [document.hpp](../../core/include/rad3d/document.hpp)、[document.cpp](../../core/src/document/document.cpp)：新增 `Document::dependencyGraph() const`。节点顺序固定为草图、实体、按 `featureHistory().list` 回放顺序排列的特征；同一特征重复引用同一草图只生成一条使用边。
- [c_api.h](../../core/include/rad3d/c_api.h)、[c_api.cpp](../../core/src/api/c_api.cpp)：新增只读查询 `rad3d_dependencies_json(session)`。返回线程局部 JSON（`revision`、`hasFeatureHistory/detached/needsRebuild/detachReason`、`nodes`、`edges`），不新增写入、不改变工程格式；空会话返回 null 并设置错误，成功调用清除旧错误。
- 同头文件新增 `rad3d_affected_features_json(session, kind, id)` 与 `RAD3D_DEPENDENCY_SKETCH/BODY/FEATURE`：返回回放顺序的特征 id JSON 数组；非法 kind/空会话返回 null 并设置错误，成功清除旧错误。
- [Rad3DCoreBridge.h](../../apps/ipad/Bridge/Rad3DCoreBridge.h) / [Rad3DCoreBridge.mm](../../apps/ipad/Bridge/Rad3DCoreBridge.mm)：新增 `dependenciesJSONWithError:` 与 `affectedFeaturesJSONForKind:id:error:`，由 `--verify-pending-rebuild` 调用并断言一次拉伸会话的 3 节点/2 边、`hasFeatureHistory` 及 feature #1 的受影响特征 JSON `[1]`。
- [rad3d_jni.cpp](../../apps/android/app/src/main/cpp/rad3d_jni.cpp)、[NativeEngine.java](../../apps/android/app/src/main/java/org/rad3d/android/NativeEngine.java)、[SelfTest.java](../../apps/android/app/src/main/java/org/rad3d/android/SelfTest.java)、[test-android.sh](../../scripts/test-android.sh)：新增 `nativeDependencyJson` / `dependencyJson()` 与 `nativeAffectedFeaturesJson` / `affectedFeaturesJson(kind,id)`，Android `verify` 模式断言快照含 `hasFeatureHistory/nodes/edges`、feature #1 的受影响查询为 `[1]` 并输出 `PASS m2 dependencyGraph=1` 与 `PASS m2 affectedFeatures=1`。
- [PlateSession.swift](../../apps/ipad/Rad3D/Editor/Session/PlateSession.swift)、[Rad3DApp.swift](../../apps/ipad/Rad3D/App/Rad3DApp.swift)、[ContentView+Controls.swift](../../apps/ipad/Rad3D/Editor/ContentView+Controls.swift)、[UI.xcstrings](../../apps/ipad/Resources/UI.xcstrings)：对象/历史面板顶部新增只读依赖摘要（`依赖关系`、节点/关系/失败数，以及待重建/历史已分离状态），由文档 revision 驱动的 `.task` 读取 C ABI JSON；单选一个实体时还通过 `affectedFeatures` 查询显示 `Downstream features: [...]`（空为 `None`）。新增 7 个中英双语键（UI 现为 669 键）。
- [dependencies.cpp](../../tests/core/dependencies.cpp) 与 [根 CMakeLists](../../CMakeLists.txt)：注册 `geometry.dependencies`，25 个断言覆盖：
  - 拉伸、圆角、贯穿孔三特征：1 个实体、3 个草图、3 个特征节点，7 条去重边；产出实体、按特征生成的草图与独立草图的归属；特征顺序和干净诊断。
  - 保存/重开后节点数、顺序、边和产出者一致。
  - 被引用草图修改后 `needsRebuild` 可见且不掉边；超大圆角失败后特征 #2 的 `broken/error` 被暴露，#1/#3 不被误标。
  - 放样特征两条草图输入边；空文档返回空图。
  - C ABI JSON：一次拉伸会话的 3 节点/2 边、节点字段和边关系，“空会话拒绝 / 成功清除错误”的指针生命周期约定。
  - `affectedFeatures`：从草图 1 得到 {1,2,3}；从圆孔草图得到 {3}；独立草图得到空集；从实体得到 {2,3}（不反推产出它的特征）；从特征 #2 得到 {2,3}、从特征 #3 得到 {3}（不把更早的原地特征误算为下游）。图顶层 `revision` 与文档修订和 C ABI JSON 的 `revision` 一致。
  - C ABI `rad3d_affected_features_json`：草图/特征起点返回 `[1]`，仅被产出未消费的实体返回 `[]`；非法 kind 与空会话拒绝，成功清除旧错误。

## 边界

- 这是查询快照，不写入文档、不改变撤销/重做、不参与保存格式；C ABI 查询、iPad/Android 桥接和 iPad 可见摘要面板均已提供。面板当前只显示图规模/失败/状态摘要，尚未逐条列出边、受影响特征或接入 Agent；没有增量重建。
- `producedByFeature` 以现有 `Feature.resultBodyId` 为准：多体复制/阵列只记录该字段能表达的结果体；它不替代持久对象身份、版本化引用或拓扑谱系。
- 旧工程迁移、版本化引用（轮廓、平面、曲面示例）与依赖变化后的增量重建仍属 P2 后续，未由本轮完成。

## 实际命令与结果

```sh
cmake -S . -B build/docs-host
cmake --build build/docs-host --parallel 4
./build/docs-host/rad3d_dependencies_test
# PASS dependencyGraph featureNodes=3 edges=7 pending=1 broken=1 loftInputs=2 saved=1 empty=1 cAbi=1 affected=1
# dependencyGraph assertions=25
ctest --test-dir build/docs-host --output-on-failure --no-tests=error
# 42/42 通过（新增 geometry.dependencies）
ctest --test-dir build/docs-quickstart --output-on-failure --no-tests=error
# 7/7 通过
cc -std=c11 -Wall -Wextra -fsyntax-only -I core/include /tmp/c_api_check.c
# C11_HEADER_OK（c_api.h 含新声明的 C11 自包含检查）
```

在上述主机结果后，`./scripts/build-ipad.sh iphonesimulator` 与 `./scripts/test-ipad.sh` 退出 0（25 个 PASS 阶段），其中 `PASS pendingRebuild ... dependencyGraph=1 ...`；`./scripts/build-android.sh app` 与 `./scripts/test-android.sh` 退出 0（Android 15 arm64 AVD 的 M2/M3/M4 探针），其中 `PASS m2 dependencyGraph=1`。两端已消费只读 C ABI，本轮没有把依赖图接到可见 UI 面板。

可见 UI 验证：`xcrun simctl launch --terminate-running-process booted org.rad3d.ipad --show-free --show-library` 后截图 [arch-p2.1-dependency-panel.png](../references/arch-p2.1-dependency-panel.png)，面板顶部实际显示 `依赖关系` 与 `6 个节点 · 7 条关系 · 0 个失败`；中文暗色布局未溢出。`python3 scripts/check-ipad-i18n.py` 通过（`UI=669 keys, 850 AppText calls, 0 hardcoded Chinese UI strings`），`python3 -B tests/ipad_release_checks.py` 5 项通过。实体选中时的下游列表未单独截图/自动点击断言；未覆盖英文/浅色截图与 VoiceOver。

未验证：逐边依赖列表/受影响特征面板、Agent 消费者、真机与人工验收、版本化引用和旧格式迁移。
