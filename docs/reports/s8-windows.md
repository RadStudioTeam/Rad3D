# S8 R19 放样/扫掠与 R20 对象外观、材质、3MF · Windows 验证报告

日期：2026-12-21 · 版本：Rad3D 0.0.9 · 平台：Windows x64 Release

[开发计划](../04-development-plan.md) · [S7 验证报告](s7-windows.md) · [产品需求 R19/R20](../01-product.md)

## 范围与结论

本轮完成：

- **R19 两截面放样与单路径扫掠**：核心 `loft`/`sweep` 及诊断（空/无效截面/无效路径/不连续段定位/方向不兼容/内核失败），原生窗口“放样 / 扫掠”页（`L` 或文件菜单）支持选择两个已保存草图、预览、作为新实体应用、失败定位反馈。
- **R20 对象颜色与材质**：Body 外观元数据、`Document::setAppearance`、撤销/重做、特征重建元数据保留、视口按对象颜色渲染、“对象外观”页（`C` 或文件菜单）含预设与自定义 hex/材质（UTF-8）。
- **R20 3MF 输出**：3MF Core 1.2 OPC/ZIP（STORE）包，携带可见精确实体与参考网格、对象名称、材质名与 sRGB 颜色；独立 `inspect3mf` 回读校验；应用文件菜单“导出 3MF…”与 `files::export3mf`。
- **工程格式 v7**：持久化 Body color/material（顶层与 base 快照），v1–v6 兼容读取并默认旧外观，v6 夹具回归，严格拒绝矩阵。

**本轮未完成、明确留给下一轮**：R20 的**工程缩略图生成/显示**未实现；R21 插件 API/国际化/发布工程与移动端 P1 仍待开展。不声称完整 R20 或 1.0 已验收。

## 环境与复现

- MSVC 14.44（VS 2022 Build Tools 17.14）、CMake 3.31.6-msvc6、OpenCASCADE 8.0.2、Windows x64。
- `cmake --preset windows-x64`；`cmake --build --preset windows-release`；`ctest --preset windows-release`。
- 主程序：`build/windows-x64/app/0.0.9/Release/Rad3D.exe`，经 [Rad3D.cmd](../../Rad3D.cmd) 启动。
- 核心复现（cwd `build/windows-x64`，PATH 前加入 `.deps/occt/Library/bin`）：

```powershell
.\Release\rad3d_verify.exe advanced
.\Release\rad3d_verify.exe threemf
.\Release\rad3d_verify.exe appearance_io
```

## 自动化结果

全量 **CTest 25/25 通过，53.87 秒**（[日志](../../build/windows-x64/ctest-0.0.9.txt)）。

| 场景 | 结果 | 覆盖 |
|---|---|---|
| `geometry.advanced` | **453 项 PASS**，0.62 s | 两截面放样（矩形/圆/圆对圆/梯形/直线+圆弧/倾斜/垂直异面/反向法向/旋转对齐/偏心）；单路径扫掠（直线/折线/圆弧/闭合圆/闭合多段/带弧回路/斜平面/圆与矩形截面/偏心）；体积与包围盒；空/开放/自交/多轮廓/内孔/不兼容边数/共面/零长/不连续路径（edge i+1 定位）等诊断；无崩溃/异常边界 |
| `geometry.threemf` | **128 条 PASS**（脚本汇总 127 项 = 49 正向 + 78 坏包/错误拒绝），0.24 s | 独立测试内 ZIP 读取器、CRC/STORE/布局、OPC 三件套、basematerials 颜色/材质、UTF-8 名称/材质、隐藏过滤、精确体与参考网格回读、包围盒、导出幂等/覆盖/失败保护、坏 ZIP/XML/模型/单位/索引/颜色/材质拒绝矩阵 |
| `geometry.appearance_io` | **223 项 PASS**，1.63 s | setAppearance 校验与规范化、undo/redo、隔离/显隐/改名/删体、v7 往返、特征基础/重建元数据保留、v6 两夹具与 v5/v4/v1 旧读、v7 缺/坏字段拒绝矩阵、项目库/恢复/备份路径外观保持 |
| `viewer.windows` | **218 项 PASS**，40.08 s | 既有 202 项全部回归 + R19 8 项 + R20 8 项：放样/扫掠页与保存草图选择、放样/扫掠预览与应用、不连续路径第 2 段定位且模型不变、外观页预设/自定义颜色与中文材质、undo/redo 外观、隐藏对象过滤的 3MF 导出与回读、返回工作区 |
| 其余 21 项 | 全部通过 | files/tools/sketch/sketch_objects/constraints/constraints_r17/constraints_io/features/features_io/features_projects/regions/s3/s4/s5/projects/recovery/preview 等全量回归 |

