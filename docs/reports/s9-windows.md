# S9 最终报告 · 工程缩略图、受限插件、中英文界面与 1.0.0 发布（Windows x64）

日期：2026-12-21 · 版本：Rad3D **1.0.0** · 已验证平台：Windows x64 Release · 未验证平台：Android / iPad

[开发计划](../04-development-plan.md) · [1.0.0 发布说明](../releases/1.0.0.md) · [变更记录](../../CHANGELOG.md) · [阶段 A 报告](s9-prelim.md) · [S8 报告](s8-windows.md)

> **平台声明**：本报告只对 Windows x64 的 1.0.0 验证负责。Android 与 iPad 无构建工具链/真机环境，未构建、未测试、未发布；不声称双端 1.0 已验收。

## 1. 结果摘要

| 项目 | 结果 |
|---|---|
| Release 构建（MSVC 14.44 / CMake 3.31.6 / OCCT 8.0.2） | 成功；core、示例插件 DLL、verify、viewer |
| 全量 CTest（[日志](../../build/windows-x64/ctest-1.0.0.txt)） | **28 / 28 通过，55.07 秒** |
| `viewer.windows`（中文原生窗口，隐藏） | **238 项 PASS / 0 FAIL**，41.41 s |
| `viewer.i18n`（英文原生窗口，`--verify-i18n`） | **20 项 PASS / 0 FAIL**，2.16 s；8 个 UI 状态、113 条可见控件文本、0 中文残留、`missingKeys=0` |
| `geometry.i18n` | **234 项 PASS** |
| `geometry.projects` | **315 项 PASS**（含缩略图 86 项） |
| `geometry.plugins` | **696 项断言 PASS** |
| `geometry.features` / `features_io` / `features_projects` | 242 / 382 / 5 PASS（核心诊断清理后更新断言） |
| `geometry.threemf` / `advanced` / `appearance_io` | 127 断言 / 453 / 223 PASS |
| 其余 17 项（plate/step/invalid/modeling/files/tools/sketch/sketch_objects/constraints/constraints_r17/constraints_io/regions/s3/s4/s5/recovery/preview） | 全部通过 |
| 启动器 | 中文标题 `未命名 — Rad3D 1.0.0 · 草图与实体建模`；`RAD3D_LANG=en` 标题 `Untitled — Rad3D 1.0.0 · Sketch and solid modeling`；响应与正常关闭通过 |
| 便携包 | `dist/Rad3D-1.0.0-windows-x64.zip`；解压后独立启动验证（见第 5 节） |
| 独立 3MF | Python `zipfile`/`ElementTree` 验证样例：ZIP 无错、3 条目、毫米、3 对象、1876 三角形；未用第三方切片器 |

## 2. 工程缩略图（R20 收尾，0.1.0 起）

- Sidecar `<工程>.rad3d.thumb.bmp`（`projects::thumbnailFor`），不嵌入 v7 归档、不改 schema/3MF。
- 240×160、24-bit BI_RGB BMP（115254 字节；BGR、bottom-up、4 字节行对齐）；`V3d_View::ToPixMap(…,240,160,Graphic3d_BT_RGB,true)` 离屏渲染，保持比例且不改变相机；手动保存成功后 `Panel::captureThumbnail` 写入，自动保存不生成；捕获/编码/写入失败 best-effort，不使保存失败、保留旧图。
- `projects::writeThumbnail` 严格校验 BMP 头/尺寸/行对齐/像素范围/上界后用 `writeAtomic` 写；`hasThumbnail` 仅对存在且通过同一校验的 regular sidecar 为真；`Project/TrashEntry.hasThumbnail`。
- `Library`：`create` 不生成、孤儿 sidecar 占名；`copy` 携带有效图（字节一致）并处理写失败回滚；`rename` 一起移动（含大小写变体、冲突/目录拒绝）；`recycle`/`restore` 携带/回迁（含 backup-only 恢复）、失败回滚与冲突保护；无效 sidecar 随工程移动但报 false；备份回退沿用现有 sidecar，不随 `.bak` 回滚旧图。
- 项目页 `ProjectThumb`（96×64 静态位图）和 `ProjectThumbHint`（“无缩略图”）在 ProjectFeedback 右侧；仅工程列表选中项显示，回收站/恢复候选/损坏/空显示占位；切模式/离开/析构释放 HBITMAP。
- 窗口 20 项缩略图断言（0.1.0 起；计入 238）：BMP 头/尺寸/真实非空像素、相机前后不变、项目页显示与布局、复制/重命名/回收站/恢复、失败保留旧图/重试刷新、损坏占位、释放。
- 限制：可见桌面人工点检/GDI 句柄压力未做；捕获失败无 UI 反馈；回收站/恢复候选不展示图；大库逐项读 BMP 未做基准。

