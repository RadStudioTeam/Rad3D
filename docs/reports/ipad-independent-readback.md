# 独立切片器回读：Bambu Studio 读取并切片通用 A 的 STL 导出

2026-12-22 · [通用建模 A](ipad-general-modeling-a.md) · [通用建模 C](ipad-general-modeling-c.md) · [B 首轮](ipad-step-import-b.md) · [移动端交付计划](../07-mobile-delivery-plan.md) · [当前状态](../../STATUS.md)

## 结论

用本机已安装的 **Bambu Studio 02.09.01.70**（独立于 Rad3D/OCCT 的切片器）读取 iPad 真机与模拟器导出的通用 A 样件 STL，并实际切片：

```text
Independent slicer (BambuStudio-02.09.01.70):
  info: {"size": {"X": 80.0, "Y": 50.0, "Z": 6.0}, "volume": 23482.912109, "facets": 524, "parts": 1, "manifold": true}
  slice: {"layers": 30, "gcode": "plate_1.gcode", "gcode_bytes": 403386, "peak_rss_mb": 121.02}
PASS independentReadback slicer=BambuStudio manifold=1 parts=1 size=80x50x6 slice=ok workload=F64E95C1-AF7A-4798-B21D-E4D7038B2665 stem=general-modeling-A.stl
```

（上面的 `peak_rss_mb` 为真机 STL 在宿主 Mac 上切片时的值；模拟器回读为 120.86 MB，gcode 403386 字节，30 层。切片器内存会随运行波动，之前在约 110–117 MB，这里只记录本次运行。）

这补上了“独立 CAD/切片器回读”的 **STL 网格侧**：

- 尺寸：Bambu Studio 读出 **80 × 50 × 6 mm**，与 A 样件一致。
- 拓扑：`manifold = yes`、`number_of_parts = 1`、`number_of_facets = 524`。
- 体积：Bambu Studio 的 STL 体积 **23482.912109 mm³**，与 Rad3D 精确 B-rep 体积 **23482.407105 mm³** 差约 0.505 mm³（约 0.002%），来自 STL 网格化；验收容差 0.2%。
- 切片：`return_code = 0`、`error_string = Success.`；生成 `plate_1.gcode`，30 层，非空；不是只做了文件存在检查。

## 实现

- [Rad3DApp.swift](../../apps/ipad/Rad3D/Rad3DApp.swift) `generalModelingSelfCheck`：A 的 STEP/STL 导出后，复制到应用临时目录的稳定名 `general-modeling-A.stl` / `.step`，供宿主机拉取。
- [scripts/test-independent-readback.sh](../../scripts/test-independent-readback.sh)：
  - 调用 Bambu Studio CLI `--info`，解析 `size_*`、`volume`、`number_of_facets`、`number_of_parts`、`manifold`；
  - 断言尺寸、零件数、流形和体积容差；
  - 调用 `--slice 0`，解析 `result.json`（`return_code`/`error_string`）与 `plate_1.gcode`（层数/大小）；
  - 输出 `PASS independentReadback ...`，保留 `info.log`、`slice/result.json` 与 gcode。
- [test-ipad.sh](../../scripts/test-ipad.sh)：generalModeling 后复制 STL/STEP 到 `build/ipad-independent/<run>/`，全套末尾在 Bambu Studio 可用时运行回读。
- [test-ipad-device.sh](../../scripts/test-ipad-device.sh)：从 iPad 的 app data container 拉取 `tmp/general-modeling-A.stl/.step` 到 `$out/`，全套末尾在宿主 Mac 上运行同一回读脚本；未安装 Bambu Studio 时只打印 SKIP（本次已安装并实际运行）。

## 证据

- iPad 模拟器（Release）：`PASS independentReadback slicer=BambuStudio manifold=1 parts=1 size=80x50x6 slice=ok ... stem=general-modeling-A.stl`；回读文件在 `build/ipad-independent/8DFC19B3-6CAC-4E77-B6F2-BB842199CF57/readback/`，samples 在 `build/ipad-samples/8DFC19B3-6CAC-4E77-B6F2-BB842199CF57`。
- iPad Air 11-inch (M4) 真机（iPadOS 27.2.1）：同一回读通过；设备报告与导出的 `general-modeling-A.stl/.step` 在 `build/ipad-device/F64E95C1-AF7A-4798-B21D-E4D7038B2665/`；Bambu 回读在 `build/ipad-independent/F64E95C1-AF7A-4798-B21D-E4D7038B2665/readback/`。
- 该真机套件同时通过 kernel、pick、reopen、fileDelivery、generalModeling（含 C）、crashResume、undoDepth、stepImport、ui-flow；主机 CTest **35/35**、interaction **7/7**。

## 尚未完成 / 边界

- **本报告只独立回读了 STL（网格）**：Bambu Studio 不能读取 STEP（`--info` 报 Unknown file format）。STEP 的独立应用回读另见 [独立 STEP 回读](ipad-independent-step.md)（Gmsh）；但 Gmsh 与 Rad3D 同属 OpenCASCADE，不是异构内核，没有使用 FreeCAD/CAD Assistant/其他 CAD 核。
- 切片器运行在**同一台 Mac 的宿主环境**，不是另一台机器或真实打印机；没有实际打印/首层/支撑/尺寸测量。
- 回读的是通用 A 自动路径导出的 STL，不是 B 的切槽/隐藏/仅导出新体 STL，也不是用户手绘工程。
- 仍缺真人 Apple Pencil/触摸完成 A/B、系统 Files picker/确认框人工操作、写盘中途强杀、30 分钟长稳、Q01–Q06 性能、Android 真实工程编辑范围。
