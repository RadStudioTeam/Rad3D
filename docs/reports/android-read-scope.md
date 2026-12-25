# Android 首个编辑范围：任意名称的无约束直线草图

2026-12-22 · [移动端交付计划](../07-mobile-delivery-plan.md) · [Android 说明](../../apps/android/README.md) · [当前状态](../../STATUS.md)

> **2026-12-24 现行行为更新（取代下文 `refusedArc` 拒绝打开与整草图 `reshape` 的描述）**
>
> 第一批数据安全修复已落地并在 Android 15 / API 35 / arm64-v8a AVD 实测通过：
>
> ```text
> PASS m2 readScope=1 arbitraryName=1 otherSketch=1 selectById=1 arcReadOnly=1 preserveMixed=1 readOnlyRef=1 readOnlyConstrained=1
> ```
>
> - **白名单收紧**：只有全部由普通直线段组成、无圆弧/`through`/`restart`/样条/椭圆/独立点/构造线/`guideIsIncircle` 的轮廓才进入可编辑或只读直线视图（椭圆在快照中 `radius==0` 且 `chain` 为空，旧代码会把它误当孤点漏画甚至改写）。显式 `selectSketch(id)` 切到非纯直线草图返回 `false` 并设置 `lastError`，当前已加载视图保持不变。
> - **含非纯直线草图的工程不再拒绝打开**：纯圆或纯椭圆工程 `openEngine` 成功并返回**只读空视图**（`sketchId=0`、不画任何替代点/边、`beginDrag`/`undo` 被拒绝并给出只读原因），草图数据原样保留；保存重开后圆心/半径、椭圆半轴等参数不变（`arcReadOnly=1`）。混合工程优先选中第一张可编辑纯直线草图，对该草图移动和撤销前后，其它椭圆/构造草图的 `profiles` JSON 逐字不变（`preserveMixed=1`）。
> - **提交改用批量 `movePoints` 替代 `reshape`**：拖拽提交通过共享 C ABI `rad3d_sketch_next` 的 `{"action":"movePoints","id":...,"points":[...]}` 只提交坐标发生变化的顶点（`rad3d_jni.cpp` 的 `buildMovePointsJson`）。核心逐点调用 `constraints::editPoint` 并在一次 `replaceSketch` 中落盘：一次拖拽一步撤销、不改草图名称/可见性/`construction`/`ellipse`/约束等其它字段，也不触碰其它草图；无点移动时不发命令、不推进 revision、不增加撤销步数。提交与撤销都先构造好新 `SketchView` 再替换 `Engine` 状态，失败保留旧状态。
>
> 本次验证命令：`bash scripts/build-android.sh app`、`bash scripts/test-android.sh`（全部 M2/M3/M4/UI 探针通过）。以下为 2026-12-22 原始记录。

## 结论

按计划“先修复读写范围，再开放工具”，本轮修掉了 Android JNI 写死 `M2 Android` 草图和 `name` 的限制，新增最小 JNI 探针并在 Android 15 / API 35 arm64 模拟器上通过：

```text
PASS m2 readScope=1 arbitraryName=1 otherSketch=1 selectById=1 refusedArc=1 readOnlyRef=1 readOnlyConstrained=1
...
Android M2 verification passed. Reports are in build/android
```

探针创建一个包含两条相邻直线的**任意名称**草图“两线样件”（`(0,0)→(20,0)→(20,20)`）和一个独立草图“另一草图”（`(5,5)→(15,5)`），另有一个独立实体；通过 `NativeEngine.open` 打开后：

