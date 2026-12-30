# Rad3D 中英术语表（R21 国际化）

本表是 Rad3D R21「中英文界面和术语表」的术语基线，供后续 `core/src/i18n/strings_*.cpp` 与 `apps/windows` 的英文文案编写、评审和窗口测试使用。中文列给出中文界面原文或术语词根；实际注册源键必须与界面显示的中文逐字符一致，英文列是英文界面应采用的译法。

- **效力与现状（1.0.0 更新）**：核心国际化基础设施（[i18n.hpp](../core/include/rad3d/i18n.hpp)、[i18n.cpp](../core/src/i18n/i18n.cpp)、[核心测试](../tests/core/i18n.cpp) 234 项）与本术语表已在 1.0.0 接入全部 UI 文案：四组 `core/src/i18n/strings_*.cpp` 共 605 条 / 593 唯一键；`python3 scripts/check-i18n-keys.py` 核对 Windows 文案调用与动态约束名称均有英文条目、占位符顺序一致且无重复键冲突；`viewer.i18n` 在 8 个 UI 状态扫描 113 条可见控件文本无中文残留、`missingKeys=0`；中文 `viewer.windows` 238 项回归通过。实际英文文案以 `core/src/i18n/strings_*.cpp` 与窗口实现为准；本表是术语与一致性规则，功能范围与限制以 [README](../README.md)、[当前状态](../STATUS.md) 与 [S9 回归基线](reports/s9-windows.md) 为准。**已知例外/说明**：① 用户自定义/工程数据中的材质名不翻译，但外观页内置材质预设（如 钢/Stainless steel、树脂/Resin）在英文模式显示并写入本地化预设名；② core 自动生成的 ToolApply 特征名仅做英文显示层本地化（不改存储数据）；③ 核心特征错误诊断统一为纯英文技术文本，旧工程错误字符串按数据保留；④ 语言切换下一次启动生效；未做逐屏英文布局截图验收。
- **范围**：只约定界面文案的译法、标点、占位符与歧义词。`contour`、`region`、`solid`、`body` 等 C++ 标识符、工程格式字段名与命令行参数不在本表约束内，保持原样。

## 1. 文案范围与一致性规则

