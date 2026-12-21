# S9 阶段 A · 工程缩略图、受限插件原型与国际化基础（Windows 0.1.0）

日期：2026-12-21 · 版本：Rad3D 0.1.0 · 平台：Windows x64 Release

[开发计划](../04-development-plan.md) · [S8 报告](s8-windows.md) · [R20/R21 需求](../01-product.md)

> 这是 S9 的阶段报告。**R20 工程缩略图已完成；R21 仅完成受限插件 API 原型与国际化核心/术语表，UI 中英文尚未接线，1.0.0 发布工程未完成。** 因此不声称 R21 或 1.0 已验收。

## 验证摘要

- `cmake --preset windows-x64`、`cmake --build --preset windows-release` 成功（core/verify/viewer/示例插件）。
- 全量 `ctest --preset windows-release`：**27/27 通过，52.46 秒**（[日志](../../build/windows-x64/ctest-0.1.0.txt)）。
- `viewer.windows`：**238 项 PASS / 0 FAIL**（0.0.9 的 218 项全部回归 + R20 缩略图 20 项）。
- 核心：`geometry.projects` **315 PASS**（原 229 + 缩略图 86）、`geometry.plugins` **696 项断言 PASS**、`geometry.i18n` **234 PASS**；其余 24 项全部通过。
- 经 [Rad3D.cmd](../../Rad3D.cmd) 启动 0.1.0：标题 `未命名 — Rad3D 0.1.0 · 草图与实体建模`，响应正常，正常关闭。
- 示例插件 DLL：`build/windows-x64/Release/rad3d_example_plugin.dll`（随默认 ALL 构建）。

## 1. 工程缩略图（R20，已完成）

### 存储与项目库

- Sidecar：`<工程>.rad3d.thumb.bmp`（`projects::thumbnailFor(path)`）；不嵌入 v7 归档，不影响严格条目数/迁移/损坏矩阵。`.rad3d` 列表不会把 sidecar 当工程。
- 图像：**240×160、24-bit BI_RGB BMP**（115254 字节；`BITMAPINFOHEADER` 40B、BGR、bottom-up、行 4 字节对齐）；`ToPixMap(image,240,160,Graphic3d_BT_RGB,true)` 保持纵横比且不改变相机（Aspect/Scale/Direction 保存前后相等）。
- API：`projects::writeThumbnail(path,bytes)` 严格校验 BMP（magic/大小/头/palette/宽高/planes/bpp/compression/行对齐/像素范围/上界）后 `files::writeAtomic`；`projects::hasThumbnail(path)` 仅在存在、regular、非空且通过同一 BMP 校验时为真；`Project.hasThumbnail`、`TrashEntry.hasThumbnail`。
- `Library` 生命周期：
  - `create` 不生成缩略图；孤儿 `.thumb.bmp` 与孤儿 `.bak` 一样占用名称，避免新工程继承旧图。
  - `copy`：源有效缩略图原子复制（字节一致）；源无/无效不复制；目标 sidecar 写失败时清理新工程并报错。
  - `rename`：主文件、`.bak`、sidecar 一起移动，含仅大小写改名；冲突/源 sidecar 为目录时拒绝并回滚。
  - `recycle`：主文件、`.bak`、sidecar 一起进 `trash/`，`TrashEntry.hasThumbnail` 正确；失败回滚。
  - `restore`：主文件、backup、sidecar 一起回到目标名；目标已有主文件/备份/孤儿缩略图/同名 active 工程时拒绝且保留 trash 全部文件；backup-only 恢复同样携带 sidecar。
  - 无效（regular 垃圾）sidecar 随 rename/recycle/restore 移动但始终报 `hasThumbnail=false`；备份回退沿用现有 sidecar，不随 `.bak` 回滚旧图。

### Viewer 捕获与项目页显示

- `Panel::store(dest)` 成功后捕获并写入缩略图（仅手动保存/另存为；自动保存到恢复区不生成）；捕获/编码/写入全部 best-effort，失败只记录调试输出、不使保存失败、保留旧图。
- 项目页新增 `ProjectThumb`（`STATIC` bitmap，面板相对 x180 y484 96×64）与 `ProjectThumbHint`（“无缩略图”占位）；`ProjectFeedback` 缩为 x14 y492 160×56；底与 Back 不重叠。选中工程且 `hasThumbnail` 时 `LoadImageW` 缩放加载并显示；无图/损坏/选回收站或恢复候选时显示占位。切换/离开/析构 detach 并 `DeleteObject` 旧 HBITMAP。
- 窗口 R20 断言 20 项：保存生成 BMP 头/尺寸/真实像素（非空白、多色）、相机不变、项目页列出并显示 96×64、复制/重命名/回收站/恢复携带、新建无图占位、恢复候选占位、损坏 sidecar 占位、保存失败保留旧图与重试刷新、离开释放位图、布局位置/不重叠。
- 限制：未做可见桌面人工点检、GDI 句柄长时/压力泄漏计数、捕获失败注入；备份回退沿用旧图；恢复候选不展示 trash 内缩略图；`list/trash` 逐项校验约 115KB sidecar，未做大库性能基准。

## 2. 受限插件 API 原型（R21，开发环境）

