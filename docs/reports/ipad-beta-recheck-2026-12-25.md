# iPad 独立 Beta 发布前复验记录（2026-12-25）

对应 [审查报告](ipad-independent-beta-review.md) 与 [已知问题](../engineering/beta-known-issues.md)。

| 项目 | 记录 |
|---|---|
| 目标版本 | Beta 0.0.1，首次构建号 1 |
| 候选基线 | `d40e7f3` + 审查期间修改；代码提交 `261ebc2`，含本复验文档的最终候选为本地标签 `beta-0.0.1-candidate-20261225` |
| 复验环境 | macOS 26.6 (25G72) · Xcode 27.3 (27C47) · iPadOS 27.3 模拟器 |
| 主机测试 | 40/40 通过（含原 36 项与 4 项 beta 扩展） |
| 共享交互测试 | 7/7 通过；22/22 个 `extern "C"` 入口含 catch-all 边界 |
| 模拟器完整自检 | 通过，含 Bambu Studio STL 切片回读与 Gmsh STEP 独立回读 |
| 设备 Release | 无签名构建与包内容检查通过；`signing=unchecked` |
| 真机自动复测 | **未执行**：iPad Air 11 英寸（M4）/ iPadOS 27.3.1 已配对且有线连接，但设备锁屏（`passcodeRequired=true`） |
| 公开发布结论 | **仍未达到独立 Beta 发布标准**：真机当前候选复测、签名归档、TestFlight、真人 Pencil 与用户测试尚未完成 |

## 一、本轮实际运行的验证

### 1. 主机与共享交互

| 命令 | 结果 | 证据日志 |
|---|---|---|
| `cmake --build build/mac --parallel 4` / `ctest --test-dir build/mac --output-on-failure` | **40/40 通过**，6.05 s | [final-host-ctest.log](../../build/final-host-ctest.log) |
| 从 `git archive HEAD` 导出的干净目录配置、构建并跑主机测试 | **40/40 通过**，11.92 s；样式与静态隐私同样通过 | [final-clean-host.log](../../build/final-clean-host.log) |
| `cmake --build build/interaction-local --parallel 4` | 成功 | [final-interaction-build.log](../../build/final-interaction-build.log) |
| `ctest --test-dir build/interaction-local --output-on-failure` | **7/7 通过**，1.42 s | [final-interaction-ctest.log](../../build/final-interaction-ctest.log) |
| `python3 -B scripts/check-sketch-style.py` | `PASS sketch canvas style` | [final-style.log](../../build/final-style.log) |
| `clang -std=c11 -Wall -Wextra -Werror -fsyntax-only` 遍历 `core/include/rad3d/*.h` | 8 个头文件全部通过 | 本次终端结果 |
| `bash -n scripts/*.sh`、Python AST 解析、`git diff --check` | 全部通过 | 本次终端结果 |
| `./scripts/audit-ipad-q05.sh` | `PASS q05 staticAudit=1 (static checks only)`：无联网 API/框架引用，隐私清单理由完整并打包，许可源完整 | [final-privacy.log](../../build/final-privacy.log) |

`geometry.beta_c_api` 自报 `PASS betaCApi assertions=1089 cases=27`；`geometry.beta_storage` 自报 `PASS betaStorage checks=553 efbigTriggered=5 corruptRejected=256`。

### 2. iPad 模拟器完整自检与独立回读