### 外部独立验证（3MF）

用 Python 3 内置 `zipfile` + `xml.etree.ElementTree` 独立读取 [sample.3mf](../../build/windows-x64/test-3mf/sample.3mf)（3 个可见体，隐藏体未导出）：

- `ZipFile.testzip()` 返回 `None`；3 个条目；`unit="millimeter"`。
- `basematerials` 三条基材（ABS 红、PLA 绿、钢 蓝），对象 id `2,3,4`，build items 对应 `2,3,4`；顶点 8/104/832，三角 12/204/1660（合计 1876）。中文/特殊字符显示受控制台编码影响，文件的 UTF-8 字节与核心 `inspect3mf` 的逐字符断言均通过。
- **未安装 Cura/PrusaSlicer/Bambu Studio/3D Builder 等第三方切片器**：未做切片器导入实测；外部验证限于独立 ZIP/XML 解析。

## R19 实现摘要与边界

### 放样 `loft(A,B)`

- `BRepOffsetAPI_ThruSections(true, true, Precision::Confusion())` + `CheckCompatibility(true)`；两截面间线性直纹放样；结果校验单 solid、`BRepCheck` 有效、有限正体积与有限包围盒。
- 每个草图恰取一个外轮廓：`circle`（半径>0）或闭合 chain（无 restart、无内孔、无自交）；空草图为 `EmptySketch`，多轮廓/内孔返回 `InvalidSection`（多余/孔轮廓 1-based 的 `contour`），无效边定位 `edge`。
- 支持 circle–circle（圆不同大小、面内旋转、斜置、反向法向、垂直异面）与同边数闭合 chain–chain（直线/圆弧混合、双弧圆、跑道、D 形、矩形→梯形、4 边混合）；边数不同拒绝 `InvalidSection`。
- 对齐：A 归一到 UV-CCW；B 在 2 种绕向 × 全部循环起点中选择世界横向偏移平方和最小者，减少扭曲；非平行截面点对应为启发式。
- 边界：共面或同心截面无法确定放样方向 → `Orientation`；垂直/相邻平面但相交或共边（例如共享铰链边）时 OCCT 返回 `IsDone=false` → `KernelFailure` 并给出提示（未尝试裁切/重新参数化）；不规则且无自然对应的截面可能失败或产生非预期连接。

### 扫掠 `sweep(section,path)`

- `BRepOffsetAPI_MakePipeShell`；路径固定在单草图平面内，使用 `SetMode(path.plane.normal)` 固定副法向 + `RightCorner` 斜接折角。截面从自身草图平面刚体变换至路径起点（Z=初切向，X=截面 right 在垂直切向平面的投影，退化取 up，Y=T×X），保持 mm 尺寸与偏心。
- 截面须单一闭合圆/闭合链；路径须单一 profile 的一条连续链（直线/圆弧，开放或闭合）；多轮廓路径 `InvalidPath`；`restart` 造成的不连续优先报告 `PathDiscontinuous`，`edge=i+1`（chain[i].restart）且 message 含 segment/edge；零长段、共线弧、重复 through、NaN → `InvalidPath` 带 edge。
- 成功实例：圆截面 r2 沿 XZ 平面长 20 直线 → 体积 251.327 mm³；折线、圆弧、闭合圆路径、闭合多段/带弧回路、矩形/双弧截面与偏心截面均验证。
- 边界：自交扫掠多数由 `BRepCheck`/体积拦截为 `KernelFailure`（如截面宽于弯曲半径）；**沿闭合圆路径且截面半径大于路径半径等重度自重叠情形，OCCT 仍返回 valid/正体积，未做独立自交检测**；降级/极小曲率路径可能内核失败；不支持多路径/多截面混合、扭转/缩放控制。

### UI（R19）

- `L` 或“文件 → 放样 / 扫掠…”进入；组合框选择“两截面放样/单路径扫掠”与两个已保存草图；说明区随模式更新；窗口 footer 提示。
- “预览成型”：同步构建；失败在反馈区显示中文原因（含草图/轮廓、断开段边号）且工程不变、应用按钮禁用；成功在视口显示候选（候选 Document 内临时新体，不写当前工程），显示体积/包围盒。
- “应用为新体”：`Document::add` 写入当前工程为新 body，状态转脏/自动保存，回工作区并显示 Note。
- **限制**：放样/扫掠为直接建模新体，**不记录为参数特征**；若当前工程已有特征历史，应用会按 R18 规则分离历史（预览反馈会提示）；预览同步执行，未复用后台异步预览队列；草图需先通过草图页“完成草图”保存（不能直接选成型特征生成的隐藏草图 UI？实际列表含全部草图，未限制隐藏/已用草图）。

## R20 颜色、材质与 3MF 实现摘要

