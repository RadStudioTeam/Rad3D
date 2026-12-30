# BETA-3 建模与下游交付验证

[验收条件](../engineering/plan.md#beta-3-建模与交付) · [产品样件](../01-product.md) · [工程地图](../engineering/structure.md)

基于 develop 的 `261c47c`。项目、网格和切片输入均为合成样件，单位 mm、mm³。macOS arm64，Xcode 27.3，OCCT 8.0.2。应用导出与主机内核输出分别统计。不更改工程格式、引用版本、公开接口或画布渲染。回退可撤回本阶段提交，同时恢复原网格参数和测试入口，重新导出复查，保留源工程和旧交付物。

## 用例映射

约 160 项为开发估算。按执行器的真实单元统计，避免把断言数、重复运行或多个场景引用同一用例当成新增场景。主机 [beta_geometry](../../tests/core/beta_geometry.cpp) 记录 25 种工具各 5 个格子，共 125 个，另有 16 个异常与引用场景。S、F、C、U、R 依次为成功、失败、取消、撤销重做、回存。以下索引与其交叉，不能直接相加。

| 风险组 | 可定位的输入及验收 |
|---|---|
| 草图与闭环 | [beta_sketch](../../tests/core/beta_sketch.cpp) IPAD-003 十组，包括独立选区、嵌套岛孔、开口、构造线、实体面与反向成型。IPAD-009 十二图元的创建、拖动、数值、保存、成型。 |
| 尺寸与约束 | IPAD-009 多点数值与编辑，IPAD-010 关系、自由度、冲突 ID、关联实体重建。两类样条数值格仅支持节点或手柄精确改形，不承诺通用尺寸入口。上述三组共 449 项断言。 |
| 拉伸旋转与布尔 | Extrude、Revolve、Merge、CutDepth、ThroughCut、BooleanCut、BooleanCommon、BooleanFuse 的五格，另含 Loft、Sweep。 |
| 修饰与局部编辑 | Chamfer、Fillet、Shell、OffsetFaces、PushPull、RotateEdge、Split 的五格，A05/A06 超大圆角与壳厚，A11 面索引漂移和丢面。 |
| 变换与阵列 | Linear、Circular、Mirror、Copy、Move、Rotate、Scale、Align 的五格。多孔板另验逐孔切除，不替代阵列工具测试。 |
| 上游重建 | [topology_readback](../../tests/core/topology_readback.cpp) T3 相似轮廓重排、歧义引用拒绝与修复。新增六件均重新打开改上游，再撤销、重做、撤销、保存与重开。 |
| 交换 | A/B 与六件分别输出 STEP、STL。[beta_c_api](../../tests/core/beta_c_api.cpp) 全套 32 场景 1202 断言，含错误扩展名、网格拒绝 STEP、目标文件保护。 |
| 异常 | IPAD-008 A01–A12 覆盖退化、自交、断路、不兼容放样、超限与非有限数。[transactions](../../tests/core/transactions.cpp) TX07 逐点注入前缀、切除中途、建模后与发布失败，检查无部分提交。另验零厚度、切空及恢复后重做。 |

## 主机生产样件

[构建与编辑](../../tests/core/beta_delivery.cpp) 和 [独立解析式参考](../../scripts/check-beta-delivery.py) 分开维护。每件还在重开后尝试将首个尺寸设零，要求不改变体积、修订与历史步数，随后纠正并验证可重做。纠正后撤销会恢复此前的故障诊断，首次测试在这里错误要求可交付，被内核拦截。已分开验证故障恢复与正常编辑撤销。

| 样件 | 尺寸与建模顺序 | 改上游 | 实体 | STEP 理论体积 | STL 实测体积 |
|---|---|---|---:|---:|---:|
| counterbore 沉孔支座 | 60×30×8，(15,15) 打 Ø6 通孔，底面 Ø10 深 3 | 厚 8→9 | 1 | 14400−120π | 14023.165103 |
| enclosure 薄壁壳 | 40×30×16，从底上方 1 切去 38×28 内腔，侧壁 1 | 高 16→18 | 1 | 3240 | 3240 |
| sleeve 旋转轴套 | 半径 5–9、高 24 的矩形绕轴转 360° | 转角 270° | 1 | 1344π | 4220.843990 |
| grid 多孔板 | 60×40×5，x 为 10、30、50，y 为 10、30，六个 Ø4 通孔 | 厚 5→6 | 1 | 12000−120π | 11623.165102 |
| pair 多实体 | 20×10×5 方块及中心 (35,5) 的 Ø8 高 10 圆柱 | 方块厚 5→6 | 2 | 1000+160π | 1502.446524 |
| pipe 扫掠管 | Ø10 沿 Z 直线扫掠 30，再切 Ø6 通孔 | 外半径 5→6 | 1 | 480π | 1507.339576 |

## 下游复验

- 使用独立目录的 Python 3.11、CadQuery 2.6.1 和 Manifold 4.0.0。CadQuery 与 Gmsh 4.15.2 均使用 OCCT。独立网格内核 Manifold 按相同坐标建索引，不修补拓扑。Bambu Studio 02.09.01.70 使用隔离配置和默认切片参数，检查层数、G-code、实体数和尺寸。未验证异构 STEP 内核或实体试打，切片产物不直接用于设备生产。
- STEP 原坐标导入，检查实体有效性、逐体体积误差 ≤0.1%、位置和跨度 ≤0.01 mm。初审指出单独检查两端可能漏掉跨度偏差。补充直径、贯通、槽边长度及与独立参考实体的双向差集，各方向残余 ≤0.001 mm³。等体积薄壁壳内腔横移 0.2 mm 的反例应被拒绝。
- 精细 STL 初次轴套 X 为 17.988811 mm，未过既有 0.01 mm 切片检查。主机反例同样失败。将精细导出的线性、角偏差由 0.03 mm、0.2 rad 调至 0.005 mm、0.1 rad，影响精细 STL 及调用此路径的 3MF，可能增加三角形数与耗时。六件复验最大尺寸误差 0.004946 mm。检查各连通分量、闭合边、朝向及体积。多实体严格要求两件，其他样件仍要求一件。

在已配置主机构建、独立 Python 环境和 Gmsh 路径下运行。输出目录必须是新目录。应用目录指本次模拟器或真机导出含 A/B 的目录。缺少依赖或任一错误必须中止，日志保留在本地。

```sh
cmake --build build/arch-p-host --parallel 5
ctest --test-dir build/arch-p-host --output-on-failure --no-tests=error
build/arch-p-host/rad3d_beta_delivery_test "$NEW_PARTS_DIR"
build/beta3/cad/bin/python -B scripts/check-beta-delivery.py --parts "$NEW_PARTS_DIR" --app "$APP_OUTPUT" --downstream
```

## 最终本地回执

工作区 269 个输入，`python3 -B scripts/workspace-fingerprint.py` 输出 `5bd7106b58c8d899c7aea91d33aac6c8acf90338017e87025ff8ab1460754575`。最后一次真机构建后仅增加 CI 对 B 的 STL 检查，此前指纹 `84e609e3cf9113bf6bcc980ab5aaecdbdc62fb175dc54093e9a27618cc48073e`。网站原有改动不参与。不同构建回执不代替同修订 CI。

主机 44/44，共享交互 7/7。首轮模拟器缺撤销深度回执，第二轮缺内核或拾取回执，均记录为超时。未改时限。停止并行重建后，专用模拟器 Release 的 `scripts/test-ipad.sh` 退出 0，包含两种语言的系统文件打开与各 30 次撤销重做。输入、拖动、切孔 P95 各 100 样本，分别为 11.957、9.241、13.563 ms。日志见本机 `build/b3final/ipad.log` 与 `cad.log`。

真机取 `scripts/test-ipad-device.sh` 的安装、夹具、general-modeling、step-import 与文件取回段，在 M4 Debug 的隔离工程执行。首版修复前 A 网格 524 个三角形，体积 23482.915483。重新安装后导出并独立回读，日志位置由 `build/beta3/final-runs` 记录，几何验证在 `build/beta3/device-final.log`。两平台均在项目回存重开后再导出，两种文件再由新的应用会话分别读取。

| 应用样件 | CAD 与 Gmsh | Manifold 与 Bambu Studio |
|---|---|---|
| A | 一件，80×50×6，中心 (40,25) Ø10 通孔、四角 R3，23482.407105 | 一件闭合，1032 三角形，23482.534203，30 层 |
| B | 原英寸板 50.8×25.4×6.35，副本平移 60，槽 x=62–82、y=2–7。项目保留两件且原件隐藏，STEP 仅一件，7558.532000 | 一件闭合，32 三角形，7558.532256，32 层，三轴最大误差约 0.0000031 mm |

表中网格体积由 Manifold 计算，层数来自设备导出件的切片回执。A/B 每轴尺寸误差 ≤0.01 mm、体积误差 ≤0.1% 的 CI 命令也已本机执行，使用 `scripts/check-stl-mesh.py`。独立 CAD 是 CadQuery（cadquery-ocp 7.8.1.1.post1），六件主机可重复生成的样件只用于工程验收，不承诺 iPad UI 已具备所有参数化编辑入口。

主机最终复验见 `build/beta3/` 下的 `ctest.log`、`interaction.log`、`repeat.log`、`parts-final.log`、`down-review.log`。step_import、topology_readback、transactions、beta_geometry、beta_delivery、threemf 各连续三次通过。沉孔、薄壁、旋转、阵列、多实体与管件均通过独立参考实体比较和切片，等体积偏心反例被拒绝。主机额外运行 `scripts/test-step-hole.sh` 与 `scripts/test-transaction-delivery.sh` 均通过。

独立只读复核 p4audit 已核对工作区输入、返工断言、主机、模拟器和 M4 原始回执，确认本地通过，可提交 develop 送验。

## 远程回执

[GitHub Actions 52699093674](https://github.com/RadStudioTeam/Rad3D/actions/runs/52699093674) 对 develop 的 `8dcb8f3` 完成六项检查。首轮主机内核和 iPad Release、第二轮 iPad Release 未获得 GitHub 托管 macOS ARM64 执行器，三份取消注释均为容量不足。重跑仅涉及失败项，第三轮全部成功，模拟器含 A/B 两件的 STL 检查。未签名 Release 构建不构成分发授权。

独立只读终审 p4audit 已核对提交、输入指纹和三轮 CI，确认 BETA-3 工程验收通过。