- 构建：`./scripts/build-ipad.sh iphonesimulator` 成功；`Rad3D.app` 为 0.0.1(1)，应用包根目录包含 16,726 字节的 MPL-2.0 `LICENSE`。
- 运行：`RAD3D_REQUIRE_READBACK=1 ./scripts/test-ipad.sh <已启动模拟器>`（iPad (A16) 模拟器 / iPadOS 27.3，日志不含设备标识）。完整原始结果见 [final2-sim-selfcheck.log](../../build/final2-sim-selfcheck.log)（在固化提交的源码上重编后执行）。
- 通过内容：
  - `kernel` 10 个会话、1 个实体、精确体积 23482.407105 mm³；Metal 六向拾取、顶点/边/面优先级、整实体双击、手指不改几何、专用圆角/倒角选边与跨实体拒绝、区域候选/非区域选择/双击选体、自由测量显隐、旋转标注文字可读。`region3d=true`、`doubleTapBody=true`、`regionMultiReset=true`、`smartPriority=true`。
  - `reopen STEP STL`、`fileDelivery`：导出/导入/重名/复制/重命名/回收站/永久删除/坏包拒绝/只读/过期 revision/模拟磁盘满与重试/恢复副本/100 个工程（创建 43 ms、列表 9.0 ms）/恢复边界/历史边界全部通过。
  - `generalModeling`：空白工程→矩形→拉伸→顶面圆→贯穿切除→圆角→测量→撤销重做→保存重开→STEP/STL→取消与失败回退→自动保存/恢复→清空撤销分支→约束删除/冲突定位→计算器模型断言。`calculatorModel=1`、`constraintRemove=1`、`constraintFailureKeep=1`、`recoveryRetryUI=1`、`saveStatusMachine=1`。
  - `crashResume` 恢复体积 27396.14162279794 mm³ 并导出；`undoDepth` 30 次编辑/30 撤销/30 重做精确；`frameRate` 小模型约 3 秒 60.0 FPS、P95 18.6 ms（**仅 3 秒小模型，不是 10 万面 60 秒验收**）。
  - `ui-flow` 8 张草图、对象管理、数值/图元/多边形/矩形/槽编辑、标注拖动与输入、预览清除、样条/放样/扫掠、椭圆与圆弧槽等全部通过；含 MPL 全文断言。
  - `inputLatency` / 新接入的 `check-ipad-perf.py`：100 样本端到端合成输入门禁通过（边界为 CPU 事件到首帧 draw 提交，不含显示扫描输出与真实触摸 IC 延迟）：

    | 指标 | N | P50 ms | P95 ms | Max ms | 目标 P95 |
    |---|---:|---:|---:|---:|---:|
    | inputFrame（输入至反馈帧） | 100 | 15.646 | 16.351 | 25.459 | ≤30 |
    | dragPreview（拖动预览） | 100 | 15.646 | 16.965 | 23.706 | ≤50 |
    | cutVisible（切孔提交至可见 draw） | 100 | 13.556 | 26.497 | 47.667 | ≤300 |

  - 独立 STL 回读（Bambu Studio 02.09.01.70）：1 个闭合流形部件、524 三角面、80×50×6 mm、体积 23482.912 mm³、30 层成功切片；[check-stl-mesh.py](../../scripts/check-stl-mesh.py) 复核 786 有向边配对、单连通、法线一致、尺寸误差 0、体积相对误差 2.16e-5（见 [final-stl-gate.log](../../build/final-stl-gate.log)）。
  - 独立 STEP 回读（Gmsh）：样件 A 1 实体、80×50×6 mm、体积 23482.407105 mm³；样件 B 1 实体、60..110.8 × 25.4 × 6.35 mm、体积 7558.532 mm³（log 中记录）。

### 3. 混合长稳诊断与运行时截图

- **31 秒混合长稳仅作诊断，不构成 IPAD-016 的 30 分钟验收**：
  `RAD3D_ALLOW_SHORT_SOAK=1 SOAK_KIND=mixed RAD3D_POLL_SECONDS=5 ./scripts/test-ipad-simulator-soak.sh 31 <模拟器>` 通过，结果见 [final2-mixed-soak-short.log](../../build/final2-mixed-soak-short.log)。431 次编辑、398 轮、`autoSaveUnder5=1`、`undo30=1 redo30=1`、`expectedRejects=6`、7 次重开、3 次导出回读、33 次强制恢复点、3 次恢复读回、8 次模拟生命周期通知；内存基线/峰值/结束为 271.44/295.55/291.98 MB（resident）与 30.99/39.25/39.13 MB（footprint），`footprintPlateauOk=1`。脚本现在默认 mixed 并要求 ≥1800 秒，短测必须显式设置诊断开关。
