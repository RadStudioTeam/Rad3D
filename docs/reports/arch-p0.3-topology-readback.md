# ARCH-P0.3 补充：拓扑与尺寸夹具复现

2026-12-27。基线为 `19f3eaf` 加当前未提交工作区（含已提交在本工作区日志中的首轮 T2/T3/T7 样件与引用安全修改）。首轮复现阶段只增加主机夹具和诊断，不改变生产重建、几何或保存行为；随后根据本夹具复现的两项缺口完成 ARCH-P1.2 修复，见文末。环境：macOS Apple Silicon，AppleClang 21.0.0，OCCT 8.0.2，RapidJSON 1.1.0。

首轮样件见 [T2 单孔 STEP 反例与首轮 T3/T7 记录](arch-p0.3-hole.md)。该记录已修复放样截面换序、曲面引用与下游交付状态检查；本夹具针对剩下的草图形取舍和直边引用路径。

## 交付物

- 新增 [tests/topology_readback.cpp](../../tests/core/topology_readback.cpp)，在 [根 CMakeLists](../../CMakeLists.txt) 登记为 `geometry.topology_readback`。共 122 个断言，退出码 0。
- 夹具覆盖 T1 对照、T2 错孔位、T3 轮廓重排/边界变化/拆边/插入相似面/支撑面变化、T7 v1–v6 回读及未来版本拒绝。
- `KNOWN-GAP` 断言记录当前缺陷行为；修复缺陷时必须把对应断言翻转为拒绝，不得沿用本报告的当前行为。

## 复现结果

| 场景 | 输入与观察 | 分类 |
|---|---|---|
| T1 对照 | 80×50×6 板，中心 (20,15)、直径 10 通孔：体积 `6×(4000−25π)`。厚度改 6→8 后体积 `8×(4000−25π)`，XY 外形、孔中心/直径不变，圆边 z 从 {0,6} 变 {0,8} | 通过 |
| T2 错孔位 | 同外形、同体积、同包围盒、同直径，只把孔镜像到 (60,15)：体积/包围盒检查会通过；夹具从圆边测得实际中心 (60,15)、直径 10，与期望 (20,15) 差 40 mm，明确拒绝 | 夹具通过；产品尚无独立孔位验收门槛 |
| T3 重排轮廓 | 两个相同 10×10 轮廓分处 x=0..10 与 x=20..30，选区 `cell={0}` 拉伸 5 mm（中心 x=5，500 mm³）。交换两个轮廓后 `putSketch` 标记 `needsRebuild`，旧实体仍 x=5；`rebuildFeatureHistory` **成功且无歧义诊断**，实体静默移到 x=25（仍 500 mm³），记录一个撤销步并清干净标记 | **缺陷已复现**：`Feature.cell` 只存零基轮廓编号，重排后仍指向索引 0 |
| T3 轮廓边界变化对照 | 将第二轮廓改为与第一轮廓重叠：重建失败并给出区域相关诊断，旧实体 x=5、revision、历史步数不变，特征 broken 且保持待重建；撤销恢复原草图和干净状态 | 现有边界变化拦截有效 |
| T3 拆边守卫 | 20×20×10 方块竖边 z=0..10 做半径 2 圆角并记录完整直边引用；上游 XZ 面通切圆缺口把该边拆为 z=0..3 与 z=7..10 两段（`4000−40π` mm³）。重建在 Feature #3 失败，错误文本是圆角几何失败而非“边引用歧义”；旧实体、revision、历史步数保持，特征 #3 broken。重选 z=0..3 短边并把半径改 0.5 后恢复成功，体积减去单段圆角值，增加一个撤销步；撤销/重做分别回到缺口模型和恢复结果 | 失败关闭但诊断间接 |
| T3 拆边缺陷 | 同样构造、圆角半径 0.5：重建**成功**，旧完整边引用匹配到两段共线边之一，只给单段加圆角（体积是单段圆角值而非两段），broken=false，无诊断 | **缺陷已复现**：直边匹配计算了候选 span 外的 overshoot 分数，却从未把总分与容差比较；并列时取较小边号 |
| T3 插入相似面对照 | 叠放两块同 XY 锚点、法向 +Z 的方块；位于两平面之间、非精确匹配的支撑指纹使 `resolveSketchSupport` 返回 “support face is ambiguous after rebuild”；改到精确同平面候选后唯一解析 | 支撑面解析器按预期拒绝歧义 |
| T3 插入相似面（面编号工具） | 10×10×10 方块 → XZ 面通切中层（两个 10×10×4，共 800 mm³）→ 下方 +Z 面 PushPull +1（900 mm³）。把通切草图改成两条切片，产生多个同锚点 +Z 面后重建：失败于 Feature #3，错误文本为 PushPull 几何失败，未指明相似面歧义；旧 900 mm³ 实体、revision、历史步数保持，特征 #3 broken、待重建保持。撤销一次恢复单切片草图和干净历史 | 失败关闭但诊断间接（KNOWN-GAP） |
| T3 支撑面变化/丢失 | 40×30×10 底座顶面绑定盲孔草图（深 4）。对照：高度 10→20，支撑面随法向滑动，体积 `40×30×20−25π×4` 正确。改底座草图为 30×30 后顶面锚点由 (20,15) 变 (15,15)：重建在 Feature #2 报 `support face`，旧模型、revision、历史步数保持，特征 #2 broken、待重建保持。用新顶面重新绑定草图并 `updateFeatureSketch` 恢复为 `30×30×10−25π×4`，增加一个撤销步；撤销/重做分别回到旧模型+待重建与恢复结果 | 通过：失败节点可定位、旧模型保留、可重选恢复 |
| T7 旧工程回读 | `tests/fixtures/v1..v6` 的 12 个既有夹具（精确体、网格、纯草图、约束）逐一只读打开；版本与 `files::inspect` 一致；另存独立副本后原文件字节不变，副本保有实体/草图数量和精确体积/网格三角数 | 通过（既有夹具） |
| T7 未知未来版本 | 用归档工具把 v6 manifest 的 `schemaVersion` 改为 23：`files::open` 拒绝，`files::inspect` 无效，归档字节不变 | 通过 |