1. **只翻译界面文案**：菜单、按钮、标题、标签、提示、状态、错误、警告与对话框可以按本表翻译。工程名、文件名与路径、文档 ID、草图名、对象/实体名、特征与约束 ID、材质名、导入数据名以及一切用户数据**不翻译、不改写**；切换语言只改变界面文字，不改变工程文件内容、几何、单位或任何数据字段。
2. **中文为源键**：代码中的中文字符串（与中文界面显示逐字符一致）是 `T(...)` 的注册键；英文界面按精确键查表。英文缺失时回退显示中文源并记入缺失日志（`missingKeysForTest()`）。同一中文键的中文与英文由同一条 `Entry` 维护，不要只改一边。
3. **英文大小写与标点**：英文采用 sentence case——菜单项、按钮、标签、列标题、状态与提示句首字母大写，其余小写；专名与缩写（`Rad3D`、`3MF`、`STEP`、`STL`、`UTF-8`、`XY`/`XZ`/`YZ`、`U`/`V`、`G`/`F`/`T`/`H`/`S`/`M`/`E`/`C`/`L`/`D`/`P`、`Windows`、`OpenCASCADE`）保持原样。中文沿用现有全角标点（，。：；（）“”）；英文使用半角标点，仅当原文带引号时用弯引号 `“…”`（如 `“Apply”`）。中文与英文、数字、单位之间保留一个半角空格（如 `3MF 输出`、`6 mm`），英文同理（`6 mm`、`Open 3MF`）。
4. **省略号与箭头**：会打开对话框或进入下一页的动作在两种语言都用单个省略号字符 `…`（U+2026），不用三个句点 `...`，例如 `另存为…` → `Save As…`；下拉箭头 `▾` 原样保留，例如 `文件 ▾` → `File ▾`。
5. **快捷键不译**：按钮或菜单里的快捷键字母/数字保持原键位与相对位置，不因翻译而移动或改写。例如 `保存  S` → `Save  S`，`工具  M` → `Tools  M`，`草图  S` → `Sketch  S`，`测量  D` → `Measure  D`，`选面  1` → `Select face  1`，`网格  G` → `Grid  G`，`适配  F` → `Fit  F`，`俯视  T` → `Top  T`，`等轴  H` → `Iso  H`。
6. **占位符逐字保序**：printf 风格（`%d`、`%.2f`、`%s`、`%ls`）与花括号（`{0}`）占位符在两种语言中必须数量相同、顺序相同、类型相同，不得翻译、增删或重排；格式串内的说明文字按本表翻译。含占位符的句子整句注册，不用片段拼接。
7. **单位与数字**：`mm`、`°`、`mm³`、`%` 等符号不翻译；两种语言使用相同的数值格式与小数位（小数点为 `.`，不加千位分隔符）。数值与 `mm`、`mm³` 之间保留一个空格（`6 mm`、`32.5 mm³`），度数紧贴数字（`360°`）；字段标签用括号标注单位：中文 `距离（mm）`，英文 `Distance (mm)`。语言设置不改变单位或数值。
8. **不译的标识**：文件扩展名与格式名按原样（`.rad3d`、`.bak`、`.lock`、`.step`、`.stl`、`.3mf`、`3MF`、`STEP`、`STL`、`UTF-8`、`sRGB`、`#RRGGBB`）；按键名（`Ctrl+N`、`Ctrl+S`、`Ctrl+Shift+S`、`Ctrl+O`、`Ctrl+I`、`Esc`、`P`、`E`、`C`、`L`、`D`、`S`、`M`、`G`、`F`、`T`、`H`、`1`、`2`）与环境变量名（`RAD3D_LANG`、`RAD3D_LANGUAGE_FILE`）不译；错误或状态中引用的特征编号、约束 id、边序号、修订号、文档 ID 与文件名保留原值。
9. **歧义词必须分译**，不得一词通吃：
   - `旋转`：成型特征（绕轴旋转）用 **Revolve**；工具/视图旋转用 **Rotate**。
   - `复制`：工具/对象复制用 **Copy**；项目页复制工程用 **Duplicate**；`复制体` 用 **Copied body**。
   - `合并`：几何布尔/特征动作用 **Fuse**；`并集` 用 **Union**；`差集` 用 **Difference**；`交集` 用 **Intersect**。工程库中的“复制/合并”语境不套用几何词。
   - `竖直` 用 **Vertical**；`垂直`（约束/正交）用 **Perpendicular**。
   - `网格`（视口网格）用 **Grid**；`参考网格` 用 **Reference mesh**；`网格化`（动词）用 **Tessellate**。
   - `尺寸`：几何大小/输入框用 **Size**；约束/标注用 **Dimension**。
   - `实体` 用 **Body**；草图 `图元` 用 **Entity**；`基元` 用 **Primitive**；`对象` 用 **Object**。
   - `恢复`（回收站恢复工程）用 **Restore**；自动保存/恢复候选语境的名词用 **Recovery**（如 Recovery candidate、Recovery snapshot）；不要用 Recover 表示按钮动作。
   - `历史`：撤销/重做历史用 **History**；`特征历史` 固定用 **Feature history**。
   - `省略` 不作术语；`移除`/`删除` 统一按对应按钮的既有键处理。
10. **状态与错误必须如实**：先说明发生了什么，再给原因或下一步；保留用户数据原文；不把未实现、未验证或受限的能力写成已完成（例如 3MF 只描述 STL/3MF 子集的实际能力，不声称第三方切片器导入已验证）。中文与英文表达相同的事实、数值、范围与限制。格式示例：`保存失败，工程未写入` → `Save failed. The project was not written.`；`自动保存失败，请检查磁盘` → `Autosave failed. Check the disk.`
11. **语言名称**：语言选择器使用各语言本名 `中文`、`English`（即 `i18n::languageName` 的返回值），不随当前语言翻译成 Chinese/English。保存值与环境变量使用规范标签 `zh-CN`、`en`；输入解析不区分大小写，也接受 `zh_CN`、`zh-Hans`、`en-US`、`en_GB` 等写法，但 `saveLanguage` 始终写入 `zh-CN\n` 或 `en\n`。
12. **测试与自检**：英文模式下窗口测试可先 `clearMissingForTest()`，渲染各页面后断言 `missingKeysForTest()` 为空；缺失键按首次出现顺序去重、只追加，直到下次清除。中文模式不记录缺失键。测试断言的是真实渲染文案，不得用本表替代实现。

