# ARCH-P2.1 模型身份与依赖图

## 2026-12-28 共享核心复核

基于 develop 的 `6150029` 与已有工作区。以下对应 [ADR 0003](../decisions/0003-persistent-references.md#p2-1)，不沿用父提交 CI。首轮指纹 `55d0d1b4d6096907c45b660e7a1880658a52228179ef81f707349bdf0698075a`，228 项。

- 在同一工程连续拉伸两次、撤销第二次、另建一项拉伸。改动前新特征沿用已撤销的编号。改动后撤销重做保留身份，分叉跳过已发布编号，保存撤销态再打开也不复用。独立会话即使工程与修订相同仍有不同作用域。
- [文档核心](../../core/src/document/document.cpp)记录实际输出槽。已有体、草图和特征继续使用受溢出检查的正整数，新增图元使用 64 位标识和十进制字符串。分配上界独立于撤销快照。当前存储仅附带身份与产出元数据，完整格式切换属于 P2.6。
- [依赖验证](../../core/src/document/dependencies.cpp)区分读取者、创建者和各次写入。反例覆盖重复、缺失、循环、前向依赖、两条独立分支、共享草图及阵列顺序。修复先前识别出的矩形改宽失去边身份、轮廓复制夺取源身份、独立草图消费者误报和未来草图引用。
- 早期主机回归出现字段错误信息不匹配、无基态的合成历史缺少合法生产者、批量删边和修剪丢失所属图元等失败。恢复可定位的字段错误，增加非法历史拒绝断言，保留合法无基态往返，修复删边及修剪归属。
- Release 执行 `cmake --build build/arch-p-host --parallel 5`、`ctest --test-dir build/arch-p-host --output-on-failure -j 3 --no-tests=error` 通过 42/42，`build/arch-p-host/rad3d_dependencies_test` 通过 63 条断言，`bash scripts/test-step-hole.sh build/arch-p-host` 厚 6/8 及镜像孔反例通过。C11 头、结构、国际化、草图样式和 5 项发布脚本测试通过。只读审查者核对源码及日志后通过共享核心复核。
- iPad 复制入口需验证独立身份，模拟器原有的复制字节相等检查不能证明身份隔离。未验收前禁止将本次结果视为 P2.1 整体签收。

### 尺寸驱动反例

iPad mini A17 Pro 模拟器首轮 `scripts/test-ipad.sh` 在 ui-flow 的宽度 120 预演失败。用已施加 100 mm 长度约束的 100×50 草图拉伸 6 mm，新增独立圆，复制并删除圆的副本，再把原矩形改宽至 120。在主机新增同一路径后复现 `Duplicate sketch element identity`。约束求解归整矩形时丢弃图元身份，重放时又没有带入完整分配上界。

改为只归整边端点，所有暂存和重放文档继承分配上界。修复版指纹 `3655ce2bfd2c27486227b094064b65dab81459e3c5d7e1db25bd4925de2387a8`。重跑同一主机命令，42/42 通过，依赖专项 66 条断言通过。改宽后体积 36000 mm³，原矩形、边、独立圆身份不变。

尺寸修复经只读复核通过。模拟器 Release 用 `cmake --build build/iphonesimulator --config Release --target Rad3D --parallel 4` 后执行 `./scripts/test-ipad.sh "$device"` 完整通过。ui-flow 驱动尺寸 120 预演及提交、撤销重做、双语文档路由、文件保护、Bambu Studio 切片和 Gmsh 回读通过。100 个合成样本输入、拖动、切削 P95 为 5.504、8.788、17.490 ms。检查中文模拟器截图中板件、孔与体积显示，未进行真人持笔验收。

同版执行 `./scripts/build-android.sh app`、`./scripts/test-android.sh`、`IPAD_SIMULATOR="$device" ./scripts/test-interop.sh` 通过。Android API 35 模拟器验证移动、取消、重开和只读切换。板件与自由建模工程互读通过，扫掠经 Android 回存后 iPad 重建为 282.743339 mm³。未执行本轮真机或远程 CI。若发现身份异常，暂停该写入路径并保留原件，不可用临时几何序号替代。

### 2026-12-28 工程副本与正式保存

负责人批准[两个 C 入口](../decisions/0003-persistent-references.md#p2-1)。经桥接层、ProjectStorage 和 PlateSession 区分工程复制、另存为与同工程检查点。写入成功后才采用独立会话，保留撤销历史。失败保留原件与原会话。先前按副本字节相等判定成功的用例改为检查源文件不变、副本身份互异、几何相同，另存后撤销、继续保存和重开不回写原件。笔迹排队期间禁止另存，守卫经过静态复核，未注入并发笔迹。

移动构建输入指纹 `9aea6a20fc305d6ffbbfbbf6419d36478a419842a05b8a7b75471f1f939cab34`。只读复核后仅追加主机测试，指纹 `1409b9f1d171b8681b2490289ddf3168c9f44c37b7b49f4e234070cd1cf59dc4`。重跑上列主机构建和 CTest，42/42 通过。依赖专项 72 条断言通过。将失败特征与待重建分别隔离，确认返回对应错误、原件字节不变、目标不存在。

iPad mini A17 Pro 模拟器执行上列 Release 构建与自检。M4 真机首次启动被锁屏拦截，解锁后重跑 `./scripts/test-ipad-device.sh "$device" "$team"` 通过。两端通过文件交付、待重建保护、崩溃恢复、30 次撤销和重做、ui-flow、文档路由、Bambu Studio 切片及 Gmsh 独立回读。各一轮 100 样本，输入、拖动、切削 P95 分别为模拟器 3.891、12.913、18.741 ms，真机 14.802、15.446、15.275 ms。不能替代 P2.8 同一候选的三轮及长稳验证。

重跑 Android app 构建、模拟器自检与上列互读脚本通过，含自由建模回存和扫掠 282.743339 mm³。Android 仅覆盖已有 UI 和共享原生探针。独立代码复核通过。未执行远程 CI、真人持笔或 Android 真机验收。异常时停用独立复制入口，保留原件。

## 2026-12-27 只读依赖图首版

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
