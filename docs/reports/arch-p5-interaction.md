# ARCH-P5 交互与跨端验收

[分阶段计划](../engineering/plan.md#arch-p5-交互与跨端)从 develop 的 `1a303a8` 开始。用 `python3 -B scripts/workspace-fingerprint.py` 标记每组工程输入。截图与日志保存在本地 build 的对应目录，合成触点和自动化回放不证明真人持笔手感。保留已有网站改动，不将测试工程、设备标识、签名材料或原始笔迹入库。

## P5.1 草图输入

- [SketchEditor](../../apps/ipad/Rad3D/Editor/Tools/Sketch/SketchEditor.swift) 只接收画布实测点及历史点，保持视口 point。按下时锁定笔、会话实例、修订、草图、工具和画布变换，UIKit 仍负责手柄与标注优先级。移动中不重选工具。普通笔迹保留 0.5 pt 采样间隔和 4 pt 轻点边界。抬笔按完整笔迹调用[共享识别适配器](../../apps/ipad/Rad3D/Editor/Tools/Sketch/PencilStroke.swift)。确认进入 P4 已有的提交路径，旧显示缓存不能直接提交。撤回前结束笔划，整体恢复触摸适配、识别、构建项和验证。
- 初版指纹 `68814b0935a65d614eb739af4e13786cc4f0185f3ce3f16fc63c3bc471f93585`，252 个输入。build/p51 的模拟器 Release 编译通过。重建 build/interaction 后 `ctest --test-dir build/interaction -R '^interaction\.' --no-tests=error --output-on-failure` 7/7。结构、草图样式、iPad 及共享文案检查通过。build/p50 部分基线截图只拍到启动画面，改用 build/p50b。

初版 `RAD3D_REQUIRE_GMSH=1 ./scripts/test-ipad.sh <专用模拟器>` 返回 0，见 build/p51/ipad.log。独立复核阻断了导航先行时的起笔、长按候选跨工程失效和多笔构造残留。返工版把导航状态接入按下和反向仲裁，长按醒来重新核对触点与上下文。多笔图形按工程、修订、草图、平面和工具保留世界坐标，正常移动视图可继续构造。新增双向互斥、画布变换失效及构造保留与取消验证。

复测指纹 `26a71a8907ec0a80ecc3fe653670d388c222fc988ad6be941cadb7c2a9935dde`，252 个输入。build/p51b 的 Release、共享 7/7、静态检查及同命令完整自检通过。含 stroke、jitter、arcLift、drag、首笔撤销、100→120 重建、双语文件与独立回读。输入、拖动、切削 P95 为 10.864 / 9.057 / 12.217 ms。竖屏对照 --show-rotated-dimensions 简中浅色、--show-inspector 英文深色、--show-ink 英文浅色和 --show-inspector --show-pad 简中深色，尺寸保持水平，空选无自由测量，选弧及原位键盘可见。既有中文点名仍出现英文。未测横屏、左右手和分屏组合。

独立只读复核通过。核对双向仲裁、长按失效、跨笔构造、完整自检、独立回读与截图，原阻断关闭。

## P5.2 画布与数值

[投影](../../apps/ipad/Rad3D/Editor/Tools/Sketch/Canvas/SketchProjection.swift) 统一世界坐标、旋转视口、手柄与标注向量的换算。[绘制器](../../apps/ipad/Rad3D/Editor/Tools/Sketch/Canvas/SketchRenderer.swift) 只接收投影与图元，生成路径、样条采样和坐标网格。画布负责叠层。DimensionPad 从 WorkspaceControls 移入 DesignSystem，原 Canvas/SketchFloatingLayout.swift 一并移动，保留表达式求值、定位和输入规则。同步调整 CMake 和样式扫描范围。回退要成组恢复前述路径与使用方。

build/p52 的新测试角度常量类型不明确，改为 CGFloat 后 build/p52b 完整自检通过。独立审查发现样条在绘制期间仍会吸附和读取旧轮廓。返工把样条反馈计算移至移动采样，按上下文读取，过期不再访问旧轮廓。保留既有扩展目标的样条模式。

复测指纹 `bd69cee6315742aed39e220601aa5fd07183986101a8c143a3025ce481bca798`，255 个输入。build/p52c Release、静态检查、共享 7/7、同 P5.1 完整模拟器脚本通过。verifyProjectionAndDrawing 核对四种旋转、三档缩放、非零原点、坐标和向量往返、直线与吸附样条重复绘制零写入、同修订换工程再绘制。P95 为 5.881 / 7.461 / 11.244 ms。复核同四组竖屏截图，选弧、尺寸、原位计算器及空选显隐与基线一致。右侧工具条自动淡出，未据此签收对比度和无障碍。

独立只读复核通过。核对样条失效、投影往返、计算器、布局与四张截图，原阻断关闭。

## P5.3 三维视口

按[工程地图](../engineering/structure.md)拆出手势、轻点状态、显示与标识绘制、GPU 拾取和共享选择适配。顶点、边、面依次延迟读取。轻点移动不超过 6 pt，第二次接触在 0.35 秒和 24 pt 以内保护双击。手指导航与笔编辑双向互斥。系统中断只还原已开始的拖动，替换正式快照时丢弃旧输入，不向新会话回调。撤回时一并恢复视口接线、选择与渲染文件、CMake 和自检。

首轮 build/p53 的模拟器脚本通过。只读审查发现新增断言在测试编译条件外，换快照和脱窗时相机状态未清。修正后指纹 `e2796246feffbe16e1f39fad459e529e6c9a1d6f658abba2c59ac8006b492eef`，260 个输入。build/p53b Release、同前四项静态检查、共享 7/7、完整 test-ipad.sh 与独立 STEP 回读通过。gestureMutex 和 smartPriority 均为 true，覆盖末点位移、折返、连续中断、跨快照相机重置、懒读取及真实 GPU 命中。输入、拖动和切割可见 P95 为 8.395 / 9.976 / 12.539 ms。复查前四组截图，另查中文亮色 --show-free --show-pull 和英文暗色 --show-free --show-face-idle，确认推拉 14 mm 原位控件与 6 mm 面高亮。

独立只读复核通过，确认编译条件、相机重置和脱窗清理已修复。真人触笔及真实系统中断另验。

## P5.4 Android 画布

[画布开发入口](../../apps/android/README.md#画布开发入口)说明输入、投影、绘制、编辑和验证边界。保留原包名、JNI、C ABI 和最小直线范围。切换前结束拖动，回退时一起恢复 SketchView、Activity、构建边界检查和自检标记。

在 Android 15 arm64 AVD 执行 `./scripts/build-android.sh app` 和 `./scripts/test-android.sh`，build/p54 初测通过。增加历史点时间倒退、末点正常的反例后在 build/p54b 复测，指纹 `1c4dbff43036213c894d79a82d28e4a53748db30a951e32b4d4dc0201f3411f6`，265 个输入。静态检查及共享 7/7 通过。触笔批次经 View 预览并提交到 (25, 12)，修订 3 → 4。取消、取消标志、换触点或工具、变换、重绑、乱序与第二触点后迟到抬笔不改点集。草图 1 → 2 → 1，中间只读且拒绝起笔。截图可见橙色线段及切换按钮。M3/M4 仍只验原生探针，未验实体触笔。

独立只读复核通过，核对两轮 AVD 日志、截图、共享回放及单次提交。

## P5.5 集成

复用 P5.4 的 265 输入指纹，未改工程输入。以下日志位于 build/p55，基准取[同机 P4.8](arch-p4-ipad.md)。工程回退可在 develop 上按 P5.4 至 P5.1 逆序撤回，仍用 P4 的 schema 23、引用版本 1 与现有 C ABI。先结束拖动和预览，保留正式工程与检查点，恢复构建清单及测试后重跑相同矩阵。

- 主机重建 build/arch-p-host 和 build/interaction，ctest 全部 43/43、单独 interaction 7/7。check-structure、check-sketch-style、check-ipad-i18n、check-i18n-keys 和 ipad_release_checks.py 五例通过。
- T3 核对 dependencies、topology_readback、transactions 与双语 rebind。歧义、取消、确认、重开与撤销重做均通过。T6 对照前三阶段，复跑 GPU 拾取和交互自检。Android 重新构建并运行 test-android.sh，触笔、只读和原生探针通过。两端功能范围仍不同。
- T7 覆盖 files、projects、beta_storage、recovery、step_import 与两端平台探针。主机执行 test-step-hole.sh 和 test-transaction-delivery.sh，孔位与镜像拒绝、Gmsh 回读及 STL 闭合方向通过。iPad 恢复检查点后体积约 27396.142 mm³，导出成功。未注入真实设备磁盘满。
- T8 复用 P4 主机临时 C++ 阵列探针，37 × 27 联动阵列共 1000 轮廓，越限不写、撤销、重做和重开通过。首次沙箱禁止 time 读取资源计数，复测 grid.log 重开 5.345 ms、总计 53.663 ms、最大常驻 15,646,720 字节。与移动端渲染分开记录。

### 三轮性能

专用 iPad 模拟器 Release 执行 test-ipad.sh，M4 Debug 设备测试版执行 test-ipad-device.sh，均完成独立回读。各自追加两轮 --verify-input-latency，逐轮用 check-ipad-perf.py 核对每项 100 个样本。单位 ms。

| 平台 | 输入帧 P95 | 拖动预览 P95 | 切割可见 P95 | 三轮拖动最大值 |
|---|---|---|---|---|
| M4 | 14.852 / 14.944 / 14.944 | 15.393 / 15.419 / 15.389 | 15.162 / 15.210 / 15.203 | 30.837 |
| 模拟器 | 5.401 / 7.077 / 5.019 | 8.223 / 6.975 / 7.614 | 10.276 / 10.154 / 10.290 | 20.010 |

全部通过原有门槛。相比 P4，M4 小模型帧 P95 保持 16.9 ms，普通打开保持 17 ms，12 体常驻峰值从 107.8 到 107.9 MB。模拟器本轮对应 12.0 ms、28 ms、278.9 MB。合成性能与真实笔尖延迟分开，不能保证每一帧都在预算内。

### 连续混合长稳和跨端回存

分别执行 test-ipad-soak.sh 和 test-ipad-simulator-soak.sh，均指定 1800 秒。两端均通过自动保存 5 秒、连续撤销与重做各 30 次及内存平台期检查。

| 平台 | 秒 / 编辑 | 最长操作组 / 自动保存秒 | 重开 / 导出回读 / 恢复核对 | 中段 / 后段物理内存均值 MB | 结束历史步 / 字节 |
|---|---|---|---|---|---|
| M4 | 1806.19 / 1639 | 15.282 / 0.366 | 281 / 153 / 164 | 262.44 / 252.61 | 50 / 51777600 |
| 模拟器 | 1802.36 / 2869 | 10.029 / 0.297 | 316 / 159 / 174 | 95.63 / 107.97 | 50 / 88378640 |

M4 长历史操作组仍可能超过 15 秒。生命周期通知为模拟，未验真实系统强杀。另跑 test-ipad-frame-large.sh 60 秒，合成相机、99750 三角形、60.0 FPS、帧 P95 17.0 ms。复用 test-ipad-device.sh 的 launch_test 和 read_report，在 general-modeling 后重启运行 crash-resume，首轮跨进程计时差为负，作废。改由单个 Python 进程用 perf_counter 包围启动至读取恢复导出回执，recovery2.log 为 1.685 秒。含启动、导出、轮询与传输，不能当作纯恢复耗时，缺同口径历史对照。

执行 `RAD3D_TX_HOST="$PWD/build/arch-p-host" IPAD_SIMULATOR=<专用模拟器> ./scripts/test-interop.sh`，双向板件通过，修订 3 体积 23482.407105 mm³。扫掠经 Android 回存再由 iPad 重建至 282.743339 mm³。TX12 整体与区域拉伸分别经两端回存，修订 2 体积 24000 mm³，回主机改厚 8 mm 成功。限原生文件往返，未验证 Android 完整编辑 UI。

P5.5 本地独立只读复核通过，确认工程指纹、主机与双端测试、真机长稳、跨端互读及提交边界。远程 CI 独立核对。

### 远程验收

develop 候选 `6118f271f2e6bede1eb000a5029f4250dbf02dbc` 提交后指纹仍为 `1c4dbff43036213c894d79a82d28e4a53748db30a951e32b4d4dc0201f3411f6`。[GitHub Actions 52578675585](https://github.com/RadStudioTeam/Rad3D/actions/runs/52578675585) 首轮共享交互与防护、Android 结构、网站构建、iPad 模拟器通过。前两轮核心和 Release、第三轮 Release 因托管 macOS ARM64 容量不足未取得执行器。逐轮核对检查注释，使用 `gh run rerun 52578675585 --failed --repo RadStudioTeam/Rad3D` 重试同一修订。第三轮核心通过，第四轮未签名 Release 通过，最终六项 success。未改工作流或阈值。保留网站工作区及 main，未签名分发，未启动 Beta。

独立只读终审核对了工程指纹、六项远程结果和此前五条容量取消记录，P5.1–P5.5 工程验收通过。
