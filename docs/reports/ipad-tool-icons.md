# iPad 语义工具图标 P0（2026-12-24）

## 方案确认

按「对象（2D 轮廓 / 3D 实体）+ 一个动作标记」重画应用内工具图标；不再按 SF Symbols 的现成名字凑图形。统一单色线性、24×24 网格、1.8 线宽、圆头圆角、最多两层；浅色线稿表示原对象，实线表示结果，3D 实体用闭合轮廓；选中态仍由按钮白底黑图标表达，右下角菜单三角仍独立叠加。只保留系统通用动作（关闭、确认、更多、返回、眼睛、文件夹等）使用 SF Symbols。

## 本轮落地（P0）

新增 [ToolIcons.swift](../../apps/ipad/Rad3D/DesignSystem/ToolIcons.swift)：`ToolIcon` 枚举 + `ToolIconView`（SwiftUI `Canvas`，`foregroundStyle` 着色）。`ToolRailItem`、`RailLabel` 和 `railLabel` 都识别 `ToolIcon.rawValue`；已替换原 `sketch.fillet` 特判路径。P0 共 12 个：

| 语义 | Token | 使用位置 |
| --- | --- | --- |
| 拉伸 | `rad3d.icon.extrude` | 草图、3D 的「拉伸」及成型菜单 |
| 推拉 | `rad3d.icon.pushPull` | 所选面的「推拉」 |
| 投影 | `rad3d.icon.project` | 草图「投影」 |
| 抽壳 | `rad3d.icon.shell` | 3D「抽壳」 |
| 偏移 | `rad3d.icon.offset` | 草图「偏移边」 |
| 圆角 | `rad3d.icon.fillet` | 草图圆角、3D 圆角、圆角/倒角分组 |
| 倒角 | `rad3d.icon.chamfer` | 3D 倒角 |
| 扫掠 | `rad3d.icon.sweep` | 3D「扫掠」 |
| 约束 | `rad3d.icon.constraint` | 右侧「约束设置」（两线 + 锁点） |
| 阵列（线性） | `rad3d.icon.arrayLinear` | 线性阵列状态的阵列入口 |
| 阵列（环形） | `rad3d.icon.arrayCircular` | 环形阵列状态的阵列入口 |
| 偏移面 | `rad3d.icon.offsetFace` | 3D「偏移面」 |

各图标语义：拉伸=平剖面+上提实心箭头；推拉=面+法向双箭头；投影=实体面→向下箭头→平面轮廓；抽壳=开口箱体+内壁；偏移=浅色原曲线→平行实线→外推箭头；圆角=直角变圆弧（原角浅色引导）；倒角=直角切 45°（原角浅色引导）；扫掠=截面圆沿曲线路径带箭头；约束=两平行线+锁；阵列=三重复元素+步进箭头 / 圆心环+三元素；偏移面=两层平行面+法向箭头。旧 SF 的 `cube.transparent`（投影/抽壳共用）、`square.on.square`（偏移）、`capsule`（圆角）、`square.bottomleft`（倒角）、`square.grid.3x2`（阵列）、`gearshape.fill`（约束）等歧义用法已从这些位置移除。

## 验证

- `cmake -S . -B build/iphonesimulator && cmake --build ... --target Rad3D` 通过（Xcode 新文件已加入 `apps/ipad/CMakeLists.txt`）。
- 模拟器 `--verify-kernel`、`--verify-kernel` 的 pick 报告（`directPlane=true faceQuad=true`）、`--verify-ui-flow` 全部通过。
- 模拟器截图：草图工具栏（`--show-constraints`）和 3D 工具栏（`--show-free`）中确认 投影、偏移边、圆角、阵列、约束设置、扫掠、圆角/倒角 等已换成新图形；渲染预览见 [rad3d-tool-icons-p0.png](../references/rad3d-tool-icons-p0.png)。
- **尚未迁移**：其余 34 个 SF Symbol 名称仍是原状（如 线弧、样条、矩形、圆、椭圆、多边形、槽、修剪、延伸、平移、旋转、镜像、尺寸、未闭合、适配、网格、吸附、对象列表、撤销等），属于下一批。未做真人盲测、真机外观对比。