- 交付：[plugins.hpp](../../core/include/rad3d/plugins.hpp)、[plugins.cpp](../../core/plugins/plugins.cpp)、[示例插件](../../plugins/example/example_plugin.cpp)、[插件 README](../../plugins/example/README.md)、[plugins 测试](../../tests/plugins.cpp)；CMake 新增示例 DLL target 与 `geometry.plugins`。
- C ABI v1：插件导出 `rad3d_plugin_abi_version`、`rad3d_plugin_info`、`rad3d_plugin_run`；`Rad3DPluginInfo`（id/name/version/vendor/description/minHostVersion/capabilities/structSize/abiVersion）；`Rad3DPluginHost`（structSize/apiVersion/hostVersion/user + log/bodyCount/addBox/addCylinder/addSphere/lastError）。结构体 POD/标准布局，x64 MSVC 尺寸有静态断言与测试。
- 校验：LoadLibraryExW 绝对路径；缺失符号一次列全；ABI 不匹配不调用 info/run；structSize、元数据规则、能力=1、最低宿主版本数值比较；旧宿主 0.0.8 拒绝。坏文件/空文件/目录/非插件系统 DLL/改名 Unicode 路径等返回错误，RAII FreeLibrary。
- Host 受限面：不暴露 Document/OCCT/路径/文件；只有日志、`bodyCount`、暂存基元添加（盒/圆柱/球，带 UTF-8 名称、`#RRGGBB` 颜色、UTF-8 材质）。单次最多 16 基元；日志单行/总计有界并含截断标记；`lastError` 粘性，任意宿主调用失败即毒化整次运行。
- 事务与撤销：`PluginHost::run` 在 `Document staged=document` 上执行；失败/异常/宿主错误/超限/一致性检查失败不提交，真实文档 revision/steps/historyBytes/nextId/实体数/特征历史与另存 `.rad3d` 字节均不变；成功 `document=std::move(staged)`，保留原 undo/redo 历史并追加插件普通编辑步骤。**非单步原子 undo**：每基元添加与外观各一步；示例三件默认 6 步，全部撤销后回到原状态；活跃特征历史成功运行后按直接建模规则 `detached`，撤销所有插件步骤后恢复 attached/可重建。
- 示例：`com.rad3d.example.bracket`（name `Rad3D 示例支架插件`，version 1.0.0，vendor Rad3D，minHost 0.0.9，capabilities=1）创建三色支架：底板 60×40×6 `#3FA36B`/PLA、凸台 r12 h18 `#F0A030`/铝、球顶 r8 `#8E6CCF`/ABS，中文名称与 UTF-8 日志。当前 `kHostVersion="0.1.0"`，示例最低宿主 `0.0.9`。测试/演示钩子（FAIL/THROW/BAD_ABI/坏元数据/COUNT/INVALID/NOISY 等）仅示例提供，不属 API 契约。
- 测试：**696 项断言 PASS**（约 1s），覆盖正常运行/命名/颜色/材质/尺寸体积/日志/ID/多文档/已有文档追加/撤销重做/特征历史分离恢复、失败零改动（逐字节比对）、异常捕获、坏 ABI/元数据、25 种非法基元参数、超限、旧宿主、坏路径等。
- **安全模型/限制**：进程内原生 DLL、可信开发者代码；**无沙箱/签名/权限隔离/插件商店/UI 入口/默认插件目录/分发**；Host 表仅限制受支持接口，DLL 拥有进程权限，崩溃/SEH/死循环可拖垮宿主；仅 Windows x64 同 MSVC/动态 CRT；未做 ASan/模糊/句柄泄漏压力；没有真实第三方插件验证；失败事务不产生撤销步，成功运行的撤销步数/预算裁剪按 Document 既有规则。

## 3. 国际化基础与术语表（R21，UI 未接线）

- 交付：[i18n.hpp](../../core/include/rad3d/i18n.hpp)、[i18n.cpp](../../core/i18n/i18n.cpp)、[i18n 测试](../../tests/i18n.cpp)（**234 PASS**）、[术语表](../../docs/i18n-glossary.md)（**299 条**词条、7 张表、12 条一致性规则）。
- API：`Language {Chinese, English}`；`parseLanguage`（zh/zh-CN/zh_CN/zh-Hans…；en/en-US/en_GB/en-Latn-US…；未知/空/zh-TW 拒绝）；`languageTag`/`languageName`；`Entry` 注册表 + `registerEntries`/`registerStaticEntries`（跨 TU 静态初始化安全、批内校验强保证、重复 last-wins 且旧指针稳定）；`T(const wchar_t*)`/`T(const std::wstring&)`/`tr`（中文原样返回源指针，英文查表、缺失回退并记录、`missingKeysForTest/clear`）。
- 设置/启动：`RAD3D_LANG`（优先）> `RAD3D_LANGUAGE_FILE` / `%LOCALAPPDATA%\Rad3D\ui-language.txt` > Chinese；无效环境变量/损坏设置记录中英 warning 并回退；`resolveStartupLanguage` / `initialize`（不重写设置）；`saveLanguage` 自动建目录+唯一临时文件+Flush+`MoveFileExW` 原子替换，失败保留旧文件；`loadSavedLanguage` 缺失/损坏/超长/控制字符安全返回 false；并发读写测试。
- **未完成（下一轮）**：`core/i18n/strings_*.cpp` UI 分组文案、`apps/windows` 全部可见文案/菜单/控件/错误前缀改用 `T()`、语言选择入口、英文窗口布局/术语/缺失键检查；当前界面仍为中文。R21 术语表已有，但尚未做双语 UI 验收。

## 4. 下一轮（S9 阶段 B → 1.0.0）

1. 完成 UI 中英文接线与语言选择/持久化；英文窗口自检与中文全量回归。
2. 版本 1.0.0（同步插件 `kHostVersion`、README/计划/报告、启动器/标题、发布检查清单与变更记录）。
3. 全量回归、产物整理、真实平台声明：Windows x64 为已验证平台；Android/iPad 无构建/真机环境，继续记录为未验证，不声称双端 1.0。
