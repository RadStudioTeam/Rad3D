# ARCH-P0.1 基线入口与当前工作区指纹

## 工程收口后基线

项目负责人已确认 E0 范围并接受 E7 工程交付。2026-12-28 从 `develop` 与 `main` 共同提交 `61500299d3bd5a014b512de3eed21e7a9ea0e2c6` 的干净工作区起测。[同提交 CI](https://github.com/RadStudioTeam/Rad3D/actions/runs/52165619418) 六项通过。以下为开发基线，Beta、真人操作和正式签名包另验。

- `python3 -B scripts/workspace-fingerprint.py` 为 `ca0961b71563eee2c9a3f47421ee3cee9c7400585dca113a59eb4bf691146a54`，228 项，包含拆出的 cmake 模块。8 个 C 头按 CI 的 C11 独立编译检查通过。23 个公开头摘要 `588152278dd402ebd4698bb34fcbc87ea61687efa50c890c3f7ef9830f024948`，样件摘要 `c1fc4ee2d64f977c004892473d20be03ce0e46f67548ddb9b301c08f31a0caa6`。复算用 `git ls-files -z core/include/rad3d | xargs -0 shasum -a 256 | shasum -a 256`，样件路径换成 `tests/fixtures docs/examples`。
- 按[开发指南](../../DEVELOPMENT.md) 在独立目录 `build/arch-p-host` 配置 Release，构建后执行 `ctest --test-dir build/arch-p-host --output-on-failure --no-tests=error`，42/42 通过，含交互 7 项。执行 `bash scripts/test-step-hole.sh build/arch-p-host`，Gmsh 4.15.2 通过。
- 写入口从 [C API](../../core/src/api/c_api.cpp) 与 [项目库](../../core/src/storage/projects.cpp) 追到 [Document](../../core/src/document/document.cpp)。草图替换按是否引用决定标记待重建或暂存重放，最终通过 commit 写入。正式保存及导出检查 requireDeliverableHistory。归档层 files::save 同时服务诊断和恢复，不可全局禁止。预览、批操作及跨工程授权仍须单独验证。

| 风险 | 固定输入与改动前观测 | 后续判据 |
|---|---|---|
| T2 | 80×50 板厚 6/8，孔径 10，镜像孔 (60,15) 体积相同仍被拒绝 | 保留轴线、孔位和体积的独立回读 |
| T3 | 原版 `RAD3D_ALLOW_SHORT_SOAK=1 ./scripts/test-ipad-simulator-soak.sh 90 "$device"` 在 mini A17 Pro / iOS 27.3 复现推拉 #5 面引用失败。主机最小样件在 (300,300) 拉伸 20×14×4，顶面推拉 +0.3 后改宽 22，失败定位至 #2 | 新体积 1324.4 mm³，单步撤销，重排、拆边、多解仍须拒绝。短测只用于定位 |
| T4 | 既有 C API 拒绝待重建导出。新样件把 10×10×5 改宽至 12，旧体积 500 保留，项目库新建和复制未阻止待重建交付 | 失败不写新项目，诊断副本可打开，重建为 600 后才允许交付 |
| T5 | geometry.preview 的取消、过期序号和 revision 传递通过 | 同 revision 换工程、批操作第二步失败与重复提交留给 P3 |
| T6 | 同提交模拟器拾取、手势互斥及 ui-flow 通过 | 真实 Pencil、掌触与系统取消须人工验收 |
| T7 | 12 份 v1–6 旧夹具读入与另存回读、未来版本 23 拒绝通过，当前上限 22 | 不改原件，不新增 schema。真实设备断电、磁盘满未测 |
| T8 | 同提交 mini 模拟器 Release 完整回归的 100 个合成样本 P95 输入/拖动/切削为 8.840/14.065/23.171 ms，12 体峰值常驻 274.4 MB。另一次拖动 130.375 ms 超限，中文测试库曾超时 | 同设备、相同构建配置比较。门槛仍为 30/50/300 ms，独立记录长稳和大模型 |

只加入两条主机复现用例后，指纹 `19fbdd9b3f0f80f9b66acdfef06f5b99007303016447c6180220490e76045779`。重新构建后执行 `ctest --test-dir build/arch-p-host -R 'geometry\.(features_projects|topology_readback)$' --output-on-failure`，两项均按上述 T4、T3 失败。该对照点没有修改生产代码。

### 改动前同机自动基线

iPad Air 11-inch (M4)，iPadOS 27.3.1，自动签名 Debug + RAD3D_DEVICE_TEST，未接调试器。执行 `scripts/test-ipad-device.sh` 后沿用已安装包、每轮独立 run ID，按 general-modeling → frame-rate → input-latency → startup-probe → memory 顺序启动两轮。三个延迟列均为 100 个合成样本的 P95，单位 ms，记录至实际绘制提交。帧耗时为小模型，峰值常驻内存为 12 体。非 Release 性能承诺。

| 轮次 | 输入 | 拖动 | 切削 | 帧 P95 ms | 打开 s | 峰值 MB |
|---|---:|---:|---:|---:|---:|---:|
| 1 | 14.908 | 15.400 | 15.231 | 17.0 | 0.014 | 105.5 |
| 2 | 14.904 | 15.413 | 15.267 | 17.0 | 0.015 | 105.4 |
| 3 | 14.825 | 15.436 | 15.314 | 16.9 | 0.015 | 104.9 |

补测初次遗漏同轮 general-modeling 前置，启动探针明确拒绝缺少工程的输入，已保留该次延迟 14.925/15.447/15.277 ms，不作为完整轮。内核、拾取、重开、文件、恢复、撤销重做 30 次、UI 流程、Bambu Studio 切片与 Gmsh 回读通过。补传失败特征夹具后执行 `--verify-pending-rebuild`，既有和新目标、STEP/STL、依赖图、恢复保护、诊断修复均通过。真实笔触和长稳另验。

## P1 与 P2 开发复验

2026-12-28，`develop` 工作区，以 `6150029` 为父提交。执行 `python3 -B scripts/workspace-fingerprint.py` 得到 `007ec4809f283c294d8d35bbf9ccd5e369c46b269f9415de30c95a293ba243a7`（228 项）。不沿用父提交的 CI 结果。公开头与夹具摘要同上。未修改 ABI、工程格式、性能阈值或测试负载。

### 按阶段复现与修复

1. **P1 交付** · [项目库](../../core/src/storage/projects.cpp)在新建与复制写盘前复用正式交付检查。主文件可读但带失败特征时，不以旧备份替代。保留底层诊断副本、打开和修复路径。[项目测试](../../tests/core/features_projects.cpp)先失败再通过，拒绝时无新目标、旧字节未变，修复后体积 600 mm³。此时 T3 端面仍失败。[真机脚本](../../scripts/test-ipad-device.sh)增加失败特征样件及 pending-rebuild 断言。
2. **P2 端面** · [重放实现](../../core/src/document/document.cpp)仅对基准平面不变、固定起点、不翻向的单矩形新体拉伸，沿同体连续端面推拉链修正锚点。位移取对角点差的一半，转到草图平面。要求六个平面、同向候选唯一、平面与指纹匹配。无最近面兜底。[拓扑测试](../../tests/core/topology_readback.cpp)验证 1324.4 mm³、单步撤销重做、重开、反向推拉、缩宽与从头建模结果，并拒绝非法平移。修复后模拟器 90 秒诊断通过，不能替代完整长稳。
3. **P1 旧区域保护** · 将外轮廓改为构造线可使旧区域序号转指另一块实体。把独立轮廓移入外轮廓则可能意外挖孔。新增反例先失败，随后对照编辑前后外轮廓、孔成员及歧义，拒绝时核对特征编号、revision、撤销深度、待重建状态、位置和体积。
4. **P2 只读依赖** · 先复现对齐参照与阵列早期实例漏报，再补支撑体、对齐目标、分割两项输出和阵列中间实体。阵列依据当前 append 连号约定，仅回推未失败、数量合法且存在的非基体未认领实例。该推断不作为持久身份。[依赖测试](../../tests/core/dependencies.cpp)共 42 条断言，含分支隔离、保存后重开及下游传播。

### 工作区验证范围

- 按上文命令重建 Release，CTest 42/42（含交互 7 项），Gmsh 厚 6/8 及镜像孔反例通过。8 个 C 头独立编译通过。执行 `python3 -B` 加 `scripts/check-structure.py`、`scripts/check-sketch-style.py`、`scripts/check-ipad-i18n.py`、`tests/release/ipad_release_checks.py` 均通过，发布脚本单测 5 项。
- `./scripts/test-ipad.sh` 在同一 mini 模拟器 Release 通过，输入、拖动、切削 P95 分别 5.493、6.820、9.662 ms。覆盖待重建、双语打开、Bambu Studio 切片与 Gmsh 独立回读。单轮不证明性能改善或历史波动已消失。
- `./scripts/build-android.sh app`、`./scripts/test-android.sh` 与指定上述 iPad 模拟器的 `./scripts/test-interop.sh` 通过。API 35 arm64 模拟器验证原生探针、受限编辑、只读切换，板件与自由建模工程互读。扫掠经 Android 回存后在 iPad 重建体积从 125.663706 变为 282.743339 mm³。未验 Android 真机或完整建模 UI。
- `./scripts/test-ipad-device.sh "$device" "$team"` 在基线同机、同配置通过。pending-rebuild 覆盖 STEP/STL、新旧目标、保存、重建回读、依赖查询、UI 导出、恢复保护及失败修复。Bambu Studio 切片、Gmsh 两份 STEP 回读通过。之后同包按基线顺序追加两轮，并再验一次 pending-rebuild。

| 修复后同机轮次 | 输入 P95 ms | 拖动 P95 ms | 切削 P95 ms | 帧 P95 ms | 打开 s | 峰值 MB |
|---|---:|---:|---:|---:|---:|---:|
| 1 | 14.834 | 15.440 | 15.275 | 16.9 | 0.014 | 104.8 |
| 2 | 14.947 | 15.430 | 15.236 | 16.9 | 0.014 | 104.7 |
| 3 | 14.793 | 15.423 | 15.240 | 16.9 | 0.015 | 104.9 |

### 混合长稳

真机用 `./scripts/test-ipad-soak.sh "$device" "$team" 1800`，模拟器用 `./scripts/test-ipad-simulator-soak.sh 1800 "$sim"`。脚本根据 uptime 检查时长。编辑组耗时涵盖多步工作，不能直接与单笔输入或保存耗时比较。生命周期通知由测试合成。

| 构建与范围 | 时长 s | 编辑 | 重开 | 导出回读 | 恢复检查 | 最长自动保存 s | 最长编辑组 s |
|---|---:|---:|---:|---:|---:|---:|---:|
| M4 Debug 端面修复版（不含后续旧区域和依赖图补丁） | 1805.11 | 3815 | 317 | 162 | 179 | 0.010 | 8.188 |
| mini 模拟器 Release 最终工作区 | 1809.22 | 3721 | 311 | 160 | 179 | 0.170 | 8.611 |
| M4 Debug 最终工作区 | 1804.62 | 3809 | 318 | 162 | 179 | 0.011 | 8.209 |

三次均通过脚本检查，推拉 #5 未再失败，撤销、重做各 30 次，自动保存与内存平台检查均通过。最终 M4 在 6702 个检查点下记录 242 次预期拒绝，内存占用中段和末段均值分别为 253.64 和 252.46 MB。两次真机的内存占用绝对值差异较大，不推断修复改善了内存。长历史下编辑组耗时增长，需分段测量几何运算、历史重放和恢复写盘。未覆盖真实系统中断、真人 Pencil、十万三角面旋转和发布归档。

### 评审边界与回退

- P2.3 按[最新格式决策](../decisions/0001-modeling.md)无需迁移旧文件。用当前格式对轮廓、拉伸端面与圆柱面分别验证来源特征、角色、局部几何、引用版本与文档修订。要求重排后唯一匹配或明确重选，多解、缺失、过期时不写。对照全量重建及同版跨端重开。不支持的格式显式拒绝，保留原件。新 schema 与公开接口分别评审。尚无通用持久引用、增量重建或批事务。
- 如有回归，先禁用受影响的项目库交付操作，保留诊断读取和修复。撤回端面特例时恢复原来的显式失败，禁止放宽容差；查询异常可退回旧图，仍走全量重建。复跑 T3/T4/T7 和移动端文件互读。只演练了模型撤销、重做与文件重开，未演练二进制降级。

## 迁移前历史记录

2026-12-27。用于补齐[执行计划](../engineering/plan.md)中 P0.1 的输入指纹、构建命令入口与历史样件覆盖表。基线为 `19f3eaf` 加当前未提交工作区；**不是正式候选**。此前 [P0.2 报告](arch-p0.2-pending-rebuild-export.md)里的 `53fc…` 指纹对应当次取证时点，之后工作区又有 P0.3/P1.2/P2.1 修改，应以本节当前指纹为准并附时间。

## 当前输入指纹

新增 [scripts/workspace-fingerprint.py](../../scripts/workspace-fingerprint.py)（只读、可重复）。范围：Git 已跟踪及未忽略新增文件中的 `CMakeLists.txt`、`core`、`apps/ipad`、`apps/android`、`scripts`、`tests`、`docs/examples`、`.github/workflows`。按仓库相对路径 UTF-8 字节升序，逐项拼接 `path + NUL + SHA-256(file bytes) 的原始 32 字节`，再取 SHA-256。

```sh
python3 scripts/workspace-fingerprint.py
# sha256 7410cf772eb351a1f3343e7103741cad36fd59c87164fb0fd873bf8f6203ba6e files 224
python3 scripts/workspace-fingerprint.py --json
```

该指纹只覆盖本地工作区文件内容，不含工具链、权限位、构建产物、Git commit 或外部依赖；任何文件修改后必须重算。它不能替代正式候选提交、CI 运行链接或签名包。加入 P1.1 夹具与依赖图影响查询（新增 `core/document/dependencies.cpp`）后的本次记录为 224 项。

## 命令写入口

| 范围 | 入口 |
|---|---|
| 共享交互最小构建 | `cmake -S . -B build/docs-quickstart -DRAD3D_INTERACTION_ONLY=ON -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release`；构建后 `ctest --test-dir build/docs-quickstart --output-on-failure --no-tests=error`，7 项 |
| 完整主机内核 | 按 [DEVELOPMENT](../../DEVELOPMENT.md) 第 2 节配置 `build/docs-host`；`ctest --test-dir build/docs-host --output-on-failure --no-tests=error`，当前 42 项 |
| iPad 模拟器 | `RAPIDJSON_INCLUDE_DIR="$(brew --prefix rapidjson)/include" ./scripts/build-ipad.sh iphonesimulator`；`./scripts/test-ipad.sh` |
| Android 模拟器 | `./scripts/build-android.sh app`；`./scripts/test-android.sh` |
| T2 孔位独立 STEP 回读 | 先构建 `geometry.step_import`；`bash scripts/test-step-hole.sh build/docs-host`，需 Gmsh |
| 当前工作区指纹 | `python3 scripts/workspace-fingerprint.py [--json] [--list]` |
| 当前测试/计划状态 | `ctest -N` 查注册项，[执行计划](../engineering/plan.md)与[报告索引](README.md)核对证据口径 |

## 历史样件与夹具覆盖

| 样件/反例 | 主要入口 | 最近证据 | 未覆盖 |
|---|---|---|---|
| 通用 A/B/C、撤销深度、恢复、路由 | `test-ipad.sh` | [iPad T4/P2](ipad-t4-p2.md)、本轮完整 iPad 模拟器回归退出 0（25 PASS 阶段） | 真机、人工 Pencil、系统文件提供者人工操作 |
| 旧格式 v1–v6（精确体/网格/纯草图/约束） | `features_io`、`constraints_io`、`sketch_objects`、`topology_readback` | [ARCH-P0.3 补充报告](arch-p0.3-topology-readback.md) `legacyFixtures=12 futureRejected=1`；主机 42/42 | 每种新 schema 组合、真实写盘中断 |
| T2 单孔与镜像错孔位 | `scripts/test-step-hole.sh`、`step_import` | [T2 首轮记录](arch-p0.3-hole.md)，Gmsh 4.15.2 回读通过；主机夹具 [topology_readback](../../tests/core/topology_readback.cpp) | 多孔、非圆孔、复杂曲面；制造公差 |
| T3 放样/扫掠/草图选区重排、拆边、相似面/支撑面 | `features_io`、`features`、`topology_readback` | [ARCH-P0.3 补充报告](arch-p0.3-topology-readback.md)，主机 42/42 | 移动界面手工重排/拆边 |
| T4 待重建保存与 STEP/STL 导出、失败修复 | `beta_c_api`、iPad `--verify-pending-rebuild` | [ARCH-P0.2 报告](arch-p0.2-pending-rebuild-export.md)；iPad `pendingRebuild` | 真机界面；Android 完整编辑 UI |
| 旧工程/未知版本/磁盘故障与恢复 | `features_io`、`beta_storage`、`beta_c_api`、`recovery` | 主机 42/42；[T7 记录](arch-p0.3-hole.md) | 真实设备写盘中断、离线完整 UI |
| 只读依赖图与 C ABI | `geometry.dependencies`、iPad `pendingRebuild dependencyGraph=1`、Android `m2 dependencyGraph=1` | [ARCH-P2.1 报告](arch-p2.1-dependency-graph.md) | 可见 UI 面板、版本化引用、增量重建 |

## 复核命令与本轮结果

```sh
ctest --test-dir build/docs-host --output-on-failure --no-tests=error
# 42/42 通过
ctest --test-dir build/docs-quickstart --output-on-failure --no-tests=error
# 7/7 通过
ctest --test-dir build/docs-host -N
# 42 项注册
```

上述为 2026-12-27 当前工作区结果；完整 iPad/Android 回归的当次结果与限制见 [ARCH-P0.3 补充报告](arch-p0.3-topology-readback.md)和 [ARCH-P2.1 报告](arch-p2.1-dependency-graph.md)。本轮没有重跑真机或外部 CI。

## 仍未完成

- 正式候选提交、依赖/版本锁定、远程 CI 实际运行的对照记录（BETA-1）。
- 同设备/同工程的性能基线：设备型号、系统、内存、GPU、帧耗时、输入延迟分位、峰值内存与长稳条件仍缺；不得用模拟器或不同机型的数字替代。
- 签名归档/TestFlight、真机复测、人工 Pencil/系统文件提供者/离线/VoiceOver/独立用户测试（BETA-2）。
- 指纹只能说明工作区输入，不说明测试已覆盖全部风险；任何新修改后需重算并重新绑定相应证据。