## 3. 受限插件 API 原型（R21，开发环境）

- 交付：[plugins.hpp](../../core/include/rad3d/plugins.hpp)、[plugins.cpp](../../core/plugins/plugins.cpp)、[示例 DLL](../../plugins/example/example_plugin.cpp)、[插件 README](../../plugins/example/README.md)、[plugins 测试](../../tests/plugins.cpp)；CMake 示例 target 随 ALL 构建，输出 `build/windows-x64/Release/rad3d_example_plugin.dll`。
- C ABI v1：`rad3d_plugin_abi_version` / `rad3d_plugin_info` / `rad3d_plugin_run`；`Rad3DPluginHost` 仅暴露 `log`、`bodyCount`、暂存 `addBox/addCylinder/addSphere`（UTF-8 名称、`#RRGGBB`、UTF-8 材质）、`lastError`；不暴露 Document/OCCT/文件；单次最多 16 基元、日志上限/截断标记。
- 加载与校验：`LoadLibraryExW` + RAII 卸载；符号/ABI/structSize/元数据/能力/最低宿主版本（数值比较）注入校验；无效 DLL/缺失导出/旧宿主/异常查询均明确失败。`kHostVersion="1.0.0"`（与工程版本同步）；示例 `minHostVersion="0.0.9"`（API 引入基线）。
- 事务：在 `Document staged=document` 上运行；失败/异常/宿主错误/超配额/一致性检查失败不提交，真实文档字节级不变；成功 move 提交并保留原历史。**非单步原子 undo**：每基元 add+外观各一步（示例 3 件 6 步）；活动特征历史成功运行后 detached，全部撤销后恢复 attached/可重建。
- 示例 `com.rad3d.example.bracket`：三色支架（底板 60×40×6 `#3FA36B`/PLA、凸台 r12 h18 `#F0A030`/铝、球顶 r8 `#8E6CCF`/ABS），中文名/UTF-8 日志；测试钩子覆盖 FAIL/THROW/BAD_ABI/坏元数据/COUNT/INVALID/NOISY。
- 测试 **696 项断言**：正常/重复运行/跨文档/已有文档追加/撤销重做/特征历史 detached 恢复/失败零改动/异常捕获/13 种坏元数据/25 种非法参数/超限/旧宿主/坏路径等。
- 安全与限制：进程内原生 DLL、可信开发者代码；**无沙箱/签名/权限隔离/商店/UI 入口/默认插件目录/安装分发**；DLL 有进程全部权限，崩溃/SEH/死循环可拖垮宿主；仅 Windows x64 同 MSVC/动态 CRT；未做 ASan/模糊/泄漏压力/真实第三方插件验证。

## 4. 中英文界面（R21，1.0.0 完成）

### 4.1 核心与文案目录

