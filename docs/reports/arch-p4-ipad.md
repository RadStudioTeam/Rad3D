# ARCH-P4 iPad 应用层验收

按[执行计划](../engineering/plan.md#arch-p4-ipad-应用层迁移)顺序复核。起点为 develop 的 `eb69c7d`。每组工作区指纹来自 `python3 -B scripts/workspace-fingerprint.py`，不含 Markdown 和网站。模拟器使用专用测试库，自动化回放不代表人工持笔。

## P4.1 工程切换

原路径直接向在用会话加载项目库文件。同一工程重开，旧任务仍持有同一 actor。将独立实例、同修订重开、损坏文件原件比对和空工程断言加入 verifyDocumentRouting。第一版测试局部变量重名，修正后用旧业务实现运行 `bash scripts/test-ipad-routing.sh <专用模拟器>`，英文场景实际返回 `FAIL documentRouting open instance reused`，见 build/p41before/routing。

变更限 iPad。工程准备使用新实例，系统导入仅持有私有暂存副本，打开或取消失败保留原工程。按发起者和快照身份拦截失效回执。文件格式、正式保存、STEP 追加语义和界面操作不变。撤回时先取消待确认的导入、释放私有副本，再整体回退协调器及其调用点、构建清单和对应断言。

复现使用 `cmake -S . -B build/iphonesimulator` 更新已有模拟器构建，`cmake --build build/iphonesimulator --config Release --target Rad3D --parallel 4`，在专用模拟器上安装该构建，运行双语路由脚本。另执行 `python3 -B scripts/check-structure.py` 与 `git diff --check`。

中间构建 build/p41 英文通过，中文在重名保存合并断言失败，无法由该回执确定是哪一项。保留原条件并拆分等待、错误提示和工程状态诊断。预审要求实际交付迟到的检查点结果，已补写入成功和模拟磁盘满的两份真实回执。先保持回执，重开同修订文件后再调用生产接收入口，核对恢复列表、修订和失败状态，另查旧快照配新 actor 和旧 actor 配新快照均过期。

复验指纹 `7a454fcb970158d547de4d29ccee8ef388e2b88aeff9f4f926cf4f1770823a82`。build/p41b 下 build 成功，routing、routing2、routing3 共三轮中英文路由和重绑全部通过，每轮两份 isolatedOpen=1 lateCheckpoint=1 和两份重绑成功回执。中间失败未再复现，保留为集成观察项。结构、iPad 多语言、差异空白检查通过。真机、跨端完整回归与长稳留在 P4.8。

独立只读复核通过。复核者核对了 243 文件指纹、三组共 12 份回执、原件保护和发布后副本归属，无阻断。

## P4.2 文档会话

工作区指纹 `8ee40901447150b1c9a92e78249d5677a97c28d54aa216142a93cc12b595091a`，244 个工程输入。DocumentSession actor 持有正式核心。PlateRecipe 只转换板件参数和命令。一个候选位置绑定请求、修订和展示快照，正式保存成功、换核心、取消和命令替换都会使原候选失效。confirm 精确匹配后采纳，保留无需预演的直接执行入口，工具调用点由后续阶段迁移。回退时还原会话实现、CMake 清单和调用类型，不更改工程格式。

按 P4.1 构建及安装。build/p42 的文件交付和内核通过。首次按独立运行标识直接启动 crash-resume，未生成检查点，报 no recovery snapshot on disk。按 scripts/test-ipad.sh 为一组进程设置同一个 SIMCTL_CHILD_RAD3D_RUN_ID，依次启动 --verify-kernel、--verify-reopen、--verify-file-delivery、--verify-pending-rebuild、--verify-general-modeling、--verify-crash-resume、--verify-undo-depth，再执行双语路由。build/p42retry 退出 0。sessionOwnership=1，旧候选替换、重复确认、保存、撤销后取消和重做保留通过。恢复体积 27396.1416 mm³，导出回读通过，独立历史测试撤销重做各 30 次。工程结构及 iPad 多语言检查通过。

独立只读复核通过。已复核同一指纹、单候选互斥、精确确认及 build/p42retry 全部回执，无阻断项。

## P4.3 发布与预演

初版 build/p43 自检通过，独立预审仍发现保存成功后配对预演显示未失效，以及同命令重发时旧清理任务可能丢弃新候选。未按初版签收。返工将模型、配对、拖动票据与来源会话绑定，取消只释放对应票据，确认单独移交候选。保存后重新预演活动输入，失败不清除原候选。正式写入经 EditorStore，视图不再分别替换正式会话和状态。模拟器与设备测试构建仍允许恢复合成工作区。

指纹 `8b78e07ee776537c77bf11b3d0f46946e64761ce224c556d70ba2278b38157df`，246 个输入。按 P4.1 构建，build/p43b 运行 kernel、general-modeling、crash-resume、undo-depth、ui-flow 和双语路由，退出 0。包含跨实例旧来源拒绝、同命令迟到清理、重复采纳、50 次连续预演、内存告警处理后重试、重名保存失败与成功重发、放样保存后重新预演及确认。恢复后导出通过，30 次撤销和重做通过，双语重绑通过。内存检查调用生产处理函数，未诱发系统内存耗尽。结构、样式、iPad 多语言通过。回退需同时还原正式发布点、预演协调器与会话票据。草图专用预演回执在 P4.6 验证。

返工通过独立只读复核。复核者确认指纹、全部回执、同命令重发及保存后放样采纳与撤销，无阻断。

## P4.4 拉伸

[ExtrusionTool](../../apps/ipad/Rad3D/Editor/Tools/Modeling/ExtrusionTool.swift) 接管草图与区域输入、附着面和有符号距离，保留显式切削和穿透的独立语义。模型经现有 formSketch 桥与 P3 已验证的窄分流执行。只有当前精确快照可确认，工具不直接修改几何。原有手柄、计算器、相机和撤销规则不变。若回退，先取消候选再还原输入映射，禁止对已提交命令二次执行。

首版错误显示未走本地化路径，测试变量与原夹具重名，修复后结构、样式、iPad 多语言与差异检查通过。指纹 `b27a1f933f40c20d18f04fce6ff4da6178a15cc10278227edf3bb5d234516d1e`。build/p44b 按 P4.1 重建并安装 Release，依序运行 general-modeling、crash-resume、undo-depth、ui-flow，退出 0。矩形沿负 Z 拉伸 6 mm，端面 z = −6，体积 24000 mm³，预演不增历史。零值与非有限输入拒绝。正向拉伸连续确认只增加一条历史，结果与展示快照同标识。另从草图路径验证撤销、重做和回存重开，exactExtrude=1、extrusionRoundTrip=1。未扩大 P3 内核适配范围。

独立只读复核通过。核对 247 个工程输入、草图及区域入口、正式采纳和四项回执，无阻断。

## P4.5 旋转

[RotationTool](../../apps/ipad/Rad3D/Editor/Tools/Modeling/RotationTool.swift) 管理草图绕 U 轴成形、实体绕坐标轴与单边旋转的初值、角度、轴选取和输入检查。失去选边时清除旧候选，曲边与跨轴轮廓的几何有效性仍由内核判断。未新增轴类型和手势。回退需同时撤回轴输入、选择同步和确认条件。

build/p45 初测通过，体积守恒无法区分旋转方向，补做包围盒和历史复位检查。指纹 `4cba17980efd401d45e73eaae9847ad215ff7b3595b9cfd2a17bb172336a3038`，248 个输入。build/p45b Release 依次通过 general-modeling、crash-resume、undo-depth、ui-flow。矩形 80 × 50 mm，360° 预演体积 200000π mm³，取消零写入。180° 实体绕 Z 轴 −90°，中心从 X=40 转到 Y=−40，横向半宽交换。两次撤销、一次重做，核对几何与中心。零角、超一周、非数值、无效坐标轴和移除边的确认被拒，revolveHistory=1、axisClear=1。样式及 iPad 多语言检查通过。

独立只读复核通过。核对最新包围盒断言、轴选择、角度边界、取消和四项回执，无阻断。

## P4.6 草图编辑

[SketchEditTool](../../apps/ipad/Rad3D/Editor/Tools/Sketch/SketchEditTool.swift) 绑定工程实例、已发布快照、修订和单次预演。轮廓和尺寸在确认时核对排序后的命令与票据，从同一个候选生成完整快照后再发布。取消、换工程、保存和内存告警使旧确认失效。笔迹和无需预演的编辑仍走 EditorStore 的单次写入。回退须一并撤回会话候选、工具接线和构建登记，先关闭活动编辑。未调整笔尖命中、求解器或绘制规则。

工作区指纹 `45eb31381835e93d6dd4b87c766ecb62744f58069e94589fd42f0ec3598883f5`，249 个输入。build/p46 的 Release、kernel、general-modeling、crash-resume、undo-depth、ui-flow 和双语 routing 通过。profileTools 覆盖相同修订切换、取代、命令不符和二次确认，平移后起点 −7，历史只增加一步。ui-flow 核对尺寸 100→120 及引用重建、撤销、笔迹队列。结构、草图样式和 iPad 文案静态检查通过。用 simctl launch 的 --show-rotated-dimensions、--show-inspector、--show-ink 分别截图。29.8° 下 60、R11、33.29 文字水平，选弧时显示半径、角度及弧长，空选直线无自由测量。中文界面选弧仍可见英文点名，未改变既有文案。未做人工 Pencil 验收。

`RAD3D_REQUIRE_GMSH=1 ./scripts/test-ipad.sh <专用模拟器>` 返回 0。build/p46/ipad.log 包含中英文 openurl、Bambu Studio 80 × 50 × 6 mm 单件切片和 Gmsh 两次回读，体积 23482.407105 与 7558.532 mm³。

独立只读复核通过。核对工作区指纹、候选过期与重复确认、完整自检、双语路由、性能门槛、独立回读及三张截图，无阻断。

## P4.7 历史与特征编辑

[HistoryTool](../../apps/ipad/Rad3D/Editor/Tools/Modeling/HistoryTool.swift) 统一首笔撤销与重做目标、特征列表可编辑范围、切换历史前清理和成功后刷新。特征入口核对列表所属工程快照，编辑仍须模型预演。EditorStore.history 先验证来源和方向，再使候选失效并向会话提交一次命令。失败不重发、不写检查点。撤回时一并恢复两个历史入口、列表和 EditorStore 的命令分派，清空在途任务。

指纹 `d7461adbd9a1399ca2449b780e0cf88badf5857e7013e48b2fc7c2745aae3db3`，250 个输入。build/p47 Release 成功。首轮把 kernel 放在 ui-flow 后，得到 FAIL recovery。kernel 要求测试库只有一个检查点，finishCheckpoint 返回全库列表，前序场景已写检查点。未修改二进制或断言。新测试库按 kernel、pending-rebuild、general-modeling、crash-resume、undo-depth、ui-flow 顺序运行，随后运行双语 routing，build/p47b 全部通过。核对旧预览在撤销重做后被拒，厚度 6→9→撤销→8 后无法重做，重开特征编号不变、体积 32000 mm³。30 次写入、撤销、重做通过，损坏特征恢复与首笔历史通过。结构、草图样式、多语言和差异空白检查通过。

独立只读复核通过。核对首笔、失效、损坏特征恢复、分叉重开及隔离复测七组回执，无阻断。

## P4.8 集成复验

沿用 P4.7 同一工作区指纹，日志位于 build/p48。未改变 schema 23、引用版本 1、公开 C ABI、STEP/STL 语义或发布配置。回退前保存工作，停止预演和自动任务。按历史、草图、旋转、拉伸、发布与预演、文档会话、工程切换逆序撤回对应实现和自检，构建清单与文件同步恢复。保留用户工程、检查点及其他工作区改动。

### 剩余入口与 P5 边界

- ContentView 的 session 和 committed 在正式版只读。工程替换由 ProjectCoordinator 准备，经 EditorStore.install 发布。Verification 仍允许合成会话注入，不能作为正式写入口。
- EditorStore 处理草图、实体、特征编辑、历史及 STEP 追加。DocumentSession 管理私有桥接对象、候选与正式替换。PlateRecipe 继续承载旧板件命令参数。配对、拖动和其余建模参数界面仍由 ContentView 编排，未把全部操作改写成 P3 事务，未引入产品内 Agent。
- 正式保存、另存、导出、检查点及恢复仍走工程层和会话的专用文件路径，磁盘错误不得重发编辑。ProjectStorage 持有文件管理职责。
- P5 接手原草图画布笔迹、手势仲裁、拾取与绘制拆分、DimensionPad 展示及 Android 适配。保留本轮票据和会话边界。T6 仅覆盖自动回放、选择、空白、标注、手柄及取消探针，仍需人工 Pencil、手指互斥和 Android 实体触笔验证。未签收产品级交互或 Beta。

### 主机和跨端输入

- 设 MACOSX_DEPLOYMENT_TARGET=26.0。`cmake --build build/arch-p-host --parallel 5` 后 `ctest --test-dir build/arch-p-host -j3 --output-on-failure --no-tests=error` 43/43。另建 build/interaction 后运行 interaction.* 7/7。结构、样式、iPad 及共享文案、发布脚本 5/5 和 diff 检查通过。
- `bash scripts/test-step-hole.sh build/arch-p-host`、`bash scripts/test-transaction-delivery.sh build/arch-p-host` 通过。T1 沿用 P3 固定加孔计划和撤销，6/8 mm 两档输出通过独立检查。T5 的候选、工程切换和历史见上文，第二步失败由主机事务用例覆盖。
- T8 额外主机探针用 tests/core/verify.cpp 的 80 × 50 外框和半径 5 圆。对轮廓 1 调 rad3d_sketch_next 的 linked linearPattern，间距 100、60 mm。最初 100 × 10 加外框超过 1000 条上限，重测确认拒绝且修订与 JSON 不变。37 × 27 加外框恰好 1000 条，历史一步，撤销、重做、保存重开前后 JSON 一致。build/p48/grid.cpp 和 grid.log 为本地临时探针，单次打开含 JSON 核对 4.95 ms，峰值常驻 15695872 字节。仅主机数据，无同条件阵列性能基线。
- `./scripts/build-android.sh app` 和 `./scripts/test-android.sh` 在 API 35 AVD 通过，含 M2 草图切换、只读保护及 M3/M4 原生探针。

### iPad 回归和性能

- 模拟器 Release 使用 build/p47 的同指纹二进制，`RAD3D_REQUIRE_GMSH=1 ./scripts/test-ipad.sh <专用模拟器>`。首次与 Android 和真机编译并行，英文重选超过 40 秒，事后找到内容为 PASS 的迟到回执。第二次两种语言重选通过，中文 openurl 测试库等待超时，截图为首页，未确认根因。重启专用模拟器，脚本和时限均未改变，第三次全量通过，含中英 openurl 和双语重选。分别见 ipad.log、late.log、ipad2.log、ipad3.log。
- M4 Debug，RAD3D_DEVICE_TEST。运行 `./scripts/test-ipad-device.sh <设备> <团队>`，首次安装和夹具传输后被系统以 Locked 拒绝启动。解锁后用已有安装包和新测试编号，从第 35 行开始复跑所有测试，device-test.log 通过。设备和模拟器均通过 Bambu Studio 单件切片及 Gmsh 两份 STEP 回读。T7 还覆盖主机文件格式拒绝、模拟磁盘满、检查点恢复、草图和多实体回读。
- 首轮全量回执和两次单独 --verify-input-latency 各由 `python3 -B scripts/check-ipad-perf.py` 核对。每轮 100 笔、6000 预演采样。下表为 P95，单位 ms，门槛 30 / 50 / 300。追加日志 device-perf.log、sim-perf.log。

| 平台 | 输入 | 拖动 | 切削 |
|---|---|---|---|
| M4 | 14.884 / 14.996 / 14.878 | 15.477 / 15.439 / 15.407 | 15.197 / 15.212 / 15.220 |
| 模拟器 | 6.577 / 6.566 / 6.300 | 15.193 / 7.198 / 7.184 | 18.536 / 10.487 / 9.878 |

M4 对照 P3 同机脚本，小模型帧 P95 从 16.8 到 16.9 ms，打开 16 到 17 ms，12 体峰值常驻 105.4 到 107.8 MB。模拟器对应 10.4 ms、34 ms、280.6 MB。模拟器首轮完整通过时拖动最大值 132.041 ms，M4 30.566 ms。分位门槛通过不能保证每帧流畅。未验证发布版、实际笔尖到屏幕延迟或独立大阵列绘制性能。

### 连续混合长稳

`./scripts/test-ipad-soak.sh <设备> <团队> 1800`、`./scripts/test-ipad-simulator-soak.sh 1800 <模拟器>`。真机第一轮主机取报告超时，设备一度不可达且需要解锁。原编号取回 FAIL，最长写入 1673.427 秒，内存平台检查失败。仅凭日志无法分离暂停和实际写入耗时，不计为连续运行。重新接电、解锁、保持前台，测试期间防止主机空闲睡眠。整轮重跑，未改门槛。device-soak2.log、sim-soak.log 两份由 check-ipad-soak.py 验证，均返回 0，撤销及重做各 30 次，自动保存 < 5 秒，物理内存平台通过。

| 平台 | 秒 / 编辑 | 最长操作组 / 自动保存秒 | 重开 / 导出回读 / 恢复核对 | 中段 / 后段物理内存均值 MB | 结束历史步 / 字节 |
|---|---|---|---|---|---|
| M4 | 1806.11 / 1637 | 15.271 / 0.366 | 281 / 154 / 164 | 258.34 / 246.84 | 50 / 51575928 |
| 模拟器 | 1804.92 / 2596 | 10.937 / 0.407 | 303 / 160 / 177 | 98.60 / 114.53 | 50 / 80213424 |

长历史操作组仍可超过 10 秒。生命周期为模拟通知，系统挂起、强杀和真人持笔不在上述连续长稳结论内。

正常打开耗时来自 startupProbe。crashResume 核对恢复结果、体积和再次导出，未单独计时故障恢复。没有同条件数据的项目不作性能达标承诺。

### 文件互读

`RAD3D_TX_HOST="$PWD/build/arch-p-host" IPAD_SIMULATOR=<专用模拟器> ./scripts/test-interop.sh`。首轮缺 cell-ios 回执，第二轮缺 ipad-create 回执，之后在模拟器内找到成功的创建记录。两轮均未计为通过。完成两端长稳后，原脚本从头复测返回 0，见 interop3.log。标准板件修订 3，体积 23482.407105 mm³。扫掠经 Android 回存后 iPad 重建至 282.743339 mm³。TX12 整体与区域两种拉伸各经 iPad 和 Android 回存，再由 iPad 验证修订 2、体积 24000 mm³，回主机改厚 8 mm 均通过。限原生文件互读。

独立只读复核通过本地集成门槛。核对 250 个输入、主机、独立回读、Android、iPad、双端三轮性能和长稳、互读及 TX12。远程 CI 按相同候选另验。

### 远程验收

develop 候选 `7197889f6c7a364d4e0f9037a48aaca7ddd138d2` 提交后指纹与本地集成一致。[GitHub Actions 52486197580](https://github.com/RadStudioTeam/Rad3D/actions/runs/52486197580) 首次三个 iPad 作业被取消，三条注释均为托管 macOS ARM64 容量不足，未取得执行器。用 `gh run rerun 52486197580 --failed --repo RadStudioTeam/Rad3D` 重试同一提交，复查最终状态 success。共享交互及防护、Android 结构、网站构建、iPad 核心、Release、模拟器共六项成功。原有网站改动未纳入提交。P4.1–P4.8 工程验收通过，未启动 P5 或合并 main。
