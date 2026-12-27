# iPad 成型和工程恢复回归

- Pencil 点选时先处理工具专用目标。普通区域拾取覆盖可见草图，按射线深度、同深度较小区域、草图编号决定顺序。内孔和岛沿用内核父子关系。双击实体仍限 Pencil，手指导航和空白清除保持原行为。
- 两个分离矩形只成型点中的矩形。嵌套圆选环时扣除内孔。区域通过当前版本的轮廓引用交给内核解析，失效引用拒绝提交。
- 拉伸固定落笔时的相机、法向、视口和半径，只改变位移。相同 50 pt 拖动在预览变化前后应取同一值。预览可取消，正式提交至检查点写入期间禁止取消及切换工程，一次成功提交一次撤销。
- 空草图输入直径或矩形宽高走首笔提交。失败恢复上次成功草图。纯草图经应用保存、打开、恢复应保留图元，撤销至空时只移除本会话的恢复副本，重做重新建立副本。

## 实现位置

| 项目 | 处理 | 回归 |
| --- | --- | --- |
| 指定区域成型 | Swift `ModelEdit.contour` 经 Objective-C++ `formSketch:contour:` 进入 `rad3d_sketch_form_region`；内核用 `regions::analyze(...).cell(contour)` 生成实际轮廓集合，失效轮廓拒绝提交。区域顺序按射线深度、同深度较小区域、草图 id 决定。 | `geometry.sketch_api` 覆盖两分离矩形分别成型、嵌套圆环扣孔、合并/切除/贯穿指定区域及失效轮廓拒绝；iPad `pick` 增加 `overlap=true`。 |
| 纯草图工程 | C ABI 的保存只拒绝空文档（无实体且无草图）；恢复检查点对无实体但有草图的文档写入；撤销至空且没有草图时删除本会话恢复副本，重做重新写入。iOS 打开上限随 `kSchema` 到 21。 | 模拟器 `ui-flow` 的 `numericFirst=ok emptyRecovery=ok`；设备 `ui-flow` 同项通过。 |
| 提交期间取消 | `busy` 覆盖预览以外的正式提交、自动保存、文件操作与切换；编辑条在 busy 时禁用，`cancelEditCommand` 直接拒绝，旧 session 的结果被 revision 校验拒绝。 | `general-modeling` 的 `cancelPreview=1`；iPad 编辑条 / 文件入口有 `guard !busy`。 |
| 固定投影 | 落笔时用当时相机、法向、视口和模型半径建立 `FaceDrag`，后续只更新位移。 | `pick` 的 `projection=true frozen=true`；`general-modeling` 的 `fixedCamera=1`。 |
| 无笔首个图形 | 新草图的 id=0 数值矩形/圆走 `persistStroke` 的首笔提交路径；内核确认成功后更新 `draft` 与 `lastStableDraft`，失败回退上一稳定草图。 | 模拟器与设备 `ui-flow` 的 `numericFirst=ok`。 |
| 重开后多草图区域拾取 | `pickableSketches` 检查所有可见草图，不再依赖单个 `regionSketchID`；同深度按较小区域和草图编号定序。 | `pick` 的 `depth=true overlap=true`；设备 `pick` 通过。 |
| Pencil 限定 | 双击选整实体、拉伸手势、开始空白草图、点选与悬停识别器在注册时只接收 Pencil；`canvasTap` 也保留 `pencil` 门槛。手指导航、缩放、平移和空白清除维持原路径。 | `pick` 的 `tapRules=true`、`navigation=true`；设备 `pick` 通过。 |

## 验证（2026-12-24）

- 主机 `ctest --test-dir build/mac --output-on-failure`：**36/36**；共享交互 CTest **7/7**；`python3 scripts/check-sketch-style.py` 通过。
- iPad 模拟器 `./scripts/test-ipad.sh`：内核、Metal 拾取、重开、文件交付、通用建模、崩溃恢复、撤销深度、帧率、启动、内存、STEP 导入及 `ui-flow` 均通过（`build/ipad-samples/B0EFCB32-4FE4-4F94-AC61-5A2F4EAC96F9`）。
- iPad Air 11-inch (M4，iPadOS 27.2.1) `./scripts/test-ipad-device.sh`：同一套自检通过（`build/ipad-device/07C3DD0B-6B33-4D5F-9567-9DE5CF5E78BA`），末尾重新以正常模式启动应用。
- Android 15（API 35）模拟器 `./scripts/test-android.sh`：M2/M3/M4 原生探针、读范围探针和合成触笔 UI 探针通过（`build/fix7-probe.log`）。
- iPad↔Android 文件互读 `./scripts/test-interop.sh`：板件 A–E、自由建模 F/G、扫掠 H/I 全部通过（`build/fix7b-interop.log`）。

上述为自动/合成输入与真机自动自检，**没有进行人工 Apple Pencil 手感、手指双击或实体 Android 触笔复测**；界面栏的手动操作仍需用户在真机上确认。
