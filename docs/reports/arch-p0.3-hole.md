# ARCH-P0.3 / P1 · T2 单孔 STEP 反例

基线为 19f3eaf 与本地未提交工作区。执行 `cmake --build build/docs-host --parallel 4` 和 `ctest --test-dir build/docs-host --output-on-failure --no-tests=error`，40/40 通过。geometry.step_import 在构建目录中生成三份独立 STEP 样件。执行 `bash scripts/test-step-hole.sh build/docs-host`，Gmsh 4.15.2 回读通过。

- 固定 80 × 50 mm、孔心 (20,15) mm、直径 10 mm，厚度 6 和 8 mm 分别验收。两端圆边中心、直径与端面 Z 误差上限均 0.01 mm，另查轴线 10%、50%、90% 位置是否被实体占据。
- 将 6 mm 板的孔移动至 (60,15)。整体检查仍通过，体积 23528.7611 mm³。启用孔位检查后，实测 X 为 60 mm，预期 20 mm，按指定原因拒绝。脚本只接受孔边测量失败作为反例证据。
- 适用范围为单一圆柱壁、上下完整圆边的平板。分段边、多个孔及复杂曲面未覆盖。两种厚度分别建模，未证明参数化修改后仍保留引用。主机回读不代表移动 UI、远程 CI 或加工签收。

## T3 放样截面重排

在 Z=0 和 10 mm 两层各放置两个 10 × 10 mm 矩形，左下角分别为 (0,0) 和 (30,0)，放样第二个矩形。交换任一层两轮廓，原数组编号仍有效。修复前 geometry.features_io 在“loft refuses swapped contours in either section”失败，原实现接受了错位截面。

在 putSketch、replaceSketch、updateFeatureSketch 写入或重建前，对记录的放样截面做有序几何比对。原截面被移到其他槽位、旧邻居替换了当前截面或数量和选中几何同时变化时拒绝，提示特征编号与重选。失败保持版本、历史、草图、待重建状态及 1000 mm³ 体积。只将上截面加宽至 15 mm 时成功得到 1250 mm³，一次撤销恢复 1000 mm³。

修复后执行 `cmake --build build/docs-host --parallel 4` 和 `ctest --test-dir build/docs-host --output-on-failure --no-tests=error`，40/40 通过。已有 build/interaction 的 7 项测试通过。该防护不改变文件格式，不能识别所有同时变形并换序的轮廓，尚未建立持久轮廓身份。非平面引用和拆分反例另验。回退需保留反例并限制歧义截面写入。

移动回归重跑（首次沙箱限制 Xcode 缓存和 Gradle 本地套接字，授权后通过）：

- `./scripts/build-ipad.sh iphonesimulator` 与 `./scripts/test-ipad.sh` 退出 0，包含性能、中英文路由、独立 STEP 回读。日志位于 build/t3-ipad-retry.log。
- `./scripts/build-android.sh app` 与 `./scripts/test-android.sh` 通过 Android 15 arm64 AVD 的 M2、M3、M4 探针及合成直线交互。
- 上述为平台回归。未在移动界面直接操作双截面重排，未执行真机与人工验收。

## T3 · 双孔板曲面重排和放样轮廓拆分

- 双孔板为 80 × 50 × 10 mm，孔心分别在 (20,15)、(60,15)，半径 5 mm。偏移一个孔壁 1 mm 后，交换两个孔并沿 Y 移动 2 mm。修复前 geometry.features_io 的不同孔壁拒绝断言失败。原预演提前覆盖了旧草图，且面编号合法便允许复用曲面。
- 现在先保留原草图几何，独立重放得到特征执行前的实体。对未显式更换的曲面引用比较曲面类型、方向、世界包围盒、面积及面质心。只接受唯一匹配。位置比较阈值 1e-6 mm，面积差上限为原面积与 1 mm² 较大值的百万分之一。这是保守的几何匹配策略，不证明拓扑谱系。移动或改尺寸的曲面可能需要重选，缺少可靠旧形状时拒绝沿用原偏移选择。
- 只换序不移孔的对照组允许重建。用布尔交集与两体体积核对同一孔壁，误差小于 1e-5 mm³。换序并移动孔心时返回 Feature #2，版本与历史不变。
- 另存并重开双截面放样，把选中截面沿 X 拆为两个相距 2 mm 的矩形。拒绝接受任一碎片，诊断定位 Loft #1，原草图、体积、版本和历史保持不变，原配方仍可再次重建。
- 主机重新构建 build/docs-host 后 CTest 40/40 通过，包含 geometry.features_io。重建 build/interaction 后 7/7 通过。独立运行 bash scripts/test-step-hole.sh build/docs-host 通过。无工程格式或 C ABI 变更。若回退曲面匹配，应同时阻止不可靠的旧面编号继续交付。

## T7 · 历史工程与未知格式

复核现行 tests/fixtures 下 12 份 v1–v6 工程及主机测试断言。再次构建 build/docs-host 并执行完整 CTest，40/40 通过。

| 来源 | 证据与保护范围 |
|---|---|
| tests/sketch_objects.cpp | v1 网格、切除及空工程，v2 独立草图和切除，v3 样件与约束。另存 v7，核对源字节和对象 |
| tests/constraints_io.cpp | v4 原字节及约束迁移。原错误标签“未来版本 8”实际是缺少能力标志的畸形清单。保留该负例，新增带有效单位的 v999，核对拒绝原因为 schemaVersion range。写入前保留预期字节，拒绝打开后逐字节比较 |
| tests/features_io.cpp | v5、v6 保存重开、约束及历史重建，源文件字节不变 |
| tests/step_import.cpp | 英寸数据转毫米，单体与多体、过期版本、重开和原会话不变 |

以上不覆盖每种新 schema 组合或真实设备写盘中断。Android 15 arm64 模拟器执行 ./scripts/build-android.sh app 和 ./scripts/test-android.sh 通过，含混合工程保留、只读保护与合成直线交互。

本轮 iPad 重新执行 ./scripts/build-ipad.sh iphonesimulator、./scripts/test-ipad.sh，完整自检退出 0，含待重建拒绝、恢复、30 次撤销与重做、独立 STEP 回读及 STL 切片。随后 ./scripts/test-interop.sh 退出 0，双向工程互读通过，扫掠经 Android 回存后在 iPad 重建，体积从 125.663706 变为 282.743339 mm³，revision 3 → 4。日志为 build/t3-bore-{ipad,android,interop}.log。新曲面反例仅在主机直接验证。模拟器覆盖共享接口，未代表真机人工操作或正式候选签收。
