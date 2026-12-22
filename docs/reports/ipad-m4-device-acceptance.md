# Rad3D iPad 真机验收（M4）

2026-12-22 · [M4 完成报告](m4-shared-picking-interop.md) · [M3 完成报告](m3-shared-interaction.md) · [iPad 开发计划](../05-ipad-plan.md) · [当前状态](../../STATUS.md)

## 结论

在已配对的 **iPad Air 11-inch (M4)** 上重新构建、安装并运行了当前 Debug 版（0.1.0，构建 `1`，Apple Development 签名、Developer Mode 已启用）。**自动真机验收通过**：

- M0/M1/M2/M3/M4 的现有真机套件：kernel（10 轮建板/撤销/重做、自由建模、推拉、笔迹/弧识别、拖动、组移动、端点吸附、共享回放等）、Metal 三维拾取、工程重开/STEP/STL、UI-flow。
- M4 新增的共享三维选择/面推拉：kernel `pushPull=ok`，`pick` 行的六向命中、面/边/顶点和 `projection=true` 都通过；iPad 截图见 [m4-device-pushpull.png](../references/m4-device-pushpull.png)。
- M4 双端互读的**真机侧**：iPad 创建 `.rad3d`、打开 Android 保存的 stage 2 并圆角到 stage 3、核验 Android 回存文件、再次回存；Android 模拟器随后验证真机回存的文件。报告与文件都在本机 `build/ipad-device/4909ED44-058B-4612-A4AE-653799C0BFA4/`（构建产物不入库）。

**仍不是完整 M4 移动验收。** 上述是自动化和合成输入的真机验收：没有人工用 Apple Pencil 实际落笔/推拉，没有手写触控精度、掌触、压力/倾角/悬停、手感和真实文件选择器记录；也没有 P95 延迟、60 FPS、内存/发热、30 分钟长稳或 Q01–Q06。Android 实体触笔、Android 全工具 UI 也未验收。

## 设备与构建

| 项 | 值 |
|---|---|
| 设备 | iPad Air 11-inch (M4)，型号 `iPad16,9`，物理设备（非模拟器） |
| 系统 | iPadOS 27.2.1，构建 `24B156`，arm64e，8 核，256 GB |
| 连接/状态 | 有线连接，paired、booted，Developer Mode Enabled |
| 应用 | `org.rad3d.ipad`，版本 `0.1.0`（构建 `1`），Debug iphoneos，Apple Development 自动签名 |
| 验收命令 | `./scripts/test-ipad-device.sh <DEVICE_UDID> <DEVELOPMENT_TEAM>` |
| 结果目录（本机） | `build/ipad-device/4909ED44-058B-4612-A4AE-653799C0BFA4/` |

不把设备 UDID、ECID、序列号或签名团队标识写入仓库。构建日志中有两条既有 Swift 警告（`PencilArcTracker` 局部 `var` 未变更），没有构建错误。

## 自动真机结果

### 现有设备套件

| 阶段 | 真实输出（报告文件） |
|---|---|
| kernel | `PASS sessions=10 bodies=1 volume_mm3=23482.407105255374 plate=ok files=ok free=ok pushPull=ok stroke=ok freeLine=ok jitter=ok liveArc=ok arcLift=ok inspector=ok drag=ok groupMove=ok endpointSnap=ok replay=ok mixed=ok sketch=ok` |
| pick | `PASS faces=[2, 5, 6, 7, 1, 10] rims=12,22 距离 74.000 mm 间距 6.000 mm · 面积 7,827.469 mm² 直径 Ø10.000 mm · 周长 31.416 mm projection=true` |
| reopen | `PASS reopen STEP STL` |
| ui-flow | `PASS ui-flow sketches=2 objects=copy/rename/visibility/delete constraints=4 dimension=100→120 rebuild=ok undo=ok viewCube=ok` |

`pick` 的 `projection=true` 和 kernel 的 `pushPull=ok` 在本次真机上使用 M4 的共享 `rad_face_drag_*`/`rad_pick3d_nearest_v1`/`rad_selection3d_tap_v1` 路径；`kernel` 同时覆盖 M3 的共享拖动/数值/识别和共享槽。

### M4 真机互读