## 2. 词条表

> 列说明：**中文** 为源键（中文界面原文或词根）；**English** 为英文文案规定用词；**备注 / 一致性规则** 记录大小写、不可用译法、歧义区分与所在功能。带 `（mm）`、`（°）` 的标签在英文中对应 `(mm)`、`(°)`。实际按钮文案若含快捷键，按第 5 条保留。

### 2.1 草图、图元与几何约束

| 中文 | English | 备注 / 一致性规则 |
|---|---|---|
| 草图 | Sketch | 功能名与顶部入口；不要译作 Draft |
| 独立草图 | Standalone sketch | README 的“独立草图”；不写 Independent sketch |
| 草图平面 | Sketch plane | |
| 平面 | Plane | |
| XY 平面 | XY plane | 同理 `XZ plane`、`YZ plane`；轴字母不译 |
| 图元 | Entity | 草图元素；不与“实体（Body）”或“基元（Primitive）”混用 |
| 图元与约束 | Entities and constraints | 页面/按钮名，sentence case |
| 图元与尺寸 | Entities and dimensions | 页面/按钮名 |
| 约束 | Constraint | |
| 几何约束 | Geometric constraint | |
| 尺寸 | Dimension | 约束/标注语境；几何大小用 Size |
| 自由度 | Degrees of freedom (DOF) | 标题“剩余自由度”用 Remaining degrees of freedom；空间紧张时可缩写 DOF |
| 剩余自由度 | Remaining degrees of freedom | 标题原文 |
| 欠约束 | Under-constrained | 保留连字符 |
| 过度约束 | Over-constrained | 保留连字符 |
| 冗余约束 | Redundant constraint | |
| 冲突 | Conflict | |
| 重合 | Coincident | |
| 水平 | Horizontal | 约束名/按钮 |
| 竖直 | Vertical | 与“垂直（Perpendicular）”区分 |
| 固定长度 | Fixed length | 约束名/按钮 |
| 平行 | Parallel | |
| 垂直 | Perpendicular | 几何约束（线/面正交）；不要写成 Vertical |
| 等长 | Equal length | |
| 同心 | Concentric | |
| 相切 | Tangent | |
| 半径 | Radius | “半径（mm）” → `Radius (mm)`；不是 Diameter |
| 角度 | Angle | “角度（°）” → `Angle (°)`；范围 0–180° |
| 直线 | Line | |
| 直线闭合 | Close with line | 按钮 |
| 圆弧 | Arc | |
| 三点圆弧 | Three-point arc | |
| 矩形 | Rectangle | |
| 圆 | Circle | |
| 圆心 | Center | |
| 圆周点 | Point on circle | 圆周上一点 |
| 轮廓 | Profile | UI 文案用 Profile；代码标识符 `contour` 保持不变。错误如“轮廓 1 自交” → `Profile 1 is self-intersecting` |
| 外轮廓 | Outer profile | |
| 内孔 | Inner hole | 外轮廓内部的闭合轮廓；`通孔` 用 Through hole；不写 Inner loop |
| 封闭区域 | Closed region | 区域列表名 |
| 区域 | Region | |
| 净面积 | Net area | |
| 闭合链 | Closed chain | |
| 开放链 | Open chain | |
| 开口 | Open | 作形容词：“开口链” open chain，“开口轮廓” open profile |
| 自交 | Self-intersecting | 保留连字符 |
| 退化 | Degenerate | |
| 重叠 | Overlap | 按句法变形为 overlaps / overlapping；不写 Superimposed |
| 接触 | Touching | “重叠或接触” → `overlapping or touching` |
| 共面 | Coplanar | 放样/扫掠截面兼容性描述 |
| 共线 | Collinear | |
| 异面 | Skew | 异面直线/截面 |
| 端点 | Endpoint | |
| 中点 | Midpoint | |
| 起点 | Start point | |
| 终点 | End point | |
| 弧上点 | Point on arc | |
| 对角点 | Opposite corners | 矩形两对角点 |
| 吸附 | Snap | 网格/端点/中点吸附 |
| 网格 | Grid | 仅指视口网格；“参考网格”用 Reference mesh |
| 尺寸编辑 | Dimension editing | 草图编辑模式 |
| 修改点坐标 | Set point coordinates | 按钮；输入 U/V 后应用，不写 Modify point |
| 应用尺寸 | Apply dimension | 按钮 |
| 删除图元 | Delete entity | 按钮 |
| 删除约束 | Delete constraint | 按钮 |
| 新增轮廓 | Add profile | 按钮 |
| 完成草图 | Finish sketch | 按钮 |
| 编辑草图 | Edit sketch | 按钮 |
| 返回草图 | Back to sketch | 按钮 |