- **Q05 运行时抽样（仍不是飞行模式验收）**：`audit-ipad-q05-runtime.sh` 10 次空闲套接字采样均 0 行；输出 6 张模拟器截图（左右手、浅/深色计算器、旋转标注、拉伸键盘），见 [final2-q05-runtime.log](../../build/final2-q05-runtime.log) 与 `build/q05-runtime-final2/`。已目检左右手工具栏交换位置、浅色主题顶部 chrome 与画布读数、深色对齐/计算器布局及旋转后水平尺寸文字；`humanLeftHand=0 humanTheme=0 voiceOverAudit=0`。`extrude-keypad` 自检截图仍显示空白世界，未据此宣称键盘视觉已验收。

## 二、本轮补齐的代码与门禁

### 交互与 UI

1. **区域候选不再吞普通选择/双击**：
   - `pickableSketches` 只暴露刚退出/载入的候选草图；放样/扫掠显式双选仍可看到所有可见草图。
   - 共享 `rad_selection3d_apply_v2` 只有实际 `REGION` 命中且非双击才进入区域分支；其他顶点/边/面沿普通优先级选择。Viewport 双击绕过区域解析，先取真实底层几何，再由策略选整实体。
   - 普通几何选择完成后 App 清除旧区域候选；空白点按只清选择、保留候选，符合人工反馈约定。新增 C++ 策略与 Viewport 屏幕级断言（非区域面仍可选、区域上双击选 body）。
2. **约束冲突定位**：`SketchModel` 将核心 `violated` ID 解码到 `Draft` 与求解预览；约束面板只对核心报告的 ID 标红/标注“冲突”，摘要仅列实际冲突 ID；无具体 ID 时明确提示过约束/冗余。自检断言冲突摘要与高亮 ID 一致。
3. **计算器状态机回归**：`SketchPadModel` 自检覆盖 `2+3×4=14` 优先级、同级左结合、正负号、退格回填前操作数、除零提示与输入恢复、不完整/空算式、NaN/Infinity、正数/非零、阵列整数范围；失败不得 `OK` 提交。iPad 自检输出 `calculatorModel=1`，另以独立 macOS 编译运行同一纯模型通过。
4. **视口样式与区域命中**：UIKit 拉伸/切除引导箭头与临时徽标改用 `SketchStyle.FloatingBadge` 标签底框、描边、字号、圆角与 `Geometry.width`，文字去掉画布 `mm`；样式扫描新增该 `Viewport` 区间。区域命中补充环带点→外轮廓索引、构造轮廓/开放轮廓无命中、轮廓外 nil 断言。
5. **无障碍小项**：对象库实体显隐按钮新增“显示/隐藏实体”标签与实体编号读值；约束冲突删除按钮带冲突语义。无 Pencil 时对三维面/边/顶点的完整选择能力仍未实现，已登记为限制。

### 核心数据安全与 C ABI