## 实际命令与结果

```sh
cmake -S . -B build/docs-host
cmake --build build/docs-host --parallel 4
./build/docs-host/rad3d_topology_readback_test
# PASS topologyReadback t1=1 t2=1 t3ReorderKnownGap=1 t3BoundaryControl=1 t3SplitGuard=1
#      t3SplitKnownGap=1 t3SplitRecovery=1 t3SimilarFaceGuard=1 t3SupportGuard=1
#      t3SupportRecovery=1 legacyFixtures=12 futureRejected=1
# topologyReadback assertions=122
ctest --test-dir build/docs-host --output-on-failure --no-tests=error
# 41/41 通过（新增 geometry.topology_readback 后由首轮的 40 项变为 41 项）
```

首轮已有 T2 的 Gmsh 独立 STEP 回读、T7 的其它格式/磁盘故障用例和两端模拟器回归分别见 [首轮记录](arch-p0.3-hole.md)；它们不覆盖本轮新增的草图选区重排和拆边反例。

## 缺陷与后续

1. **轮廓重排静默改目标**（高）：`Feature.cell` 只以轮廓索引记录选区；两个同面积轮廓交换后成功移动到另一位置。修复应保存稳定轮廓身份/指纹或在重建时拒绝不唯一映射，并保留旧模型、失败节点与重选恢复路径。工作项记入 [执行计划 ARCH-P1.2](../engineering/plan.md)。
2. **拆边静默选一段**（高）：直边引用匹配未拒绝越出候选 span 的旧引用；半径 0.5 时静默应用到两段共线边之一。修复需对拆边候选判定唯一匹配/超范围并拒绝，保留旧模型、可重选。
3. **相似面歧义诊断仍间接**（中）：面编号工具将相似面插入报为 PushPull 几何失败；支撑面解析器已有显式 ambiguous 诊断。后续统一为可定位的引用错误并给重选路径。

上述为复现阶段，随后完成的 ARCH-P1.2 修复见下节。真机、写盘中断、Android 完整界面与加工验证仍未覆盖。

## ARCH-P1.2 修复记录（后续补记）