### 2.2 建模、成型、工具与特征历史

| 中文 | English | 备注 / 一致性规则 |
|---|---|---|
| 建模 | Modeling | |
| 对象 | Object | 列表、外观与 3MF 的泛称；特指三维实体时用 Body |
| 实体 | Body | 文档/界面中的三维实体；精确实体用 Exact body。内核/开发者文档可用 Solid，但界面不写 Solid |
| 精确实体 | Exact body | 与参考网格相对 |
| 参考网格 | Reference mesh | STL/网格参考对象，不参与精确布尔；不写 Reference grid |
| 基元 | Primitive | 长方体/圆柱体/球体；不与图元（Entity）混用 |
| 长方体 | Box | |
| 圆柱体 | Cylinder | |
| 球体 | Sphere | |
| 布尔运算 | Boolean operation | |
| 布尔 | Boolean | 作定语，如 Boolean target |
| 并集 | Union | 布尔模式；不写 Merge |
| 差集 | Difference | A 减 B；不写 Subtraction |
| 交集 | Intersect | 布尔模式名；不写 Intersection 作按钮标签 |
| 保留原件 | Keep original | 移动/镜像/阵列等工具选项 |
| 合并 | Fuse | 几何布尔/成型动作；不用于非几何语境 |
| 拉伸 | Extrude | |
| 拉伸为新实体 | Extrude as new body | 成型动作选项 |
| 拉伸并合并 | Extrude and fuse | 成型动作选项 |
| 切除 | Cut | |
| 定深切除 | Depth cut | 成型动作“切除当前实体（定深）” → `Cut body (depth)` |
| 贯穿切除 | Through cut | 成型动作；不写 Cut through |
| 贯穿 | Through | 如“贯穿切除当前实体” → `Through cut body` |
| 旋转成型 | Revolve | 绕轴成型特征；不写 Rotate |
| 旋转体 | Revolved body | |
| 绕 U 轴旋转成型 | Revolve around U | 同理 `Revolve around V` |
| 旋转（工具） | Rotate | 变换工具/视图旋转；与 Revolve 区分 |
| 移动 | Move | |
| 复制（对象/工具） | Copy | 与项目页 Duplicate 区分 |
| 镜像 | Mirror | |
| 阵列 | Pattern | |
| 线性阵列 | Linear pattern | |
| 圆周阵列 | Circular pattern | |
| 圆角 | Fillet | |
| 倒角 | Chamfer | |
| 抽壳 | Shell | 特征名与工具名；不写 Hollow |
| 壁厚 | Wall thickness | “壁厚（mm）” → `Wall thickness (mm)` |
| 开口面 | Open face | 抽壳要去掉的开口面；不写 Opening face |
| 偏移 | Offset | |
| 放样 | Loft | |
| 两截面放样 | Two-section loft | |
| 扫掠 | Sweep | |
| 单路径扫掠 | Single-path sweep | |
| 截面 | Section | 放样/扫描截面；不写 Cross-section 作标签 |
| 路径 | Path | |
| 不连续 | Discontinuous | “路径不连续” → `The path is discontinuous` |
| 无效截面 | Invalid section | |
| 无效路径 | Invalid path | |
| 内核失败 | Kernel failure | OCCT 几何内核错误 |
| 特征 | Feature | |
| 参数特征 | Parametric feature | |
| 特征历史 | Feature history | 页面与窗口标题；不要简写成 History |
| 参数 | Parameter | |
| 应用参数并重建 | Apply parameters and rebuild | 按钮 |
| 重建 | Rebuild | |
| 重试重建 | Retry rebuild | 按钮 |
| 重放 | Replay | 从基础快照按序重放特征 |
| 基础快照 | Base snapshot | 特征历史 |
| 基础体 | Base body | |
| 稳定引用 | Stable reference | |
| 引用 | Reference | |
| 边引用 | Edge reference | |
| 重选 | Reselect | 不写 Re-select |
| 重选引用 | Reselect references | |
| 重选引用并重建 | Reselect references and rebuild | 按钮 |
| 引用失效 | Reference lost | 不使用 Reference invalid |
| 歧义 | Ambiguous | 匹配到多条候选边时的原因 |
| 待重建 | Needs rebuild | 列表徽标 `[待重建]` → `[Needs rebuild]` |
| 待重选 | Needs reselect | `[失败/待重选]` → `[Failed / Needs reselect]` |
| 失败 | Failed | 徽标与状态 |
| 已分离 | Detached | 特征历史状态；不写 Separated |
| 分离 | Detached | “历史已分离” → `History detached`；不写 Split |
| 目标体 | Target body | 布尔/圆角等操作的目标 |
| 工具体 | Tool body | 布尔运算的工具体 |
| 复制体 | Copied body | 代码中的 copy body；不写 Duplicate body |
| 应用为新体 | Apply as new body | 放样/扫掠按钮 |