真机通过 `devicectl` 的 `appDataContainer` 传输和 `--verify-interop` 启动，使用与模拟器同一套 C ABI 互读模式：

| 步骤 | 输入/输出（主机可见文件） | 真机报告 |
|---|---|---|
| iPad 新建板坯 | 输出 `A-device.rad3d` | `PASS ipad create stage=1 body=1 volume=24000.000000 revision=1` |
| iPad 打开 Android 保存的 stage 2（`B-android.rad3d`）做圆角 | 输出 `C-device.rad3d` | `PASS ipad edit stage=3 body=1 volume=23482.407105 revision=3` |
| iPad 核验 Android 回存文件（`D-android.rad3d`） | `verify-D.txt` | `PASS ipad verify stage=3 body=1 volume=23482.407105 revision=3` |
| iPad 再次回存 | 输出 `R-device.rad3d` | `PASS ipad resave stage=3 body=1 volume=23482.407105 revision=3` |
| Android 15 arm64 模拟器核验真机回存文件 `R-device.rad3d` | `android-verify-R.txt` | `PASS android verify stage=3 body=1 volume=23482.407105 revision=3` |

这说明真机侧确实完成了新建、打开 Android 工程后编辑、核验、回存，并且 Android 能读取真机回存文件。它没有覆盖 Android UI 手动导入、iPad 系统文件选择器、复杂草图/约束/特征工程或 `.recovery` 跨端。

### 真机截图

![iPad Air 11-inch (M4) 推拉预览：8 mm，体积 54,792.283 mm³，预览未提交](../references/m4-device-pushpull.png)

截图由真机启动 `--show-free --show-pull` 后通过 `devicectl device capture screenshot` 获取，显示 8 mm 推拉预览、体积 54,792.283 mm³ 和「预览·未提交」。这是自动化样例状态，不是人工笔触；也未提交该预览。

## 未完成的人工/硬件验收

- **真实 Apple Pencil**：没有人工落笔、拖动端点、推拉平面或双点/双击手势；`test-ipad-device.sh` 的输入均为合成点或直接调用共享/内核路径，不等于真实触控手感。
- **触控系统**：掌触、压力、倾角、悬停、左右手、旋转/分屏、键盘弹出和系统取消触摸未做人工验收。
- **性能/长稳**：没有 60 FPS、输入/预览/提交 P95、内存/发热、100k 三角形或 30 分钟连续编辑数据；本轮只有主机 `interaction_bench` 量级基线，不能替代真机指标。
- **文件/交付**：系统文件选择器、导出到「文件」、外部 CAD/切片器复核、文件冲突、写入失败提示没有在本轮重做；`reopen` 仅验证应用内导出后回读。
- **Android**：没有 Android 实体触笔设备；Android UI 仍是最小直线草图，M4 互读的 Android 编辑仍是 C ABI 板件步骤。
- **产品验收**：Q01–Q06、VoiceOver、无笔/浅色/深色全流程仍属于后续；本报告只证明 M4 自动真机套件与真机互读通过。

## 复现要点

1. 用团队签名环境运行 `./scripts/test-ipad-device.sh <UDID> <TEAM>`；脚本会重建 Debug iphoneos、安装、依次运行 kernel/pick/reopen/ui-flow 并校验报告前缀。
2. 真机互读使用已安装的 Debug 包：`xcrun devicectl device copy to --device <id> --domain-type appDataContainer --domain-identifier org.rad3d.ipad --source <host file> --destination tmp/<name>`。
3. 通过 `xcrun devicectl device process launch --device <id> --terminate-existing --environment-variables '<JSON>' org.rad3d.ipad --verify-interop` 运行 `RAD3D_INTEROP_ACTION=create|edit|verify|resave`；相对文件名由 `InteropCheck.swift` 解析到应用 `tmp`。
4. 用 `xcrun devicectl device copy from ... --source tmp/<report>` 取回报告；真机圆角后的 `C-device.rad3d` 等文件保留在 `build/ipad-device/4909ED44-058B-4612-A4AE-653799C0BFA4/interop/`。

本轮真机验收对应代码提交 `7645d76`（`Support sandbox-relative interop paths on physical iPad`），其后本报告与截图单独提交。