上面的夹具先按修复前行为记录复现结果；随后修复以下两项并更新断言。历史复现结论保留不改写。

- **草图选区身份**：在 `core/document/document.cpp` 将原放样换序检查泛化为 `sketchReferenceError`。对 `SketchForm` 的非空 `cell` / 旧 `regions` 选区以及 `Loft` / `Sweep` 的 `profileA` / `profileB`，逐个核对旧选中轮廓在替换草图中的同一索引几何或可唯一追踪：若原轮廓被移到其他索引、替换轮廓占用了原索引而旧几何只出现在别处，`putSketch` / `replaceSketch` / `updateFeatureSketch` 在写入或重建前拒绝并给出带特征编号的 `... reference is ambiguous; reselect ...`。同索引的形状编辑（例如 10×10→15×10，或扫掠路径 10→12 mm）仍允许并正常重建；失败不改变草图、实体、revision 或撤销栈。新建 `Sweep` 夹具：10 mm 路径交换后 `putSketch` 被拒绝（`Sweep #1`），同索引改 12 mm 控制组重建为 48π mm³。旧 `Feature.regions` 的选区索引换序也被拒绝，同索引区域缩放仍重建为 750 mm³。
- **直边引用越界**：`matchEdgeReference` 现有 overshoot/垂直偏差总分若超过 `kEdgeTolerance`（0.05 mm）就拒绝候选，不再把旧 z=0..10 完整边匹配到任一拆边片段。半径 2 与 0.5 两种拆边反例都在 Feature #3 报 `Edge reference lost: edgeRef[0] ...`，旧缺口实体、revision、撤销步数保持；重选 z=0..3 短边并改半径 0.5 后恢复成功，撤销/重做仍符合预期。
- **相似面歧义诊断**：`matchFaceFingerprint` 不再在多个同法向同锚点候选间按旧编号兜底；精确同平面唯一候选或唯一锚点候选仍可映射，否则报 `面引用已失效或存在歧义，请重新指定 (Face reference ambiguous or lost after upstream topology change)`。通过 `updateFeatureSketch` 替换为两切片草图的新反例现在于 Feature #3 得到该显式引用诊断，不再落到 PushPull 几何失败；失败在写入前返回，旧实体 900 mm³、草图、revision、历史与 broken 标记全部不变。
- **回归**：更新 [tests/topology_readback.cpp](../../tests/core/topology_readback.cpp)，原 `KNOWN-GAP` 断言改为拒绝断言，并增加同索引缩放控制组（15×10→750 mm³、两次撤销恢复原状）、扫掠路径换序/长度控制组及旧 `regions` 选区控制组。`cmake --build build/docs-host --parallel 4` 后 `ctest --test-dir build/docs-host --output-on-failure --no-tests=error` 为 **41/41 通过**；`ctest --test-dir build/docs-quickstart` 为 **7/7 通过**。夹具当前 125 个断言，通过摘要含 `t3ReorderGuard=1 t3ReorderResize=1 t3RegionsGuard=1 t3SweepGuard=1 t3SplitGuard=1 t3SplitSmallGuard=1 t3SplitRecovery=1 t3SimilarFaceGuard=1`。
- **iPad 回归**：`./scripts/build-ipad.sh iphonesimulator` 后 `./scripts/test-ipad.sh` 退出 0，含 `PASS pendingRebuild`、完整 UI flow、文档路由和独立 STEP/STL 回读；未在模拟器界面手工操作这两个新反例。
- **Android 回归**：`./scripts/build-android.sh app` 后 `./scripts/test-android.sh` 退出 0，Android 15 arm64 AVD 的 M2/M3/M4 探针与合成直线界面用例通过；未覆盖实体触笔或界面手工重排/拆边操作。
- 最终引用唯一性改动（含扫掠轮廓、旧 regions 选区与相似面诊断）后又重跑上述 iPad（25 个 PASS 阶段、exit 0）与 Android（exit 0）回归及主机 41/41；主机 `geometry.topology_readback` 为 125 个断言。
- 未改文件格式或 C ABI。回退两项修复时须保留本夹具的拒绝断言并同步恢复 `KNOWN-GAP` 记录，不得把旧行为当通过。