### 2.3 选择、显示、视口与测量

| 中文 | English | 备注 / 一致性规则 |
|---|---|---|
| 视口 | Viewport | |
| 工作区 | Workspace | |
| 选面 | Select face | 选择模式；“选面  1” → `Select face  1` |
| 选边 | Select edge | 选择模式；“选边  2” → `Select edge  2` |
| 选择 | Selection | |
| 清除选择 | Clear selection | 按钮 |
| 添加选择 | Add to selection | 按钮 |
| 当前对象 | Current object | |
| 活动实体 | Active body | README 的“活动实体”；不写 Current body |
| 对象列表 | Object list | |
| 重命名 | Rename | 对象、草图与工程通用 |
| 显示 | Show | |
| 隐藏 | Hide | |
| 显隐 | Show/Hide | 切换可见性的按钮/列名 |
| 可见 | Visible | |
| 可见性 | Visibility | |
| 隔离 | Isolate | |
| 还原显示 | Restore visibility | 再次点击隔离按钮时恢复隔离前的显隐；不写 Show all |
| 重新显示 | Show again | 隐藏后从列表重新显示 |
| 删除 | Delete | |
| 适配 | Fit | 视口适配；“适配  F” → `Fit  F` |
| 俯视 | Top | “俯视  T” → `Top  T` |
| 等轴 | Iso | 按钮短标签；“等轴  H” → `Iso  H`；完整术语用 Isometric |
| 等轴测 | Isometric | |
| 相机 | Camera | |
| 指针 | Pointer | |
| 拖动 | Drag | |
| 测量 | Measure | 顶部按钮；“测量  D” → `Measure  D` |
| 两点距离 | Distance between two points | 不写 Two-point distance 作结果标签 |
| 平行面距离 | Distance between parallel faces | |
| 圆直径 | Circle diameter | 闭合圆边显示的直径（2r）；不要写 Radius |
| 边长 | Edge length | |
| 面积 | Area | |
| 体积 | Volume | |
| 包围盒 | Bounding box | |
| 法向 | Normal | 向量/方向 |
| 反向 | Reverse | “反向（+法向）” → `Reverse (+normal)` |
| 轴 | Axis | |
| 轴上一点 | Point on axis | |
| 轴向 | Axis | 工具参数标签 |
| 预览 | Preview | |
| 预览成型 | Preview feature | 草图成型按钮；不写 Preview molding |

### 2.4 文档、工程库、自动保存与恢复