1. **非法内嵌轮廓区域拒绝**：`core/geometry/regions.cpp` 为未能生成闭合 face 的非法轮廓计算保守包围范围；任何干净区域与非法/开放/自交轮廓范围重叠或包含时不得成为可选 cell。`rad3d_sketch_form_region` 返回 `regions::selectCell` 的中文定位原因，拒绝不修改 revision/撤销。新增开放线在矩形内、矩形内自交蝴蝶结、开放外轮廓包围矩形三个回归。
2. **导出校验后原子替换**：`rad3d_export` 先在目标同目录写唯一临时文件，按实际可见 body 的 solid 总数、总体积和包围盒校验：STEP 重新导入比较 part 数与体积/尺寸；STL 比较有向边配对闭合/方向、包围盒与全精确实体 2% 体积。全部通过后用 `files::writeAtomic`（独占临时文件→fsync→原子替换）提交；失败不触碰旧目标并清理临时文件。合法单 body 多 solid 可导出；多 body 隐藏原件只校验/导出可见目标；含网格 STEP 写盘前拒绝。
3. **保存/打开不变量**：抽共享 `checkPlateTemplate`，保存仅在仍为 open 可接受的纯模板时写 `mountingPlateMM`，被草图/第二 body/特征修改过的会话保存为通用工程并可重开。`featureHistory.needsRebuild` 时保存前拒绝且不写目标；`rebuild` 后可保存重开。`files::open` 对 CRC 合法的工程校验特征语义引用：attached 要求当前对象存在；detached 按 base/当前/前序结果与单调 ID 高水位校验；明显缺失/非法引用拒绝且不崩溃。兼容旧的非默认未使用字段（ToolApply 的 `sketchId` 不参与语义）并修正既有合成测试夹具。
4. **对齐幂等操作不写重复历史**：`applyToolFeature` 在 staged `apply` 未提交（revision 未变）时直接返回，不追加 feature/撤销步。
5. **引用草图 reshape 一次提交**：`replaceSketch` 在副本上完成替换与特征重建，成功后对原文档只 `commit` 一次，完整保留历史预算；因果失败原文档/撤销不变。新增满预算与预算 1 的两组撤销回归。
6. **共享交互 C ABI 异常边界**：`core/interaction` 22/22 个导出统一 catch-all，包括拖放 feed/识别与 arc tracker/motion/sketch edit/slot/selection/三维选择。输出缓冲/状态仅在成功时写回；新增/既有 7 项交互测试通过，另有一次性 `bad_alloc` 注入验证 40 个失败点全部被捕获且输出不变。

### 发布工程与许可

- `apps/ipad/CMakeLists.txt` 将仓库根 `LICENSE` 复制进应用包；`OpenSourceLicenses` 页内嵌离线加载器增加 MPL-2.0 条目，`rad3d` 自检验证 `Mozilla Public License Version 2.0` 与 `Exhibit A` 文本。`check-ipad-beta.py` 校验包内 `LICENSE` 内容与仓库源。
- `test-ipad.sh` / `test-ipad-device.sh` 将输入延迟报告保存到 `build/ipad-latency/` 或设备输出目录并调用 `check-ipad-perf.py`，不再仅检查 `PASS` 前缀。
- `Rad3DApp` 性能自检在阈值/100 样本不满足时输出 `FAIL` 而非继续 `PASS`；混合长稳最终 guard 要求 `footprintPlateauOk=1`。
- `test-ipad-frame-large.sh` 要求默认至少 60 秒且报告秒数达到请求时长的 99%−2 秒，fps/P95/三角面阈值仍强制；`test-ipad-soak.sh` 与 `test-ipad-simulator-soak.sh` 默认 mixed、要求 ≥1800 秒，并校验自动保存、撤销/重做、内存平台与恢复/导出字段；短测仅显式诊断开关放行且不得作为验收证据。

## 三、逐任务状态（不代替审查清单最终勾选）

