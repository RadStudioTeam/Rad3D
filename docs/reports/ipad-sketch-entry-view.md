# iPad 草图进入、手指选平面与视图回正（2026-12-24）

## 需求

- 进入草图（选择草图平面）时允许手指与 Apple Pencil 点按。
- 点按草图平面进入草图时增加过渡动画，并把草图坐标原点移到屏幕中央。
- 画布被旋转后，在顶部中间提供「回正」；回正只恢复直立方向，不丢平移和缩放。

## 操作与命中优先级

- **选平面**：`PlateView` 的手指单击路径（`clearIfBlank` → `handleDirectTap`）与 Pencil 的 `selectAtTap` 都调用 `chooseSketchPlane(at:)`。优先命中最近交点的基准面（`hitConstructionPlane`，XY/XZ/YZ 射线-平面求交），其次命中平面实体面（`planeTarget` → `pick` + 法向检查），未命中只清除选择；没有新增另一套几何判断。悬停预亮仍只来自 Pencil 的 hover。
- **画布内**：进入草图后几何选取、绘制和拖动仍只用 Pencil；手指继续负责平移、旋转、缩放和点空白清除选择。选平面是本轮唯一的「专用目标允许手指」入口，详见 [交互规则](../06-interaction-rules.md#基础手势与非模态编辑)。

## 原点居中与平面翻入动画

- `newSketch` 调 `Draft.centerOnSketchOrigin()`：把 U=0、V=0 对应的视图坐标放到画布中心（`center = .zero`、`offset = .zero`、`rotation = 0`），仍按参考轮廓相对原点的最大范围计算 `scale`（空草图 scale=1），因此零件再大也能在居中后看到。
- 选平面时记录该平面在 3D 视口中的投影四角：基准面复用 `SketchOverlay` 的 XY/XZ/YZ ±e 矩形；实体平面由 `SceneMesh.faceQuadCorners` 在草图平面 U/V 基内取该面的包围四角。`SketchPlaneEntryAnimation` 只保存这两个视图数据。
- **翻转（0.36 s）**：`SketchPlaneEntryOverlay` 把所选平面的四个投影角插值到画布中央、保持原长宽比的屏幕对齐矩形；填充透明度从 0.38 渐增到 0.94，青色边线和内部网格随翻转收拢。是同一个平面在移动、转正，不是 3D/2D 两张画面的渐入渐出。
- **换场与放大渐出（0.32 s）**：翻转结束后才 `newSketch` 把画布换成原点居中的草图；`SketchPad.onAppear` 在草图真正出现时把 entry 切为 `.reveal`，从对齐矩形绕画布中心放大到 1.9 倍并同时把填充/边线渐出到 0，露出草图网格。revelation 计时绑定在出现之后，避免 SwiftUI 提交延迟把渐出提前播完。
- 开启「减少动态效果」时跳过整段动画并直接落到最终状态。`editSketch`（对象列表重进已有草图）沿用原有 fit-to-content，不播放进入动画。动画只改 `center/offset/scale/rotation` 等视图字段和临时 overlay，不写文档、不占撤销、不影响保存，也不打断草图笔迹。

## 视图回正

- `Draft.normalizedViewRotation` 把任意累计角度折叠到 (-π, π]；`isViewRotated` 只在绝对值大于 0.25° 时为真，因此 2π 整圈、旋转回原来的直立方向会隐藏按钮。
- `ContentView` 在画布顶部中间叠加胶囊按钮：`arrow.counterclockwise` +「回正」+ 当前绝对角度；`resetSketchViewRotation` 只调 `realignView()`（`rotation = 0`），保留 `center` / `offset` / `scale`，并同步 `lastStableDraft`。不做文档写入、不改选择、不退出草图。
- 既有的右侧「适配」仍会同时重置旋转、平移并 fit 内容；本按钮只处理方向。

## 最小失败样例与验收

- 未命中：平面模式手指点空白 → 只清选择，不创建草图、不写历史。
- 原点样例：空平面 `center` 从默认 (30,20) 变为 (0,0)，`scale` 保持 1；带 (100,60) 轮廓时 scale=88/200。
- 回正样例：rotation = π/2 → 显示；点回正后 `center` / `offset` / `scale` 不变、`rotation = 0`；rotation = 2π → 不显示。
- 自动验证：`--verify-kernel` 的 `SketchSurface.verifySketchEntryView()`（含屏幕对齐矩形：居中、1:1 与 2:1 长宽比、角点匹配无半圈翻转）；`--verify-kernel` 的 Metal 拾取报告 `directPlane=true faceQuad=true`（顶面 80×50 四角）；`--verify-ui-flow` 报告 `entryOriginCentre=ok viewRealign=ok`。
- 本轮实际运行 `./scripts/test-ipad.sh`（iPad A16 模拟器，iPadOS 27.3）整套通过：kernel、reopen、fileDelivery、generalModeling、crashResume、undoDepth、frameRate、startupProbe、memoryProbe、stepImport、ui-flow 和独立 STL/STEP 回读均 PASS。ui-flow 输出 `entryOriginCentre=ok viewRealign=ok`，pick 输出 `directPlane=true`。同期另一个会话之后又编辑并重建了工程；在该最新二进制上重新运行了 kernel、pick、ui-flow，均 PASS。运行期间曾发生并发重装更换模拟器数据容器路径，使一次 `test-ipad.sh` 在等待 stepImport 报告时中止；这不是产品失败，重装有所有权的应用后可直接复跑。
- `--show-sketch-rotated` 展示图（模拟器，旋转 30°）：[ipad-sketch-rotated.png](../references/ipad-sketch-rotated.png)。截图中坐标网格原点位于画布中央，顶部中央显示「回正 30°」。
- `--show-plane-entry` 启动参数和模拟器录屏抽帧展示了 3D 平面→屏幕对齐→放大渐出→原点居中的草图（见 [ipad-sketch-entry-flip.png](../references/ipad-sketch-entry-flip.png)）；录屏同时也证实翻转结束后到草图视图构建完成之间，模拟器上有约 0.3 s 的暂停。该暂停不丢帧、不影响最终状态；真机上的时长待实测。
- 未验证：真人手指/Pencil 在选平面时的手感、进入动画在真机上的实际观感与帧率、旋转手势后按回正的触控命中。自动夹具是状态与命中数学验证，不替代人工触控验收。