- [i18n.hpp](../../core/include/rad3d/i18n.hpp) / [i18n.cpp](../../core/i18n/i18n.cpp)：`Language {Chinese, English}`、`parseLanguage`/`languageTag`/`languageName`、`Entry` 注册表（跨 TU 静态注册、重复 last-wins、旧指针稳定、整批校验）、`T()/tr()`（中文原样返回、英文查表、缺失回退+记录）、`missingKeysForTest()/clearMissingForTest()`、启动解析 `RAD3D_LANG` > 设置文件（`RAD3D_LANGUAGE_FILE` 或 `%LOCALAPPDATA%\Rad3D\ui-language.txt`）> 中文、warning 中英、`saveLanguage` 原子写（唯一临时文件 + Flush + `MoveFileExW`）；`initialize()` 解析/应用并强制注册 UI 目录。
- **静态库链接修复**：各 `strings_*.cpp` 除静态注册器外导出 `register*Catalog()`，`i18n::initialize()` 显式引用，防止仅含静态初始化的目标文件被链接器丢弃（初次英文窗口测试全中文即此原因，修复后通过）。
- 分组目录（文件级注册，源键=中文 UI 原文；共 **600 条 Entry / 588 个唯一键**，跨组 12 个重复键英文完全一致）：

| 文件 | 条目 | 覆盖 |
|---|---|---|
| `core/i18n/strings_core.cpp` | 167 | 主窗口标题/顶部按钮/footer、面板控件与列表状态、文件对话框/菜单/消息、测量页、视口状态 |
| `core/i18n/strings_sketch.cpp` | 232 | 草图页（元素/轮廓/约束/区域/成型/预览/异步行）、工具页（9 种工具/参数/选择/确认）、约束名/提示 |
| `core/i18n/strings_features.cpp` | 154 | 特征页（列表/详情/参数/重建/重选/失败）、对象外观页（含 9 色/8 材质预设名）、放样/扫掠页 |
| `core/i18n/strings_projects.cpp` | 47 | 项目页（列表/按钮/回收站/恢复候选/缩略图占位/时间/反馈/错误） |

- 术语：遵循 [术语表](../i18n-glossary.md)（299 条 + 规则）；例如 合并=Fuse、并集=Union、差集=Difference、交集=Intersect、预览成型=Preview feature、应用参数并重建=Apply parameters and rebuild、重选引用并重建=Reselect references and rebuild、回收站=Recycle bin/Restore、恢复另存=Restore as copy、复制工程=Duplicate、复制工具=Copy、移动/旋转/镜像/线性阵列/圆周阵列/圆角/倒角/抽壳=Move/Rotate/Mirror/Linear pattern/Circular pattern/Fillet/Chamfer/Shell、环绕 U/V=Revolve around U/V、放样/扫掠=Loft/Sweep。
- **冲突处理**：项目页按钮中文源改为“复制工程”（Duplicate），与工具“复制”（Copy）分键；删除 `复制` 跨组冲突；其余重叠（重命名/Rename、未命名工程/Untitled project、半径/Radius、预览成型/Preview feature、贯穿切除/Through cut 等）英文一致，脚本审计 0 冲突、0 缺键/多余键（直接字面量 100% 覆盖）。

### 4.2 UI 接入与语言行为