| 任务 | 本轮状态 | 仍缺 |
|---|---|---|
| IPAD-001 | 模拟器自动样件 A 全链路通过，几何 23482.407105 mm³；真机旧记录不能替代当前候选 | 当前真机自动、真人 Pencil |
| IPAD-002 | 三维优先级、双击选体、专用选边、跨体拒绝、区域不吞选择/双击通过模拟器与主机 | 真机手感、人工复测 |
| IPAD-003 | 主机 IPAD003 行 10/10；非法内嵌/包围轮廓拒绝与定位新增断言；never mutate revision | 真机触笔、复查 UI 区域手势 |
| IPAD-004 | 计算器规则、约束冲突 ID、浮动布局与截图已验 | 真人定位/手感、横竖分屏全组合 |
| IPAD-005 | 保存状态、磁盘满/重试、恢复、模板对称、needsRebuild 拒绝、语义损坏拒绝、100 工程通过 | 真机系统文件选择器/真实磁盘满/强退 |
| IPAD-006 | 50 次快改、取消、切工具、撤销 30/重做 30、redo 分支、切工程清状态、导出原子性通过自动化 | 真机系统中断/前后台、人工 |
| IPAD-007 | 模拟器系统回读样例与 Bambu/Gmsh 独立复核、多 solid/隐藏导出/原子失败通过 | 真机 Files 选择器、人工修改 B、复杂装配/外部 CAD |
| IPAD-008 | 几何失败矩阵、存储坏包/引用变异、交互异常边界全通过；导出失败回滚为结构保证未故障注入 | 真机异常路径、人工 |
| IPAD-009 | 12 行图元矩阵通过（样条数值按支持范围标 PASS_SCOPE），工具编辑通过 | 真人笔迹/全公开入口逐项产品验收 |
| IPAD-010 | 约束关系/自由度/冲突定位/删除撤销通过；固定原点缺失已明确说明为形状完全定义口径 | 真人手感；若要求零自由度固定锚点需后续 |
| IPAD-011 | 主机三维工具矩阵与模拟器 generalModeling 通过 | 真机每个工具的真实手势与性能 |
| IPAD-012 | 合成轨迹/抖动/识别与方向规则通过 | 真实 Apple Pencil、掌触、压力/倾角、左右手 |
| IPAD-013 | 样式静态检查通过，左右手/浅深色/旋转标注/约束面板截图目检通过 | 完整横竖分屏、VoiceOver 对比度实测、临时拖拽徽标截屏 |
| IPAD-014 | 100 工程性能、名冲突、复制/重命名/回收站/恢复自动验证 | 真机大量工程与手势管理、人工 |
| IPAD-015 | 模拟器合成 100 样本端到端门禁 P95 16.351/16.965/26.497 ms，小模型 60.0 FPS | 当前真机 10 万面 60 秒、真实输入/显示延迟 |
| IPAD-016 | 31 秒混合诊断通过，内存平台字段与门禁生效 | 30 分钟 mixed 真机/模拟器正式运行与记录；真机优先 |
| IPAD-017 | 静态隐私/清单/离线 MPL 文本通过；空闲 sockets 0；截图目检 | 飞行模式实机、VoiceOver 实读、无 Pencil 完整建模/无笔选择面边点 |
| IPAD-018 | 版本 0.0.1(1)/org.rad3d.ipad/iPadOnly/16.0/隐私/MPL 文本/无自检标志/无夹具检查通过（无签名） | 签名 Archive、IPA、TestFlight、App Store 发行凭据 |
| IPAD-019 | CI 四 job 配置与本地等效检查通过 | 远程 GitHub Actions 实跑结果与链接 |
| IPAD-020 | 必有源码/许可/CI/测试已纳入提交 `261ebc2`；`git diff --check` 通过；从提交归档的干净目录主机构建与 40/40 测试通过；同一提交源码重编模拟器/设备 Release 并复跑回归 | 空 `.deps` 缓存从零重编 OCCT 的完全离线干净构建与远端 CI 实跑尚未做 |

## 四、候选边界

- 自动证据只覆盖主机、模拟器、合成输入与无签名构建；**没有**当前候选真机自动结果、签名包、TestFlight 安装、真人持笔、30 分钟 soak 或用户测试结果。
- 超大模型导出受 `files::writeAtomic` 256 MiB 单次内容上限约束，超过时明确拒绝；Beta 样件远低于该上限，列为后续优化。
- 本轮未改 Android；不把共享 C ABI/主机结果扩写为 Android 产品验收。
- 后续发布前必须解锁并连接唯一指定的 iPad Air 11 英寸（M4），在最终签名候选上复跑真机自动、性能/长稳、系统文件选择器与人工清单；签名和 TestFlight 由具备凭据的人员完成。
