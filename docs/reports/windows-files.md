# Windows 工程管理与文件交换验证

## .rad3d 第 1 版

采用 ZIP32 STORE（不压缩），有逐项 CRC32 校验。读取器仅接受本程序生成的规范布局，不保证兼容第三方解压再打包的文件。条目只在内存解析，不写出压缩包内的路径。单文件上限 256 MiB，工程最多 4096 个对象。当前文件操作在前台完成，大文件可能暂时阻塞界面。

- manifest.json 是 UTF-8 清单，记录 schemaVersion、units、nextId 和按编号升序排列的 objects。对象含 id、name、visible、mesh。
- bodies/<id>.brep 使用 OCCT 8.0.2 的 BRepTools 保存精确几何，不写显示网格。meshes/<id>.stl 保存毫米制二进制 STL 参考网格。
- 只保存已提交模型。不保存撤销记录、相机、当前选择和未提交的输入。跨 OCCT 版本、移动端互读均未验证。
- 同目录创建独立临时文件，写入、刷新并关闭后通过 MoveFileExW 替换。失败时清理临时文件。没有持久历史备份。加载时先读入候选文档，校验通过后更新视口。

## 验证结果

Windows x64 Release，MSVC、OCCT 8.0.2、CMake 和 CTest。启用 RAD3D_VIEWER_TEST 后六项通过。测试在 build/windows-x64 下生成样件，每次运行可能覆盖同名文件。

| 测试 | 已核查结果 |
|---|---|
| geometry.files | 空工程、中文路径及名称、隐藏状态、混合工程、精确体积、另存隔离、锁定文件替换失败、截断、CRC 损坏和未来版本 |
| geometry.files | 多实体 STEP 及整批撤销、二进制与 ASCII STL、英寸换算、混合 STL 三角形数量、禁止网格参与布尔或 STEP 导出 |
| viewer.windows | 工作区保存与另存、Ctrl+S 处理函数更新副本、重开工程、导入 STEP、显示 STL 和重开混合工程 |
| 其他四项 | 安装板、STEP 回读、非法参数、基础建模回归 |

额外使用 Python 标准库 zipfile、json 和 struct 独立校验 ZIP 条目、中文名称及 STL 英寸换算。窗口测试使用真实 OpenGL 视口及预设路径，未逐项手动操作系统文件选择器，也未用第三方 CAD 或切片软件验收。

[工作区样件](../../build/windows-x64/工作区.rad3d) · [STEP](../../build/windows-x64/底座.step) · [STL](../../build/windows-x64/底座.stl) · [测试日志](../../build/windows-x64/Testing/Temporary/LastTest.log)