| 中文 | English | 备注 / 一致性规则 |
|---|---|---|
| 文档 | Document | |
| 工程 | Project | 不写 Engineering / Workspace |
| 工程文件 | Project file | |
| 项目库 | Project library | 完整说明用 Project library |
| 项目列表 | Project list | 页面/菜单名 |
| 新建工程 | New project | 菜单项 |
| 打开工程 | Open project | 菜单项 |
| 工程副本 | Project copy | 项目库复制得到的独立工程 |
| 复制（工程） | Duplicate | 项目页复制工程；与对象/工具 Copy 区分 |
| 移入回收站 | Move to recycle bin | 按钮 |
| 回收站 | Recycle bin | sentence case；不写 Trash |
| 恢复 | Restore | 回收站恢复工程的按钮动作；不写 Recover |
| 恢复候选 | Recovery candidate | |
| 恢复区 | Recovery storage | 自动保存快照目录；不与回收站混用 |
| 恢复快照 | Recovery snapshot | |
| 恢复另存 | Restore as copy | 按钮；载入为未命名脏副本，另存为新文件，不覆盖原工程 |
| 打开上次版本 | Open last version | 按钮 |
| 放弃恢复 | Discard recovery | 按钮 |
| 自动保存 | Autosave | 名词与动词；状态进行时用 Autosaving… |
| 自动保存中 | Autosaving… | “正在自动保存…” → `Autosaving…` |
| 已自动保存 | Autosaved | |
| 自动保存失败 | Autosave failed | 完整状态句见第 10 条 |
| 快照 | Snapshot | |
| 备份 | Backup | `.bak` 上一有效版本 |
| 修订 | Revision | |
| 修订号 | Revision number | |
| 文档身份 | Document ID | 对应 `documentId`；不写 Document identity |
| 撤销 | Undo | |
| 重做 | Redo | |
| 历史 | History | 撤销/重做历史；特征历史固定用 Feature history |
| 历史预算 | History budget | 最近 50 个快照与 128 MiB 估算上限 |
| 迁移 | Migration | |
| 只读迁移 | Read-only migration | 旧 schema 载入后另存为当前版本 |
| 旧版 | Legacy | 旧 schema 版本；不写 Old version |
| 损坏 | Corrupted | |
| 只读 | Read-only | |
| 未来版本 | Future version | |
| 脏 | Dirty | 测试/开发语境；面向用户写 Unsaved changes |
| 有未保存的更改 | Unsaved changes | 标题/底栏提示 |
| 已保存 | Saved | |
| 保存中 | Saving… | |
| 保存失败 | Save failed | |
| 正在计算预览… | Calculating preview… | 后台预览状态 |
| 未命名 | Untitled | 未命名工程/恢复副本 |
| 未保存 | Unsaved | 作定语，如 `Unsaved changes` |

### 2.5 文件交换、外观与 3MF

| 中文 | English | 备注 / 一致性规则 |
|---|---|---|
| 3MF | 3MF | 大写；仅文件扩展名写 `.3mf` |
| STEP | STEP | 大写；扩展名 `.step` / `.stp` 原样 |
| STL | STL | 大写；扩展名 `.stl` 原样 |
| 包 | Package | 3MF 包 |
| 三角网格 | Triangle mesh | |
| 网格化 | Tessellate | 动词；视口网格用 Grid |
| 三角剖分 | Tessellation | 名词 |
| 线性偏差 | Linear deflection | 标准 0.1 mm、精细 STL 导出 0.005 mm；meshTriangles 精细档 0.03 mm |
| 标准 | Standard | 网格模式 |
| 精细 | Fine | 网格模式；不写 Detailed |
| 切片器 | Slicer | 第三方切片器未实测，文案不得声称已验证 |
| 外观 | Appearance | |
| 对象外观 | Appearance | 页面名与入口；不写 Object appearance |
| 颜色 | Color | |
| 材质 | Material | |
| 材质名 | Material name | |
| 颜色预设 | Color preset | |
| 材质预设 | Material preset | |
| 自定义 | Custom | |
| 十六进制颜色 | Hex color | 格式 `#RRGGBB`；不写 16-base |
| 应用外观 | Apply appearance | 按钮 |
| 缩略图 | Thumbnail | 工程缩略图 |
| 单位 | Unit | 3MF 固定毫米；界面单位不随语言切换 |
| 毫米 | Millimeter (mm) | 文案与字段中写 `mm` |