- 全部 `apps/windows` 运行时用户可见文案（控件、组合框项、菜单、对话框、自绘 header/footer、消息框、列表行标记、反馈/错误前缀、动态数值模板）经 `ui::tr` / `ui::fmt`（[ui_text.hpp](../../apps/windows/ui_text.hpp)，`std::vformat` 支持运行时翻译格式串）；用户/工程数据名不翻译；测试函数中的数据/断言保留中文。
- 启动：`i18n::initialize()` 在所有窗口/控件创建前调用；`--smoke` 强制中文（不受保存设置/env 影响），`--verify-i18n` 强制英文并调用 `Panel::verifyI18n`；普通启动读取 env/saved；非法 env/损坏设置的 warning 在普通启动用 MessageBox 提示，测试模式不弹窗。
- 语言选择：文件菜单底部“界面语言（中文 / English，重启生效）…”：保存设置（`saveLanguage`）并提示重启；当前会话不重建控件；成功/失败消息本地化；`RAD3D_LANG` 优先于保存值。切换需重启为已知行为。
- 布局适配：顶部工具按钮加宽（`buttonWidth 96`、英文 13px/中文 14px；`Select face  1`/`Select edge  2` 等完整术语可容纳），最小窗口宽度提高到 1152；面板/测量/外观/特征/放样/项目页按英文文案长度调整控件宽度/高度/行重排（中文布局兼容，全部中文 smoke 保持通过）；英文 footer 保持单行且让出右侧状态位。
- 核心诊断清理：`document.cpp` 中 7 处中文括注（引用失效/历史已分离/特征类型不可变）改为纯英文诊断；`features.cpp` 对 `Feature.error`/`detachReason`/异常用 UTF-8→UTF-16 解码（旧 v7 非 ASCII 诊断不再乱码）；中文反馈前缀由 UI 本地化，底层技术错误保留英文；`features`/`features_io` 断言同步更新（UTF-8 错误往返测试改用法语重音示例）。
- 英文模式对 core 自动生成且不可重命名的 ToolApply 特征名仅做显示层本地化（`Fillet #2`），不改存储数据；SketchForm/旧工程中文数据名保留。

### 4.3 英文窗口验收与限制

- `viewer.i18n`：`--verify-i18n` 显示窗口但不激活，然后进入 8 个 UI 状态（普通工作区、草图页、工具页、测量页、项目页、特征页、外观页+非法颜色错误反馈、放样/扫掠页），每次强制重绘并枚举**所有可见子控件**（静态、按钮、组合框；跳过承载用户数据的 Edit/ListBox），拒绝任何 Han 表意/全角标点残留；同时断言每个状态扫描到 >0 个控件（防止空转）、`missingKeysForTest().empty()`。结果：**113 条控件文本、0 残留、missing=0**，20 项 PASS。
- 中文 `viewer.windows` 238 项全部回归通过（翻译后中文模式源键原样返回）；`geometry.i18n` 234 项（含环境/保存/原子写/并发/缺失键）通过；三语言启动标题/关闭实测见摘要。
- **未做/限制**：英文模式仅检查控件文本与未翻译键，未逐屏截图检查极长文案/窗口最小尺寸下的实际裁切（代理按 GDI 字体宽度实测排布；超长实体名/极长错误仍可能截断）；未自动弹出文件菜单/对话框逐项检查（其文案经静态键覆盖审计 + 目录注册）；元素编辑/约束编辑/所有工具类的子状态、带历史的特征页、测量结果/错误、项目长列表等动态子状态未逐一在英文窗口走查；语言运行时切换不即时重排（重启生效）；不含繁体/其他语言；用户数据与旧工程已存中文诊断不翻译；底层 OCCT 异常为英文技术文本；未做真实桌面人工走查/多语言字体可用性评估。

## 5. 1.0.0 发布工程