- 选中并读到“两线样件”的 3 个点/2 条边，而不是要求名称为 `M2 Android`；
- 把共享点 `(20,0)` 移到 `(25,12)` 并 reshape 后，草图**名称保持不变**；
- “另一草图”的起点/终点 `(5,5)`/`(15,5)`、两个草图和实体都仍在；
- 保存、重开、再保存后再打开，编辑后的“两线样件”和未改动的“另一草图”都保留；
- 新增 `NativeEngine.selectSketch(id)`：按 id 切到“另一草图”（读到 2 个点），再切回“两线样件”（3 个点）；探针输出 `selectById=1`，为后续草图列表/按 ID 读取打基础；
- 另创建一个仅含圆（radius 5）草图的工程，`openEngine` 被明确拒绝（`refusedArc=1`），不会把弧压成直线或改写原文件。
- 再创建一个**被 feature 引用的普通直线矩形草图**工程：`openEngine` 成功但为**只读快照**（`readOnlyRef=1`），可显示 4 个点；`beginDrag`、`undo` 被 JNI 拒绝并返回只读原因；`SketchView` 在按下时提示“只读快照”而不改写文件。隐藏的自动生成 helper 草图不会冒充只读内容。
- 另创建一个含 **horizontal 约束的普通直线矩形草图**工程：`openEngine` 同样只读展示（`readOnlyConstrained=1`），不进入编辑。

## 实现

- [rad3d_jni.cpp](../../apps/android/native/rad3d_jni.cpp)：
  - `Engine` 增加 `sketchName`/`sketchVisible`/`readOnly`/`readOnlyReason`；`reloadSketch` 不再按固定名称查找，而是优先选择第一个**可见、未被 feature 引用、无约束、全部为普通直线段**的草图；保留它的 id、名称、平面、可见性；若没有可编辑草图，则把第一个**可见、被引用或受约束的普通直线草图**作为只读快照显示（`readOnly=true`，`beginDrag`/`undo` 被拒绝），隐藏的 helper 草图跳过；圆弧/圆轮廓仍拒绝；
  - 选中的草图如果受约束/含弧或 through/restart/非普通直线，或被 feature 引用，会被明确拒绝并给出错误，而不是悄悄改写或丢失；
  - `buildReshapeJson` 写出选中草图的真实名称与可见性，并新增 JSON 字符串转义（支持中文/引号/控制字符）；
  - 新增 `readScopeProbe(dir)`：打开 → 校验 → reshape（点 1 移到 `(25,12)`）→ 校验名称/另一草图不变 → 保存重开校验。
- [NativeEngine.java](../../apps/android/app/src/main/java/org/rad3d/android/NativeEngine.java) / [SelfTest.java](../../apps/android/app/src/main/java/org/rad3d/android/SelfTest.java)：新增 `readScopeProbe` 与 `PASS m2 readScope=1 arbitraryName=1 otherSketch=1` 报告；[test-android.sh](../../scripts/test-android.sh) 把该行加入必检。

## 证据

- 构建：`./scripts/build-android.sh app` 通过；日志 `build/m32-android-app-build.log`。
- 模拟器：Android 15 / API 35 / arm64-v8a / 2560×1600，`./scripts/test-android.sh`；日志 `build/m32-android-test.log`。
- 同一次 M2/M3/M4 回归全部通过：`PASS m2 load/core/preview/commit/reopen/undo/cancel/stale`、`PASS m3 selection/motion/edit/recognition/slot`、`PASS m4 solid3d=1`、`PASS ui stylus=1 history=1 ...`。

## 边界（仍未完成）

- 只开放了**第一个**可编辑无约束直线草图；没有草图列表/多草图选择 UI，没有重命名/新建/删除/约束编辑；仍有 arc/through 限制。
- 只读展示只覆盖**一个可见的普通直线快照**；含弧/圆/through 的轮廓仍拒绝打开（`refusedArc=1`）；没有草图列表/多草图切换 UI，没有真实一般 A 文件的人工/自动回放（探针用被引用矩形验证了只读路径）。
- 被 feature 引用的草图仍不可编辑（只读）；不能把“打开只读矩形”当成完整通用工程读写安全；仍需要只读约束/弧显示、多草图选择与完整往返。
- Android 画布仍是 M2 最小直线拖动；没有 Android 实体触笔、多选/弧/笔迹/数值/三维编辑 UI、真实工程完整往返或人工验收；本轮只在 Android 模拟器验证。
- 没有修改 iPad 端；Q01–Q06 其余项、人工 A/B/系统 picker/强杀/异构 CAD 内核仍未完成。