### 2.6 通用界面按钮、菜单与状态

| 中文 | English | 备注 / 一致性规则 |
|---|---|---|
| 文件 | File | 顶部菜单；“文件 ▾” → `File ▾` |
| 工具 | Tools | 顶部菜单；“工具  M” → `Tools  M` |
| 新建 | New | |
| 打开 | Open | |
| 保存 | Save | “保存  S” → `Save  S` |
| 另存为 | Save As… | 带省略号；不写 Save as |
| 导入 | Import | |
| 导出 | Export | |
| 浏览… | Browse… | 文件/目录选择按钮，带省略号 |
| 应用 | Apply | |
| 确认 | Confirm | 业务确认按钮；标准对话框可用 OK |
| 确定 | OK | 仅标准对话框确认键 |
| 取消 | Cancel | |
| 返回 | Back | |
| 返回工作区 | Back to workspace | 按钮/状态栏 |
| 关闭 | Close | |
| 重试 | Retry | |
| 错误 | Error | 状态/对话框标题 |
| 警告 | Warning | |
| 状态 | Status | |
| 结果 | Result | |
| 输入 | Input | |
| 全部 | All | |
| 无 | None | 例如“无缩略图” → `No thumbnail` |
| 未找到 | Not found | 例如未找到恢复候选；不写 Missing |

### 2.7 国际化、插件与发布

| 中文 | English | 备注 / 一致性规则 |
|---|---|---|
| 语言 | Language | |
| 界面语言 | UI language | 不写 Interface language |
| 语言设置 | Language settings | 保存于 `ui-language.txt`；只控制界面 |
| 中文 | Chinese | 说明性文字；语言选择器显示本名 `中文` |
| 简体中文 | Simplified Chinese | 说明性文字；选择器不写 Simplified Chinese |
| 英文 | English | 说明性文字；语言选择器显示本名 `English` |
| 术语表 | Glossary | 即本文件 |
| 国际化 | Internationalization (i18n) | |
| 本地化 | Localization (l10n) | |
| 环境变量 | Environment variable | `RAD3D_LANG`、`RAD3D_LANGUAGE_FILE` 不译 |
| 设置 | Settings | |
| 重启 | Restart | 保存的语言在下次启动时读取 |
| 插件 | Plugin | 不写 Add-in |
| 插件 API | Plugin API | |
| 示例插件 | Example plugin | |
| 版本 | Version | |
| 发布 | Release | |
| 变更记录 | Changelog | |
| 兼容性 | Compatibility | |

## 3. 字符串分组与接入约定

以下约定供后续 UI/字符串接线使用；除已交付的 [i18n.hpp](../core/include/rad3d/i18n.hpp)、[i18n.cpp](../core/src/i18n/i18n.cpp) 与 [i18n 测试](../tests/core/i18n.cpp) 外，其余文件与窗口改动以后续接线为准，本表不声称它们已存在或已验收。

### 3.1 建议的字符串分组文件

按页面拆分到 `core/src/i18n/strings_*.cpp`（如 `strings_common.cpp`、`strings_sketch.cpp`、`strings_model.cpp`、`strings_features.cpp`、`strings_projects.cpp`、`strings_files.cpp`），每个文件只放 `Entry` 表与一个静态注册器，不改其它文件：

```cpp
// core/src/i18n/strings_sketch.cpp
#include <rad3d/i18n.hpp>

namespace {
const rad3d::i18n::Entry kEntries[] = {
    {L"图元与约束", L"Entities and constraints"},
    {L"新增轮廓", L"Add profile"},
    {L"轮廓 %d 自交", L"Profile %d is self-intersecting"},
};
[[maybe_unused]] const bool kRegistered = rad3d::i18n::registerStaticEntries(kEntries);
} // namespace
```

