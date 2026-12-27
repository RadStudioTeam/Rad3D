# ARCH-P1.1 移动端失败特征修复流程

2026-12-27。补上 P1.1 中“移动端实际修复流程待验”的 iPad 模拟器证据：打开含失败特征的历史诊断工程，交付被拒绝并标出特征编号，再通过正常特征参数编辑/预览/确认完成修复与重新导出。基线为 `19f3eaf` 加当前未提交工作区。

## 夹具

- 新增 [tests/fixtures/arch-p1.1-broken.rad3d](../../tests/fixtures/arch-p1.1-broken.rad3d)（5,746 字节，合成样件）：
  - 20×20×10 mm 方块拉伸（Feature #1），角边圆角半径 2（Feature #2），当前有效实体体积 3991.42 mm³；
  - 将 Feature #2 圆角参数改为 1000 后重建失败，`features.list` 保留 `broken/error` 诊断与上次有效实体，未发布错误几何；
  - 该文件是诊断工程，不是可直接交付的当前结果。
- [topology_readback.cpp](../../tests/core/topology_readback.cpp) 新增夹具完整性及主机修复断言：
  - 打开后 Feature #1 未 broken、Feature #2 `broken=true`、错误含 `Fillet parameter too large`、`needsRebuild=false`、体积 3991.42；
  - 把 Feature #2 圆角改回 2 后 `updateFeature` 成功、`broken/error` 清空、体积仍为 3991.42，夹具源字节不变。

## iPad 模拟器路径

- [apps/ipad/CMakeLists.txt](../../apps/ipad/CMakeLists.txt) 的 `RAD3D_BUNDLE_TEST_FIXTURES` 将夹具打入模拟器应用资源（只在测试夹具开关打开时）。
- [ContentView+VerifyFlow.swift](../../apps/ipad/Rad3D/Verification/ContentView+VerifyFlow.swift) 的 `--verify-pending-rebuild` 在已有待重建检查之后追加：
  1. `PlateSession.load` 通过 `rad3d_open_project` 打开诊断工程，得到有效实体与 Feature #2 圆角条目（amount=1000）。
  2. 直接调用界面导出入口 `exportModelToFiles(format:"step")`：`rad3d_export`/`rad3d_save_project` 的 `requireDeliverableHistory` 拒绝 `Broken feature #2`，`CoreIssue` 映射为双语提示并保留 `fileDiagnostic` 原始诊断，`exporting` 保持 nil，未打开文件选择器。
  3. 用界面特征历史编辑入口 `editFeature` 选中该圆角，把参数改为 2，走 `updateModelPreview` → `waitForModelPreview` → `modelConfirmEnabled` → `runModel` 的正常预览确认路径；重建成功、体积恢复为 3991.42 mm³。
  4. `session.export` 重新导出 STEP 并通过 `PlateSession().importStep` 回读体积一致。
  - 通过摘要：`PASS pendingRebuild ... dependencyGraph=1 ... brokenRepair=1`。

## 实测

```sh
cmake --build build/docs-host --parallel 4
./build/docs-host/rad3d_topology_readback_test
# PASS P1.1 broken diagnostic fixture: valid fillet body plus failed feature #2 error
# PASS P1.1 broken diagnostic fixture: fixing the fillet parameter rebuilds cleanly without touching fixture bytes
# topologyReadback assertions=127
ctest --test-dir build/docs-host --output-on-failure --no-tests=error
# 42/42 通过
RAPIDJSON_INCLUDE_DIR="$(brew --prefix rapidjson)/include" ./scripts/build-ipad.sh iphonesimulator
./scripts/test-ipad.sh
# exit 0；PASS pendingRebuild ... brokenRepair=1
```

重跑说明：本轮第一次在冷启动 iPad 模拟器上执行完整套件时 `inputLatency` 门槛失败（`inputP95Ms=31.501`，功能阶段含 `brokenRepair=1` 已通过），立即重跑完整套件通过（`inputP95Ms=16.290`，exit 0）；该抖动没有归因为本次改动，也没有用失败结果作为通过证据。

## 未覆盖与边界

- 这是 iPad 模拟器的产品状态方法/自检入口，不是真人点按文件历史面板或系统文件选择器人工验收；没有真机、Apple Pencil 或 VoiceOver 证据。
- Android 仍只有共享 C ABI 探针与最小直线 UI，未实现失败特征修复流程；本轮不把 iPad 自检结果外推为 Android UI 或跨端互读验收。
- 夹具是合成文件；未再次从真实用户工程生成诊断副本。修复后的参数保存与旧文件兼容边界不变。