### 外观模型

- `Body` 增加 `color`（`#RRGGBB` sRGB，默认 `#4A90D9`）与 `material`（UTF-8 基础材质名，默认 `ABS`）。
- `Document::setAppearance(id,color,material)`：颜色必须 `#RRGGBB`（大小写 hex 均接受并规范大写）；材质按空白 trim 后 1–64 **字节**、不得含控制字符；无效抛 `std::invalid_argument`；相同值 no-op；否则提交一次 undo，不分离特征历史。
- 特征重建时保留当前实体的名称/可见性/颜色/材质；base 快照保留捕获时外观；`Library::create/copy` 保留历史与外观并赋新身份/revision 0。
- 视口：活动实体按自身颜色显示；非活动实体颜色与灰色 `#AEB9C7` 按 55%/45% 混合以保留活动区分；参考网格也应用颜色。工程打开/重建后同步。
- 边界：仅每体单一基础色与一个材质名，无贴图/PBR/透明度/面级着色；UI 材质编辑为 UTF-8 文本 + 8 预设，颜色为 9 预设 + 自定义 hex；GUI 不提供批量选择/多选改色（对象列表逐体，active 体）；STEP/STL 导出不携带外观（STEP 颜色导入也不保留）。

### 对象外观页（`C`）

- 目标为当前活动实体；显示 `#id 名称`；颜色 9 预设/材质 8 预设（ABS、PLA、树脂、钢、不锈钢、铝、橡胶、尼龙）与可编辑 hex/材质文本框；应用后写 `setAppearance`、置脏、视口刷新并反馈。
- 自定义中文/UTF-8 材质经 `WideCharToMultiByte` 转 UTF-8 传入；颜色必须 ASCII 16 进制；错误（非法 hex/空材质/>64 字节/非法 UTF-8）反馈且不修改工程。外观元数据步骤可撤销/重做。

### 3MF 输出与独立回读

- `exchange::write3mf(doc)` 返回字节；`files::export3mf(doc,path)` 经 `files::writeAtomic` 原子写入（空路径/写失败抛错且不破坏已有目标）。
- 仅导出 `visible` bodies，按 `doc.bodies()` 顺序；精确实体以精细偏差 0.03 mm 网格化后输出，参考网格复用已有三角剖分（`Solid::meshTriangles` 已实现参考网格分支；threemf.cpp 另有 STL 回退容错）。无可见体或无三角形抛错。
- ZIP：STORE（method 0）、UTF-8 名称 flag 0x0800、固定 1980-01-01 时间戳（确定性输出）、自实现 CRC-32；条目 `[Content_Types].xml`、`_rels/.rels`、`3D/3dmodel.model`。
- OPC：正确 content types/relationship；`3dmodel.model` 为 3MF Core 2015/02 命名空间，`unit="millimeter"`、`xml:lang="en-US"`；`<basematerials id="1">` 每导出对象一条 `<base name="材质" displaycolor="#RRGGBBFF"/>`，对象 `id=2+i`、`pid=1`、`pindex=i`、`name=名称`，每对象独立顶点表（double 位模式去重、跳过零面积/退化三角形），build 每对象一个 item。
- XML 转义 `& < > " '`；名称/材质 UTF-8（含中文、间隔号、astral emoji）；拒绝非法代理对、控制字符、非法颜色、空材质、空网格、非有限坐标；`std::to_chars` 12 位有效数字。
- `inspect3mf(bytes)` 完全独立重读（不缓存写出信息）：自实现 ZIP EOCD/中央目录/本地头交叉验证、CRC/大小/区间/重叠/重复条目/DEFLATE 拒绝；OPC 命名空间、content types、关系 target；自写 XML 拉取解析（实体/字符引用、CDATA、注释、单双引号、重复属性/不匹配/DOCTYPE/非法 UTF-8 拒绝、深度限制）；模型命名空间/unit/basematerials/pid/pindex/vertices/triangles/索引范围/零面积/build item 唯一覆盖；输出每对象名称、材质、`#RRGGBB`、三角数与包围盒。拒绝时抛 `std::runtime_error`。
- **3MF 子集限制**：仅 STORE、无 ZIP64/压缩/加密；不写/不读取 components、build item transform、切片器生产扩展、缩略图、`3D/_rels`、`Metadata/model_settings.config`；`inspect3mf` 对未来 deflate 或真实切片器附加元数据可能拒绝（write3mf 产物自洽）；外部第三方 slicer 未验证；`writeAtomic` 256 MiB 上限继承；参考网格 STL 回退为 float 精度（直接 `meshTriangles` 路径为 double 三角化）。

### v7 工程持久化与迁移

