# iPad Beta · T3 明暗外观开发与验收

基线为 T0–T2 工作区，对应[语言、主题和打开计划](../engineering/ipad-language-theme-files.md)第 3 阶段。T4 全界面翻译单独验收。

## 行为约定

按交互规则第 7 节记录：

```text
需求及不变行为
外观提供跟随系统、亮色、暗色。新安装默认跟随系统；已写入的 appTheme=light/dark 保留；未知值回退跟随系统。手动模式忽略系统变化。草图、实体视口、浮动计算器、工具栏和项目管理使用同一外观。Pencil 选取、手指导航、空白取消、确认一次提交均不变。

操作序列与冲突优先级
根视图先解析实际外观，再绘制子视图。外观切换只刷新颜色、缓存 CGColor 和 Metal 帧，不重建工程、不重置相机。正在进行的预览、吸附和计算器输入保持原值。

新增或复用的图元能力、编辑意图与核心接口
不新增图元或核心接口。颜色集中在 SketchStyle，线宽、命中半径、约束状态含义和用户实体材质保持原值。

固定量 / 可变量 / 约束 / 吸附 / 退化条件
固定量：几何、选中 ID、草稿、输入值、正式 revision、撤销深度、相机。可变量：画布、网格、轴线、轮廓状态色、标注、计算器和工具栏颜色。未知外观样式拒绝应用，保留上一套完整颜色。

预览、取消、提交、撤销及旧版本处理
R3 圆角预览和计算器输入中切换外观不提交、不取消、不写撤销。确认仍只提交一次。

平台特有部分与无此设备能力时的路径
iPad 根视图读取系统 ColorScheme。跟随系统时不设置 preferredColorScheme。无系统外观变化时保持当前解析结果。

最小失败样例、期望几何、容差及历史变化
未知 appTheme、对比度不足、切换后画布仍停在旧底色、预览中切换改变体积或撤销深度，均视为失败。几何容差沿用既有自检。

执行的验证、未覆盖项、回退办法
见下文。失败时回退上一套完整 SketchStyle 外观，不留下部分控件旧主题。
```

## 实现

- [SketchStyle.swift](../../apps/ipad/Rad3D/DesignSystem/SketchStyle.swift) 增加 `AppThemePreference` 与明暗 token。根视图把解析后的外观写入 `SketchStyle.appearance`，并发出统一刷新通知。
- 设置菜单改为跟随系统、亮色、暗色。`@AppStorage("appTheme")` 默认 `system`。
- 草图画布取消强制深色。计算器取消局部 `.dark`。工具栏底色改走 `Chrome.railBackground`，前景改走 `Chrome.railIdleForeground`。
- [Viewport.swift](../../apps/ipad/Viewport/Viewport.swift) 按外观更新清屏色、网格、轴线和闲置边线；实体着色与用户材质保持原路径。外观变化只重绘，不重建网格或相机。
- 视角立方体随外观改面色和文字，避免亮色画布上残留深色控件。

真机 Debug 首次安装后启动即崩溃：`ContentView.canvas` 在实例化 SwiftUI 类型时栈溢出。已把画布拆成主视图、工具栏和浮动编辑三层，并在根视图做类型擦除。左右工具栏前景改走 `SketchStyle.Chrome.railIdleForeground`，避免亮色外观仍用白色图标。

## 自动验收与复现

环境为 iPad A16 模拟器、iOS 27.3、Xcode 27.3；真机为 iPad Air 11-inch (M4)、iPadOS 27.3.1。

| 检查 | 观察结果 |
|---|---|
| `python3 scripts/check-sketch-style.py` | 通过 |
| `./scripts/audit-ipad-q05.sh` | 通过。强制深色 0，外观选项存在，画布和计算器不再强制深色 |
| `ctest --test-dir build/mac --output-on-failure` | 40/40 |
| `ctest --test-dir build/interaction --output-on-failure` | 7/7 |
| `python3 -B tests/ipad_release_checks.py` | 5 组通过 |
| `RAD3D_REQUIRE_READBACK=1 ./scripts/test-ipad.sh A32E4085-8A5F-4BD9-AEE2-F47AB7F1E142` | 画布分层后复跑完整自检通过。kernel 含外观对比度；ui-flow 含 `appearance=1`。合成输入、拖动与切孔 P95 分别为 17.352、19.535、25.930 ms |
| `./scripts/audit-ipad-q05-runtime.sh` | 空闲套接字 10 次抽样为零。截图在 `build/t3-runtime` |
| `python3 scripts/check-ipad-beta.py build/iphoneos/apps/ipad/Release-iphoneos/Rad3D.app` | 无签名 Release 包通过 |
| `RAD3D_REQUIRE_READBACK=1 ./scripts/test-ipad-device.sh <UDID> <TEAM>` | 真机 Debug 自动套件通过。kernel、pick、reopen、fileDelivery、generalModeling、crashResume、undoDepth、frameRate、inputLatency、startupProbe、memoryProbe、stepImport、ui-flow（含 `appearance=1`）、documentRouting 均通过。合成输入、拖动与切孔 P95 分别为 16.880、16.764、14.433 ms。Bambu/Gmsh 回读 A、B 体积 23482.407105、7558.532 mm³。报告在本机 `build/ipad-device`，不入库设备标识 |

ui-flow 在尺寸计算器输入和 R3 圆角预览中切换亮/暗外观，核对相机、选择、草稿、输入值、预览体积、revision 和撤销深度不变。kernel 的 `appearanceFailure` 核对偏好解析、未知值回退、未指定外观拒绝，以及亮/暗文字 4.5:1、草图关键图形 3:1。暗色三维闲置边线仍贴在着色面上，沿用原 CAD 轮廓对比，不按画布底色考核。

模拟器截图：

- 亮色草图与计算器：`build/t3-runtime/light-pad.png`、`light-workspace.png`、`light-rotated.png`
- 暗色草图与计算器：`build/t3-runtime/dark-pad.png`、`dark-workspace.png`、`rotated.png`
- 亮色实体视口：`build/t3-runtime/light-3d-select.png`
- 跟随系统：模拟器当前为暗色，`system-light.png` 解析为暗色画布

Bambu Studio 切片通过，Gmsh 回读 A、B 各一个实体，体积分别为 23482.407105、7558.532 mm³。`./scripts/build-ipad.sh iphoneos` 生成无签名 Release 包后，用 `python3 scripts/check-ipad-beta.py` 核对。

真机冷启动截图见本机 `build/ipad-device-runtime/launch.png`：当前系统为亮色，跟随系统解析为亮色草图，工具栏文字可读。

## 未签收

- 真机前后台、系统动态切换、横竖屏、左右手和人工外观切换未做逐项人工记录。本次自动套件覆盖了合成输入下的外观切换断言。
- 真机 VoiceOver、Apple Pencil、TestFlight、远程 CI 未运行。
- T4 全界面翻译、T5 四种语言与外观组合验收另行跟进。
- 系统“文件”提供者与 T2 真机人工签收仍待办。