- 注册在 `main`/`wWinMain` 之前由静态初始化完成，注册表使用函数内静态对象，不依赖跨翻译单元的初始化顺序；核心测试中的静态注册器（`registerStaticEntries` 辅助形式与静态结构体直接调用 `registerEntries`）在 `main` 之前生效，本轮另用独立临时翻译单元验证了跨 TU 注册。
- 同一中文键重复注册时**后者覆盖前者**；把每个键只放在一个分组文件里，避免依赖覆盖顺序。`zh`/`en` 任一为空或 `nullptr` 的批次会被整批拒绝（`std::invalid_argument`），不会注册一半。
- 源键必须与界面实际显示的中文逐字符一致（含全角标点、空格、`…`、`▾` 与占位符）；中文文案调整时同步修改中文调用点、`Entry` 源键与英文。
- 只对界面文案调用 `i18n::T(L"...")`；不要把工程名、路径、材质名、实体名、文档 ID 等用户数据传给 `T`。带动态数据的句子用格式串整句注册后再格式化，例如 `T(L"已保存 %d 个对象，体积 %.2f mm³")`。

### 3.2 运行时行为摘要

- 语言状态：默认 `Chinese`；`setLanguage(Language::English)` 后下一次 `T(...)` 立即按英文查表，`setLanguage(Language::Chinese)` 立即恢复中文源。`T` 在中文模式返回源指针、不查表、不记缺失；英文模式未命中时回退中文源并记入缺失日志，`clearMissingForTest()` / `missingKeysForTest()` 供窗口自检与测试使用。
- 启动解析（`initialize(bool readSaved=true)` / `resolveStartupLanguage`）：`RAD3D_LANG`（trim 后非空且有效）> 保存的设置 > `Chinese`。`RAD3D_LANG` 为空、仅空白或未设置时视为未配置且不告警；无效值被忽略并给出 warning，然后继续尝试保存的设置。保存文件存在但不可读、为空、超长或标签无效时给出 warning 并忽略；文件不存在视为正常。warning 为 UTF-8，按解析结果的语言措辞：解析为英文时用英文，否则用中文；`initialize()` 之后可通过 `lastWarning()` 读取。`resolveStartupLanguage()` 本身不改变当前语言，对坏环境值或坏文件内容不抛异常。
- 设置路径：`RAD3D_LANGUAGE_FILE` 非空时作为完整文件路径；否则 `%LOCALAPPDATA%\Rad3D\ui-language.txt`；`LOCALAPPDATA` 未设置或为空时回退 `<系统临时目录>\Rad3D\ui-language.txt`。`saveLanguage` 自动建父目录、同目录暂存后原子替换、失败清理并返回 `false`，不破坏原有有效设置；成功时文件内容为 `zh-CN\n` 或 `en\n`。`loadSavedLanguage` 只读不写，失败返回 `false` 且不修改输出参数。
- 语言选择的持久化由 UI 负责：用户切换语言时调用 `setLanguage()` 立即重绘当前界面，并调用 `saveLanguage()` 保存；下次启动 `initialize()` 读取保存值。保存的设置只在启动时读取（`initialize()`/`resolveStartupLanguage()`），运行中修改设置文件不会自动切换当前语言。

### 3.3 已知限制（供接线与验收时如实说明）

- 注册表查询在全局互斥锁内完成，适合界面文案这种低频、小体量查询；不是为逐帧大批量翻译设计的。注册表与缺失日志进程内常驻，不随语言切换清空；缺失日志只在显式清除时清空。
- 语言只影响界面文案与语言设置文件，不改变工程格式、几何、单位、文件路径、对象/材质名或任何用户数据；英文界面下打开/保存的工程与中文界面相同。
- 字体与排版不在核心 i18n 范围内：英文文案长度通常大于中文，窗口控件是否能容纳需在 UI 接线时以实际布局验证；不能仅凭核心测试通过就声称英文窗口验收通过。
- 本轮核心测试覆盖 API、注册/覆盖/校验、缺失追踪、保存/加载、损坏输入、确定性写失败路径（目标为已有目录、只读目标文件、父路径为普通文件、无效枚举值）、启动优先级与并发查询；未覆盖窗口渲染、语言选择控件、英文布局、真实磁盘满、ACL 拒绝或断电/崩溃恢复等系统级故障。这些属于后续 UI/QA 接线范围。