- `kSchema=7`；`schemaVersion:7`；open 接受 1–7。每个顶层对象与 `featureHistory.base.objects` 对象写 `"color":"#RRGGBB"`、`"material":"..."`。
- v7 读取严格要求：color 必须规范大写 `^#[0-9A-F]{6}$`（小写/混合大小写拒绝——`setAppearance` 接受小写并规范化，但 v7 磁盘值只接受大写）；material 去首尾空白后 1–64 字节、无控制字符、合法 UTF-8，读取后 trim 规范化；缺任一字段拒绝。
- v1–v6 无字段时使用默认 `#4A90D9`/`ABS`；v6（及更早）若出现 color/material 字段则拒绝（与已有新字段版本门控一致）。v6 夹具 `tests/fixtures/v6/{sample-a,constrained}.rad3d`（sample-a 为 R18 特征历史 v6，constrained 为旧约束 v6）读取版本 6、原件字节不变、默认外观；重存 v7 保留几何/约束/特征并写默认/当前外观。v5/v4/v1 夹具旧行为保留。
- 应用 legacy 路径更新为 `<7`（v1–v6 只读载入并提示另存 v7）；项目列表旧版标 `<7`。
- **兼容性**：旧应用（0.0.8 及更早）不能读取 v7；v7 中 base 外观为捕获时值，当前体为 live 值，重建后当前体保留 live 元数据。

## 故障/边界矩阵（摘录）

| 场景 | 实测 | 结论 |
|---|---|---|
| 放样：矩形 20×20→10×10、高 10 | 体积 2333.333 mm³，单实体 | 通过（窗口+核心） |
| 放样：斜置/垂直异面/反向法向/圆、混合弧边 | 逐项单/多体、包围盒、有效性 | 通过（453 项内） |
| 放样：共面/同心、边数不同、空/开放/自交/多轮廓/内孔、共享铰链边 | `Orientation`/`InvalidSection`/`EmptySketch`/`KernelFailure`，定位字段按约定 | 通过 |
| 扫掠：圆 r2 沿直线长 20；折线/圆弧/闭合路径/偏心/矩形 | 直线体积 251.327 mm³；其余有效单实体 | 通过（窗口+核心） |
| 扫掠：restart 断开（chain[1] restart=(2,0)、end=(12,0)） | `PathDiscontinuous edge=2`，UI “第 2 段边处断开”，工程不变、Apply 禁用 | 通过（窗口+核心） |
| 扫掠：多轮廓/零长/共线弧/NaN 路径、空或开放截面 | 对应 `InvalidPath`/`InvalidSection`/`EmptySketch` 带定位；不崩溃 | 通过 |
| 扫掠：重度自重叠（截面半径 > 闭合圆路径半径） | OCCT 返回有效正体积，未独立检测 | **已知限制，未拒绝** |
| 外观：默认/自定义/中文材质/大小写 hex/64 字节边界/超长/控制符/未知 id | 规范化大写与 trim；非法 `std::invalid_argument`；no-op 不提交 | 通过（223 项内） |
| 外观：撤销/重做、隐藏/隔离/改名/删体、特征重建、项目复制/迁移/恢复 | 保留；不分离历史；副本独立；恢复备份/候选保持 | 通过 |
| 3MF：多体不同颜色/材质、隐藏体、中文/emoji 名称、参考网格、混合切割体 | 对象顺序/数/三角/bbox/颜色/材质全部回读一致；隐藏体不导出 | 通过（128 PASS） |
| 3MF：空/全隐藏、空路径、目录不存在、写入失败 | 抛错，既有目标不被破坏 | 通过 |
| 3MF：坏 ZIP/CRC/OPC/XML/unit/索引/零面积/颜色/材质等 78 类 | `inspect3mf` 抛 `runtime_error`，不崩溃 | 通过 |
| v7 往返、base 外观、v6 夹具、v5/v4/v1 旧读、v7 拒绝矩阵 | schema/字段/字节/默认/原文件不变 | 通过（features_io 382 项、appearance_io 223 项等） |
| 回归 | S3 样件 A、S4/S5/S6/S7、约束/区域/项目/恢复/预览；CTest 25/25；viewer 218 PASS | 通过 |

## 下一轮建议（S9）

1. R20 工程缩略图：视口离屏/截图生成 PNG、工程存储与项目列表/详情显示，复制/重命名/回收站/恢复/备份的缩略图一致性。
2. R21 国际化：中英文 UI/错误与格式切换，工程/3MF UTF-8 与测试。
3. R21 插件 API 与示例（稳定接口、隔离/版本校验、失败不影响核心文档）。
4. 1.0 发布工程：版本 1.0.0、安装/启动脚本、变更记录、发布检查清单与全量回归；继续如实记录 Android/iPad 缺失环境，不声称双端 1.0。
