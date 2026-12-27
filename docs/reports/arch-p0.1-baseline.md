# ARCH-P0.1 基线入口与当前工作区指纹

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
