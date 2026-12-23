# 实体、草图与变换对标及开发计划

以 74a7d94 为开发基线。下表对照 Shapr3D 官方帮助中心与 Rad3D 代码。已有表示找到了可执行路径，不能代表参数、性能或持笔体验相同。未接入指 iPad 产品路径未找到。Android 仍须分别验收原生探针和界面。

## 1. 功能与差距

| 官方操作 | 基线证据 | 还需交付 |
|---|---|---|
| [拉伸](https://support.shapr3d.com/hc/en-us/articles/7874453786908-Tools-menu-Extrude-tool)、[偏移面](https://support.shapr3d.com/hc/en-us/articles/7874400678428-Tools-menu-Offset-Face-tool) | iPad 支持带符号的平面推拉、闭合区域加料和切除、贯穿和旋转。面上草图的方向判断依赖当前支撑面 | 持久化支撑关系、按选区成型、多面偏移、曲面与相切传播、拉伸至目标面 |
| [圆角](https://support.shapr3d.com/hc/en-us/articles/31608086220188-Tools-menu-Fillet-tool)、[抽壳](https://support.shapr3d.com/hc/en-us/articles/7874427098268-Tools-menu-Shell-tool) | 单体多边圆角、倒角、抽壳、并差交已有命令，部分历史数值可重建 | 双距离倒角、多半径圆角、布尔源体保留策略、失败边定位 |
| [扫掠](https://support.shapr3d.com/hc/en-us/articles/7874456833948-Tools-menu-Sweep-tool)、[分割实体](https://support.shapr3d.com/hc/en-us/articles/7874462683036-Tools-menu-Split-Body-tool) | [advanced.hpp](../core/include/rad3d/advanced.hpp) 与 [测试](../tests/advanced.cpp) 已有单路径扫掠和双截面放样 | 缺移动端选择、命令和历史回放。分割需新增几何及多结果引用 |
| [草图绘制](https://support.shapr3d.com/hc/en-us/articles/18816009328284-Sketching-in-Shapr3D)、[约束](https://support.shapr3d.com/hc/en-us/articles/7873983670044-Constraints-overview) | [SketchModel](../apps/ipad/Rad3D/SketchModel.swift) 支持直线、圆弧、圆、矩形、端点与成组移动。存在水平、竖直、等长、平行、垂直、同心、相切、重合和尺寸约束 | 椭圆、样条、构造线、锁定及自由度反馈。腰形槽已具备生成器，仍需产品入口验收 |
| [修剪](https://support.shapr3d.com/hc/en-us/articles/7874324658204-Sketch-menu-Trim-tool)、[偏移边](https://support.shapr3d.com/hc/en-us/articles/7874298998172-Sketch-menu-Offset-Edge-tool) | 能拖动端点和调整弧半径。未找到按交点删除区间和整链偏移入口 | 直线、弧、圆求交与拆分，约束重映射，闭环、自交和退化提示 |
| [草图镜像](https://support.shapr3d.com/hc/en-us/articles/31608150812572-Sketch-menu-Mirror-tool)、[圆周阵列](https://support.shapr3d.com/hc/en-us/articles/31608099119772-Sketch-menu-Pattern-Circular-tool) | [共享运动](../core/interaction/motion.cpp) 有拖动、方向传播和吸附 | 数值平移见首批。后续需基点旋转、镜像、复制、线性与圆周阵列及关联约束 |
| [实体变换](https://support.shapr3d.com/hc/en-us/sections/7768328803228-Transform-menu)、[阵列](https://support.shapr3d.com/hc/en-us/articles/7874397541532-Transform-menu-Pattern-tool) | [实体内核](../core/geometry/solid.cpp) 有移动、复制、旋转、镜像、线性及圆周阵列。基线 iPad 仅提供前五项 | 首批接通单体圆周阵列。仍缺多体、面阵列、方向保持、总范围分布、双点平移和任意轴 |
| [对齐](https://support.shapr3d.com/hc/en-us/articles/7874398317596-Transform-menu-Align-tool)、[缩放](https://support.shapr3d.com/hc/en-us/articles/7874396722460-Transform-menu-Scale-tool) | 有面边点拾取、相机缩放，未找到实体对齐或比例变换命令 | 参考几何配对、翻转与偏距、等比及分轴缩放 |

## 2. 执行顺序与验收

1. **T1，已接入首批工具。** 在 iPad 选单个可见实体，变换菜单中指定世界轴及其经过点。圆周阵列输入含原件的总数与带符号间隔角，可点整圆均布。镜像沿指定法向和经过点选择平面，可保留原件。草图选中后点平移，输入局部 ΔU、ΔV，复用共享运动和求解预览，数值输入优先于吸附。零位移、约束冲突、重复实例拒绝。预览不改版本，取消丢弃，确认一次撤销。验收为 10×10×5 块绕过 (−10,0,0) 的 Z 轴每隔 90° 共四件，总体积 2000 mm³，第五件重复须拒绝。圆心 (80,40) 平移 (−15.1,−31.9) 后应为 (64.9,8.1)，半径仍为 6。
2. **T2，直接操作。** 先做实体平移轴手柄与双点平移，复用拾取和数值键盘。再用选中直边定义旋转轴，手柄命中优先于面，手指保留导航。验收为选端点到端点，世界坐标偏差小于 0.001 mm，旋转 90° 后轴上点不动。补负角、取消和重开。
3. **T3，草图编辑。** 先实现直线与圆弧的区间修剪和引用更新，再做偏移、旋转、镜像及阵列。共享层保存旧边到新边的映射。约束无唯一归属时拒绝并指出冲突。验收十字、相切、开链、带孔闭环和标注重建。
4. **T4，实体编辑。** 先保存支撑面和选区，打通移动端双截面放样与单路径扫掠。再做分割、多面偏移、缩放和对齐。两圆放样、弯管扫掠、平面二分的解析体积与导出回读需一致，目标消失须回滚。
5. **T5，跨平台。** Android 先补真实工程的草图选择与三维视口，再接上述命令。每批同时验证撤销重做、保存重开、iPad 与 Android 互读和实体笔；仅通过 JNI 探针不算产品交付。

本批风险集中在长参数栏、阵列预览开销和约束限制下的平移。下一轮先用 iPad 分屏与真人 Pencil 复测，再决定手柄尺寸和手势阈值。已有文件、几何内核和历史命令优先复用，不另建平台求解器。

## 3. T1 验证记录

- `cmake --build build/mac -j4` 和 `ctest --test-dir build/mac --output-on-failure` 通过 35/35，含上述 C 接口回归。单独执行 `ctest --test-dir build/interaction --output-on-failure` 通过 7/7，未重复计数。
- `cmake --build build/iphonesimulator --config Release --target Rad3DiPad -- -quiet` 和 `./scripts/test-ipad.sh` 通过。新增 circular=ok 校验阵列预览数量、体积及历史角度，translate=ok 校验圆心精确位移和零位移拒绝。文件回读使用原样件，未验证新阵列的跨端往返。
- `./scripts/build-android.sh app` 和 `./scripts/test-android.sh` 通过现有 Android 模拟器探针。未进行本批 iPad 真机安装、真人触笔、Android 新工具 UI 验收。

## 4. T2 首轮 · 实体直接操作

- 在「变换 → 移动」中，Pencil 在 X、Y、Z 彩色端点的 22 pt 范围内起笔时锁定最近轴。轴与视线接近平行时隐藏该手柄，仍可数值输入。投影复用 FaceDrag，固定未选分量，手指继续导航。系统取消恢复起笔前向量，零位移禁用确认。
- 「变换 → 双点平移」先锁定待移动的实体，再点其顶点和任一可见目标顶点。专用顶点拾取优先于面、边和区域，橙圈标识起点。未命中、起点属于其他实体或两点重合时保留当前步骤。目标减起点得到世界坐标位移，允许继续拖动微调。移动原件，确认一次撤销，预览取消不改版本。
- 选中单条直边后可用「变换 → 绕所选直边旋转」。轴属于当前实体，支持倾斜直边。方向按 XYZ 首个显著分量为正确定，反向按钮切换角度符号。曲边、过期编号、整圈拒绝。工程记录 rotateEdge 与边引用，重建时沿用边指纹匹配。旧版读取带有该新工具的历史会报未知工具，应使用更新后的版本。
- 主机测试覆盖斜边旋转 90° 保持轴中点、实体中心移动、体积保持、撤销、历史重开和反向重建。iPad 自检覆盖顶视手柄投影和命中、重复顶点拒绝、精确位移、轴向微调与取消、选边旋转预览。尚未验证手持 Pencil 命中感、遮挡、分屏和多体跨端回存。当前只支持单体，双点目标限已有顶点，旋转轴限本体直边。
- 本轮执行与第 3 节相同的构建及测试命令。macOS 35/35、独立交互 7/7、iPad 模拟器完整自检、Android 模拟器旧接口探针通过。未在真机安装。

## 5. T3 阶段成果 · 草图轮廓工具

进入 iPad 草图编辑后打开「编辑」。修剪直接用笔选区间。其他工具先选择一个或多个元素，按所在轮廓去重，整条轮廓参与变换。面板打开时手指仍能导航，Pencil 不触发新笔画、移动、标注编辑或退出。所有参数基于当前草图平面的 U/V 坐标，长度用毫米，角度用度。

- 修剪按起笔位置拾取最近的边或圆，忽略顶点吸附，在原图上重新命中可改选。以有限曲线的交点和边的端点划分区间，保留未命中部分。闭环可直接去掉整边，整圆至少需要两个不同交点。点在交点、重叠段或仅相切的整圆上无法确定区间时拒绝。
- 断开的链分开保存，未改动边的标注按新轮廓号和边号重建。被修剪边上的水平或竖直约束、整圆转弧后的半径约束会移除。涉及该轮廓的重合约束、目标边的长度或关联约束会阻止修剪，需先解除。
- 偏移保留原件，单线和单弧正值向前进方向左侧，整圆正值增大半径。链使用 OCCT 等距线和交角连接。方向可通过有符号距离和预览确认，断续轮廓、消失或分裂的结果拒绝。带孔轮廓分别偏移，内外轮廓使用同一个距离。
- 镜像用轴上一点和相对 U 的角度定义轴。线性阵列输入每步位移，环形阵列输入中心和每步角度，可按当前总数均布一周。总数含原件，范围 2 到 100。副本为独立几何，不复制约束或保持阵列关联。独立旋转工具尚未接入。
- 预览只读取源版本。取消、无效参数、约束冲突、下游重建失败均不写入。应用一次可整体撤销。主机回归覆盖十字、相切、弧和圆、闭环开口、尺寸重映射、开链与半圆偏移、带孔轮廓批量回滚、镜像弧和两类阵列。

### 验证记录

- 分别执行 `cmake --build build/interaction -j4`、`cmake --build build/mac -j4` 和对应的 `ctest --test-dir <构建目录> --output-on-failure`，最终通过 7/7 和 35/35。期间复现 geometry.preview 测试门闩丢失停止通知，修复测试同步后 `ctest --test-dir build/mac -R '^geometry.preview$' --repeat until-fail:50 --output-on-failure` 连续通过。
- 执行第 3 节的 iPad 模拟器构建、自检及 Android 构建、模拟器探针，全部通过。iPad 的 profileTools=ok 覆盖五个操作的预览数量、同版本连续预览和修剪提交后撤销。Android 验证既有接口，未接入本批工具 UI。未验证真人 Pencil、真机性能或本批新图形跨端回存。
