# 独立 STEP 回读：Gmsh 读取通用 A 与 B 的 B-rep 导出

2026-12-22 · [独立 STL 回读](ipad-independent-readback.md) · [通用建模 A](ipad-general-modeling-a.md) · [B 首轮](ipad-step-import-b.md) · [移动端交付计划](../07-mobile-delivery-plan.md) · [当前状态](../../STATUS.md)

## 结论

新增 `scripts/test-independent-step.sh`，用独立的 Gmsh 4.15.2 Python 包读取 Rad3D/iPad 导出的 STEP，统计实体数、包围盒和体积。**不再只依赖 Rad3D 自己的 `rad3d_export` 回读**。

对 iPad Air 11-inch (M4) 真机导出的通用 A STEP：

```json
{"engine": "gmsh", "volumes": 1, "bbox": [-1e-07, -1e-07, -1e-07, 80.0000001, 50.0000001, 6.0000001], "volume": 23482.407105255475}
```

```text
PASS independentStepReadback engine=gmsh volumes=1 bbox=0,0,0,80,50,6 volume=23482.407105 step=general-modeling-A.step workload=F64E95C1-AF7A-4798-B21D-E4D7038B2665
```

对 B 的“隐藏原件、仅导出新体”STEP（复制体偏移 +60 mm、顶面 20×5 贯穿槽）：

```json
{"engine": "gmsh", "volumes": 1, "bbox": [59.9999999, -1e-07, -1e-07, 110.8000001, 25.4000001, 6.3500001], "volume": 7558.531999999999}
```

```text
PASS independentStepReadback engine=gmsh volumes=1 bbox=60,0,0,110.8,25.4,6.35 volume=7558.532 step=step-import-B.step workload=F64E95C1-AF7A-4798-B21D-E4D7038B2665-B
```

结果与 Rad3D 预期一致：

| 导出 | Gmsh 实体数 | Gmsh 包围盒 (mm) | Gmsh 体积 (mm³) | Rad3D 预期体积 |
| --- | ---: | --- | ---: | ---: |
| 通用 A | 1 | 0,0,0 → 80,50,6 | 23482.407105 | 23482.407105 |
| B 仅新体 | 1 | 60,0,0 → 110.8,25.4,6.35 | 7558.532000 | 7558.532000 |

## 实现

- [scripts/test-independent-step.sh](../../scripts/test-independent-step.sh)：
  - 用 Gmsh Python API `gmsh.model.occ.importShapes(step)` / `synchronize()` 导入 STEP；
  - 取 `getEntities(3)` 的实体数量、`getBoundingBox(-1,-1)`、`occ.getMass(3, tag)` 的总和；
  - 断言实体数、包围盒（±0.01 mm）和体积（±0.01 mm³）；输出 `PASS independentStepReadback ...` 并保存 `result.json`。
- 通用 A 的 STEP 已经由 `generalModelingSelfCheck` 复制到稳定临时文件 `general-modeling-A.step`；B 的仅新体导出复制为 `step-import-B.step`。
- [test-ipad.sh](../../scripts/test-ipad.sh) 与 [test-ipad-device.sh](../../scripts/test-ipad-device.sh) 在套件末尾同时运行：
  - STL 的 [Bambu Studio 回读/切片](ipad-independent-readback.md)；
  - 通用 A 与 B 两个 STEP 的 Gmsh 回读。
- 运行环境：`python3 -m pip install --target build/pydeps gmsh==4.15.2`，并把 wheel 中的 `libgmsh.4.15.dylib` 放到 `build/pydeps/`（Gmsh wheel 的 data 路径在 `--target` 安装时不一定平铺；本机实际从 wheel 解出后复制到模块旁）。`build/pydeps` 是构建产物，不提交。

## 证据

- iPad 模拟器（Release）：`PASS independentStepReadback ...` 两条；samples 在 `build/ipad-samples/8DFC19B3-6CAC-4E77-B6F2-BB842199CF57`；Gmsh 结果在 `build/independent-step/8DFC19B3-6CAC-4E77-B6F2-BB842199CF57{,-B}/result.json`。
- iPad Air 11-inch (M4) 真机：同一套件通过；设备报告在 `build/ipad-device/F64E95C1-AF7A-4798-B21D-E4D7038B2665/`；Gmsh 结果在 `build/independent-step/F64E95C1-AF7A-4798-B21D-E4D7038B2665{,-B}/result.json`。
- 同时通过：kernel、pick、reopen、fileDelivery、generalModeling（含 C）、crashResume、undoDepth、stepImport、ui-flow、STL 的 Bambu Studio 回读；主机 CTest **35/35**、interaction **7/7**。

## 尚未完成 / 边界

- **Gmsh 与 Rad3D 都使用 OpenCASCADE**：这是独立应用/独立读取路径，不是第二套不同内核（如 Parasolid/CAD Assistant）的交叉验证；没有证明其他 CAD 内核的 STEP 兼容性或复杂装配/曲面 STEP 的兼容性。
- 未验证 3MF、STEP 色彩/材质/名称、装配层级；Gmsh 回读只覆盖实体数量、包围盒和体积。
- 仍缺真人 Apple Pencil/触摸完成 A/B、系统 Files picker/确认框人工操作、写盘中途强杀、30 分钟长稳、Q01–Q06 性能与 Android 真实工程编辑范围。