- 版本同步：`CMakeLists.txt` 1.0.0、`Rad3D.cmd`、窗口标题/翻译键、插件 `kHostVersion="1.0.0"`（示例 `minHostVersion="0.0.9"`）、插件 README/tests、README/计划/报告/CHANGELOG。
- [CHANGELOG.md](../../CHANGELOG.md) 与 [docs/releases/1.0.0.md](../releases/1.0.0.md)：功能范围、平台状态、验证矩阵、已知限制、复现/打包、发布检查清单（未完成项明确：移动端、第三方切片器、许可证/签名/安装器评审）。
- `scripts/release-windows.ps1`：配置/构建/CTest（可 `-SkipBuild/-SkipTests`）、暂存 `dist/Rad3D-1.0.0-windows-x64/`（`Rad3D.exe`、全部 OCCT 运行库 DLL、`rad3d_example_plugin.dll`、便携 `Rad3D.cmd`、README/CHANGELOG/发布说明/术语表/报告、示例插件源码与 README、`samples/` 3MF/BMP/样例工程、`SHA256SUMS.txt`），生成 `dist/Rad3D-1.0.0-windows-x64.zip` 与 SHA256。
- 便携包复验：`scripts/release-windows.ps1 -SkipBuild -SkipTests` 生成 zip **约 30.7 MiB**（暂存目录约 77 MiB；166 个文件、150 个 DLL，含 149 个 OCCT 运行库 + 示例插件）。`Expand-Archive` 到 `%TEMP%\rad3d-pkg-verify\Rad3D-1.0.0-windows-x64` 后从解压目录独立运行包内 `Rad3D.cmd`（不依赖仓库/`.deps`）：中文标题 `未命名 — Rad3D 1.0.0 · 草图与实体建模`、`RAD3D_LANG=en` 标题 `Untitled — Rad3D 1.0.0 · Sketch and solid modeling`，均 `responding=True` 且正常关闭；`samples/example-bracket.3mf`、`samples/thumbnail-sample.bmp`、`samples/sample-mounting-plate.rad3d`、`docs/releases-1.0.0.md`、`SHA256SUMS.txt` 均存在。zip 的 SHA256 由脚本输出并写入 `dist/Rad3D-1.0.0-windows-x64.zip.sha256`（文档亦在包内，故不在被包内文档中固化 zip 哈希）；暂存目录顶层文件哈希记录于包内 `SHA256SUMS.txt`。

## 6. 故障/边界与回归矩阵（最终）

| 场景 | 结果 |
|---|---|
| 中文全量 UI（既有 238 项：建模/草图/约束/区域/特征/放样扫掠/外观/3MF/项目/恢复/预览/缩略图） | 全部通过 |
| 英文 UI 8 状态控件文本 + 缺失键 | 20 项 PASS，113 控件/0 CJK/0 缺键 |
| 核心 i18n（解析/注册/重复/缺失/环境/设置/原子写/并发） | 234 PASS |
| 缩略图 sidecar/项目库/复制重命名回收恢复/备份/损坏/孤儿/失败保留/相机不变 | 核心 315、窗口 20 项通过 |
| 插件加载/ABI/元数据/非法参数/超限/失败零改动/撤销/特征历史 | 696 项通过 |
| 核心诊断纯英文 + UI UTF-8 解码 + 旧 v7 非 ASCII 错误往返 | features 242、features_io 382 通过 |
| v1–v7 迁移/严格拒绝/坏包/损坏/未来版本 | 既有 10 项 IO/项目/恢复/约束测试全部通过 |
| 1.0.0 中文/英文启动器 | 标题/响应/正常关闭通过 |
| 便携包解压独立启动 | 约 30.7 MiB zip / 166 文件；解压到临时目录后中文与英文启动、响应、关闭均通过；zip 哈希见脚本/`.sha256` 文件 |

## 7. 发布后仍未完成/未验证（如实）

1. **移动端（Android/iPad）**：无工具链/真机，未构建未验收；双端 1.0 未达成。
2. **第三方切片器**：未安装 Cura/PrusaSlicer/Bambu/3D Builder，3MF 仅内部 `inspect3mf` + 独立 Python ZIP/XML 验证。
3. **真实桌面人工走查**：中文/英文窗口由隐藏自动化 + 标题检查驱动；未做可见桌面逐屏截图/点击验收，英文布局裁切未逐控件验证。
4. **许可证/签名/安装器/自动更新/崩溃报告**：未附许可证，需独立评审；便携包为 zip + cmd，无 MSI/签名。
5. **既有功能边界**：特征删除/重排/抑制、Shell 面稳定引用、布尔/基元特征化、放样/扫掠作为参数特征与异步预览、闭合扫掠重度自重叠检测、GDI/大历史/大库性能基准等未扩展。
6. **插件**：开发环境原型，安全/隔离/分发/UI 入口/崩溃隔离未实现。
