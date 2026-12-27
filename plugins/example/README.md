# Rad3D 受限插件 API 原型与示例（R21，开发环境）

状态：**原型 / 开发环境专用**（Windows x64，MSVC C++20，1.0.0 构建）。
对应产品项：R21 P1“提供受限插件 API 原型与示例，首版只验证开发环境扩展”。
本轮只交付核心 API、示例插件 DLL、自动化验证与本说明；**不包含**插件 UI、插件安装/分发、签名、沙箱或插件商店，
也未修改 `apps/windows`（viewer 接线不在本任务范围）。

| 文件 | 作用 |
|---|---|
| [core/include/rad3d/plugins.hpp](../../core/include/rad3d/plugins.hpp) | 公共头：C ABI（`Rad3DPluginInfo`、`Rad3DPluginHost`、3 个导出函数）与宿主 C++ API（`PluginHost`、`PluginInfo`、`PluginRunOutcome`）。只依赖标准库，前置声明 `rad3d::Document`，不包含 Document/OCCT 头。 |
| [core/src/plugins/plugins.cpp](../../core/src/plugins/plugins.cpp) | 宿主桥接：`LoadLibraryExW` 加载、导出/ABI/元数据校验、受限 Host 表实现、暂存文档、事务提交/回滚。**唯一**把 C ABI 接到 `Document`/`Solid` 的文件。 |
| [plugins/example/example_plugin.cpp](example_plugin.cpp) | 示例插件 DLL（`rad3d_example_plugin.dll`），只包含 `plugins.hpp`，不链接 `rad3d_core`。 |
| [tests/core/plugins.cpp](../../tests/core/plugins.cpp) | `geometry.plugins` 测试场景（`rad3d_verify.exe plugins`）。 |
| `CMakeLists.txt`、`tests/core/verify.cpp` | 接入 `rad3d_core`、示例 DLL、`rad3d_verify` 源与 `plugins` scenario。 |

---

## 1. 安全边界（必须先读）

**这是面向可信开发者代码的进程内原生 DLL 扩展点，不是安全沙箱。**

- 插件被 `LoadLibraryExW(..., LOAD_WITH_ALTERED_SEARCH_PATH)` 加载进宿主进程，拥有宿主的全部进程权限：
  可以直接调用 Win32/CRT、读写文件、访问进程内存、结束或接管进程。
- 受限的 `Rad3DPluginHost` 表只是**受支持的接口面**：插件拿不到 `Document`、OCCT 类型、文件句柄或路径；
  但原生 DLL 本身并不受此限制。示例读取环境变量即是一例。
- **没有**沙箱、代码签名/发布者校验、权限隔离、插件商店、依赖白名单或进程外隔离。
- DLL 的 `DllMain`/静态初始化在元数据与 ABI 校验**之前**执行；加载 DLL 本身就是执行可信/不可信代码。
- 插件访问冲突、`abort()`、`std::terminate`、死循环、堆破坏等**会拖垮宿主，宿主不捕获 SEH/访问冲突**。
  只有从 `rad3d_plugin_run` 逃逸的 C++ 异常会被宿主 `catch`（且要求宿主与插件使用同一 MSVC 工具链/动态 CRT）。
- `PluginHost::scan` 会加载目录内每个 `*.dll`；只应扫描可信目录。
- 只加载自己构建或明确信任的插件。示例仅用于开发环境演示与测试。

设计文档中的架构不变量“插件不能直接修改 OCCT 对象”由本 API 保证：插件只能经 Host 表操作暂存文档；
“不可信插件隔离”**不在**本原型承诺内。

---

## 2. 构建与运行

```powershell
# 在仓库根目录；CMake 不在 PATH 时使用 VS 2022 自带 cmake.exe
cmake --preset windows-x64
cmake --build --preset windows-release --target rad3d_example_plugin rad3d_verify
# 或默认全量构建（示例 DLL 属于 ALL，不需要额外开关）
# cmake --build --preset windows-release

# 运行测试场景（需要 OCCT 运行时 DLL）
$env:PATH = "D:\Products\Rad3D\.deps\occt\Library\bin;$env:PATH"
Set-Location build\windows-x64
.\Release\rad3d_verify.exe plugins
# 或
ctest --preset windows-release -R "^geometry\.plugins$"
```

- 产物：`build/windows-x64/Release/rad3d_example_plugin.dll`（以及同目录的 `.lib`/`.exp`）。
- `rad3d_verify` 在编译期通过 `RAD3D_EXAMPLE_PLUGIN="<build>/Release/rad3d_example_plugin.dll"` 定位示例 DLL；
  CMake 的 `RAD3D_EXAMPLE_PLUGIN` 宏由 `tests/core/plugins.cpp` 使用。
- 示例 DLL 不链接 OCCT，运行 `rad3d_verify plugins` 仍需要 OCCT 运行时（`rad3d_core` 本身依赖 OCCT）。
- 本轮实测（2026-12-21，Release x64）：`rad3d_verify.exe plugins` **696 项 PASS，exit 0，约 1.0–1.2 s**；
  `ctest --preset windows-release -R "^geometry\.plugins$"` 通过。详见第 7 节。

### 宿主侧最小用法

```cpp
#include <rad3d/plugins.hpp>
#include <rad3d/document.hpp>

rad3d::plugins::PluginHost host;                    // 默认 host 版本 1.0.0
for (const auto& entry : host.scan("build/windows-x64/Release")) {
    if (entry.ok) { /* entry.info.id / name / version ... */ }
    else          { /* entry.error：单个坏 DLL 不影响其它条目 */ }
}

rad3d::Document doc;
const auto outcome = host.run("build/windows-x64/Release/rad3d_example_plugin.dll", doc);
if (outcome.ok) {
    // outcome.createdBodyIds、outcome.log、outcome.message；doc 已提交
} else {
    // outcome.message 说明原因；doc 完全未改动
}
```

示例：`\Release\rad3d_verify.exe plugins`。当前没有默认“插件目录”或 UI 入口；调用方显式给出 DLL/目录路径。

---

## 3. C ABI v1

常量（`rad3d::plugins`）：

| 常量 | 值 | 含义 |
|---|---|---|
| `kPluginAbiVersion` | 1 | 结构布局 + 导出符号的二进制 ABI；不兼容变更时递增 |
| `kPluginApiMajor` | 1 | `Rad3DPluginHost::apiVersion` 承载的语义 API 版本 |
| `kHostVersion` | `"1.0.0"` | 宿主版本（与 `CMakeLists.txt` 的 `project(Rad3D VERSION ...)` 手工同步） |
| `kPluginCapabilityAddPrimitives` | `1` | 唯一能力位：经 Host 表追加基元 |
| `kMaxPrimitivesPerRun` | 16 | 每次运行最多追加 16 个基元（见第 5 节） |
| `kMaxLogLineBytes` / `kMaxLogBytes` | 1024 / 65536 | 单行 / 总日志上限（UTF-8 字节，换行另计） |
| `kErrorBufferBytes` | 1024 | 宿主传给 `rad3d_plugin_run` 的 error 缓冲区字节数 |
| `kPluginHostRequiredSize` | `sizeof(Rad3DPluginHost)` | 插件解引用回调前应检查 `host->structSize >=` 此值 |

ABI v1 固定为 **Windows x64 MSVC**：`sizeof(void*) == 8`、`sizeof(Rad3DPluginInfo) == 64`、
`sizeof(Rad3DPluginHost) == 72`（`plugins.cpp` 中 `static_assert`；测试也校验）。
结构均为标准布局、可平凡复制；函数为 `extern "C"`、`__cdecl`（x64 下与默认调用约定一致）。
本轮不承诺跨编译器/跨 CRT/32 位/非 Windows 的 ABI 兼容；`plugins.cpp` 在非 Windows 上直接 `#error`。

### 插件必须导出的 3 个符号

```cpp
extern "C" __declspec(dllexport) std::uint32_t rad3d_plugin_abi_version(void);
extern "C" __declspec(dllexport) const Rad3DPluginInfo* rad3d_plugin_info(void);
extern "C" __declspec(dllexport) int rad3d_plugin_run(const Rad3DPluginHost* host, char* error, std::size_t errorSize);
```

- 以 `RAD3D_PLUGIN_BUILD` 编译插件时，`plugins.hpp` 的声明自动带 `__declspec(dllexport)`；
  宿主/测试不加该宏（普通 `extern "C"` 声明，不隐式链接）。示例用 CMake `target_compile_definitions(... RAD3D_PLUGIN_BUILD)`。
- `rad3d_plugin_abi_version()`：返回 `kPluginAbiVersion`；宿主**最先**调用并校验它。
- `rad3d_plugin_info()`：返回静态 `Rad3DPluginInfo*`；字符串指针须在 DLL 卸载前保持有效（示例用函数内静态 `std::string`）。
  元数据可重复查询；宿主每次校验后复制。
- `rad3d_plugin_run(host, error, errorSize)`：**返回 1 表示成功，其它值表示失败**（示例用 0）；
  失败时写入 NUL 结尾的 UTF-8 错误文本（缓冲区由宿主提供，`errorSize == kErrorBufferBytes`；宿主事后强制末字节为 NUL）。
  插件应自己 `try/catch`；逃逸的 C++ 异常由宿主捕获并按失败处理（仅同工具链/CRT）。

### `Rad3DPluginInfo`（64 字节）

| 字段 | 说明 |
|---|---|
| `structSize` | 必须等于 `sizeof(Rad3DPluginInfo)`；宿主先校验它再读其它字段 |
| `abiVersion` | 必须等于 `kPluginAbiVersion` |
| `id` | 小写 ASCII `[a-z0-9._-]`，3–64 字节，首尾为字母/数字，不能含 `..`；示例 `com.rad3d.example.bracket` |
| `name` | 必填 UTF-8，1–128 字节，不含控制字符，不能全空白；示例 `Rad3D 示例支架插件` |
| `version` | 必填 ASCII，1–32 字节，首字符字母/数字，字符集 `[0-9A-Za-z.+-]`；示例 `1.0.0` |
| `vendor` | 必填 UTF-8，1–128 字节，不含控制字符；示例 `Rad3D` |
| `description` | 可选 UTF-8，0–1024 字节，不含控制字符 |
| `minHostVersion` | 必填，点分数字版本（1–4 段，每段 0–999999，如 `0.0.9`）；必须 ≤ 宿主版本（逐段数值比较，`0.0.10 > 0.0.9`） |
| `capabilities` | 位掩码；v1 只认 `0x1`，未知位拒绝，且必须包含 `kPluginCapabilityAddPrimitives` |

### `Rad3DPluginHost`（72 字节，受支持的宿主接口面）

| 字段 | 语义 |
|---|---|
| `structSize` | `sizeof(Rad3DPluginHost)` |
| `apiVersion` | `kPluginApiMajor`（1） |
| `hostVersion` | 宿主版本 C 字符串（如 `"0.0.9"`） |
| `user` | 不透明宿主上下文，原样传回所有回调 |
| `log(user, utf8Message)` | 追加一行 UTF-8 日志；单行超 1024 字节按 UTF-8 边界截断并加 ` [truncated]`，总日志超 64 KiB 后追加 `[log truncated]` 并丢弃后续；日志只按字节保存，不解释内容 |
| `bodyCount(user)` | **暂存文档**当前实体数（原始实体 + 本次已成功追加的基元） |
| `addBox(user, name, x, y, z, sx, sy, sz, color, material)` | 追加长方体：最小角 `(x,y,z)`，尺寸 `(sx,sy,sz)`，mm；X/Y/Z 轴对齐 |
| `addCylinder(user, name, radius, height, x, y, z, color, material)` | 追加 Z 轴圆柱：底面圆心 `(x,y,z)`，半径 `radius`，高 `height`，mm；从 `z` 延伸到 `z+height` |
| `addSphere(user, name, radius, x, y, z, color, material)` | 追加球：球心 `(x,y,z)`，半径 `radius`，mm |
| `lastError(user)` | 最近一次失败宿主调用的 UTF-8 原因，或空串；指针在本次运行结束前有效 |

`add*` 返回值：成功为**正数实体 id**（即 `Document::add` 返回的 id，与提交后文档一致）；失败为 **0**，原因通过 `lastError` 获取。
**任一 `add*` 失败都会使整次运行作废**：即使插件随后又成功调用其它函数并返回 1，宿主仍拒绝提交
（`lastError` 在一次运行内不会被后续调用清除；见 `RAD3D_EXAMPLE_PLUGIN_IGNORE_ERROR=2` 测试）。

`add*` 参数规则（宿主校验；失败返回 0 且不改暂存文档，除非注释说明）：

- `name`：非空指针；UTF-8；1–128 字节；不含 C0/C1/DEL 控制字符；不能全为空白；原样保留（不 trim）。转成 UTF-16 后存入 `Body::name`。
- `color`：`#RRGGBB`，恰好 7 字节；十六进制；存储时规范化为大写（`#a1b2c3` → `#A1B2C3`）。
- `material`：非空指针；去除首尾 ASCII 空白（空格/Tab/CR/LF）后 1–64 字节；合法 UTF-8；不含控制字符。示例含 UTF-8 材质 `"铝"`。
- 几何：尺寸/半径/高度必须有限且 > 0（OCCT 精度阈值），位置必须有限；否则 `Invalid dimension` / `Invalid position`。
- 每次运行最多成功追加 `kMaxPrimitivesPerRun = 16` 个基元；达到上限后再调用 `add*` 返回 0，原因含
  `primitive limit reached (max 16 primitives per run)`。

**不提供**：读取几何/实体/外观/草图、修改或删除已有实体、显隐、撤销/重做、选择、访问 `Document`/OCCT、文件 I/O、
注册命令/UI、网络、插件配置存储、事件钩子、异步任务。插件能做的只有：读暂存实体数、追加带名称和外观的 3 种基元、写日志。

宿主 C++ 侧类型（`rad3d::plugins`）：

- `PluginInfo`：校验后的元数据 + `abiVersion`、`capabilities`、`path`（绝对路径）。
- `PluginCatalogEntry { path, ok, info, error }`：`scan` 的单项；坏 DLL 为 `ok=false` + 非空 `error`。
- `PluginRunOutcome { ok, abiVersion, createdBodyIds, message, log, revisionBefore, revisionAfter }`：
  `createdBodyIds` 仅 `ok==true` 时非空；失败时为空；`revisionBefore == revisionAfter`；`message` 为简短成功摘要或失败原因；
  `log` 为插件日志（每行以 `\n` 结尾）。
- `class PluginHost`：
  - `PluginHost()`（宿主版本 `kHostVersion`）或 `explicit PluginHost(std::string hostVersion)`（点分数字；非法抛 `std::invalid_argument`）。
  - `inspect(path)`：加载 + 校验 + 卸载；成功返回 `PluginInfo`，失败抛 `std::runtime_error`（原因清晰）。
  - `scan(directory)`：非递归扫描普通文件 `*.dll`（扩展名大小写不敏感），按文件名（宽字符序数）排序；逐项 `inspect`，
    坏项不抛异常而写入 `entry.error`；目录不存在 → 空结果；路径存在但不是目录（或目录不可枚举）→ 抛 `std::runtime_error`。
  - `run(path, Document&)`：见第 5 节；加载/校验/插件失败都通过 `outcome.ok == false` 返回（不抛异常）；
    `inspect` 风格的失败原因在 `outcome.message` 中；不修改文档。

### 加载与校验顺序

1. 路径存在且为普通文件（否则 `plugin file not found` / `plugin path is not a regular file` / `cannot access plugin file`）。
2. `LoadLibraryExW(绝对路径, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH)`；失败报 `cannot load plugin '<path>': <Win32 文本> (Win32 error N)`。
   RAII `LoadedModule` 保证所有成功/失败/异常路径恰好 `FreeLibrary` 一次。
3. `GetProcAddress` 查 3 个符号；缺失报 `not a Rad3D plugin (missing export(s): ...)`（列出全部缺失符号）。
4. 调用 `rad3d_plugin_abi_version()`；不等于 1 报
   `plugin ABI version mismatch for '<path>': plugin reports ABI X, host supports ABI 1`，**不调用** `rad3d_plugin_info`/`run`。
5. 调用 `rad3d_plugin_info()`；先读 `structSize`（≠64 即拒绝，不读后续字段），再校验 `abiVersion` 字段及其余元数据/能力/最低宿主版本；
   失败报 `invalid plugin metadata in '<path>': <原因>`。
6. 只有全部通过，`run()` 才构建 Host 表并调用 `rad3d_plugin_run`。

字符串读取一律带长度上限（先 `memchr` 限定范围），避免插件未 NUL 结尾导致无界读取/分配。
`rad3d_plugin_abi_version` / `rad3d_plugin_info` 抛出的 C++ 异常会被转换成清晰的加载/校验失败（不会以未处理异常逃出 `inspect`/`run`）。
`rad3d_plugin_info` 返回 `nullptr`、`structSize` 不符、未知能力位、`minHostVersion` 格式错/过高、id/name/version/vendor 非法等均拒绝；
测试覆盖 13 种坏元数据变体（见第 7 节）。

---

## 4. 示例插件 `com.rad3d.example.bracket`

默认行为（不设任何环境变量）：通过 Host 表追加一个三件式“支架”，返回 1。

| 顺序 | 调用 | 名称 | 几何（mm） | 颜色 | 材质 | 体积（mm³） |
|---|---|---|---|---|---|---|
| 1 | `addBox` | `插件支架·底板` | 角 `(-30,-20,0)`，尺寸 `60×40×6` | `#3FA36B` | `PLA` | 14400 |
| 2 | `addCylinder` | `插件支架·凸台` | 底面 `(0,0,6)`，`r=12`，`h=18` | `#F0A030` | `铝` | 2592π ≈ 8143.008 |
| 3 | `addSphere` | `插件支架·球顶` | 球心 `(0,0,32)`，`r=8` | `#8E6CCF` | `ABS` | 2048π/3 ≈ 2144.661 |

装配：底板占 z∈[0,6]，凸台从底板上表面 z=6 起高 18（z∈[6,24]），球顶中心 z=32、最低点正好落在凸台顶面 z=24；
整体包围盒 60×40×40。三体互不布尔合并（各自独立实体，便于测试与撤销），外观：绿色 PLA 底板、橙色“铝”凸台、紫色 ABS 球顶。

日志（5 行，UTF-8）：

```
example bracket: begin (host 1.0.0, bodies=0)
bracket: addBox "插件支架·底板" -> #1
bracket: addCylinder "插件支架·凸台" -> #2
bracket: addSphere "插件支架·球顶" -> #3
bracket: done (created 3 primitives; bodies=3)
```

示例内 `rad3d_plugin_run` 用 `try/catch` 包住所有逻辑（`THROW` 测试钩子除外，见下），失败时写 error 缓冲并返回 0。

---

## 5. 事务、提交与撤销语义

`PluginHost::run(dll, document)`：

1. 加载并校验 DLL（失败：不触碰文档，`ok=false`）。
2. **暂存**：`Document staged = document;`（复制实体、草图、revision、nextId、撤销/重做历史、特征历史、documentId）。
   复制或分配失败：`ok=false`，文档不变。
3. 构建 `Rad3DPluginHost`，`user` 指向本次运行的 `RunContext`（`staged` 指针、created ids、日志、lastError），调用插件的 `rad3d_plugin_run`。
   Host 回调全部 `noexcept` 且内部 `catch(...)`；异常不会穿回插件；插件抛出的 C++ 异常由宿主 `catch` → 失败。
4. 失败条件（任一）：插件返回 ≠1；error 缓冲非空（仅用于失败文案）；`ctx.lastError` 非空（宿主调用曾失败，含后来恢复）；逃逸异常。
   失败时**不提交**：`document` 完全未动 —— 实体、revision、nextId、撤销/重做栈及其字节估算、特征历史、序列化字节均与运行前一致。
   `outcome.createdBodyIds` 为空；`outcome.log` 保留插件此前写入的日志（用于诊断）；`revisionBefore == revisionAfter`。
5. 成功前完整性检查：记录的 id 均为正、互不重复、存在于 staged；`staged.bodies().size() == 原实体数 + 记录数`。
   任一不符 → 视为失败，不提交。
6. **提交**：`document = std::move(staged);`。由于 staged 从 document 复制而来，其 `past`/`future` 已包含原历史 +
   本次插件产生的普通编辑步骤；移动赋值（`std::string`/`std::vector` 的移动为 noexcept）保留整个历史。
   `outcome.revisionAfter = document.revision()`。

### 撤销：不是单步原子撤销（如实说明）

- 每个基元由两次普通文档编辑组成：`Document::add`（一步）+ `Document::setAppearance`（一步；若颜色/材质恰好等于该新实体默认值
  `#4A90D9`/`ABS` 则 `setAppearance` 为 no-op，不产生步骤）。因此默认示例一次运行 = **6 个撤销步骤**，最多 16 个基元 = 32 步。
- 一次插件运行**不是**一个撤销步骤；逐次 `undo()` 会依次撤销：球顶外观 → 球顶 → 凸台外观 → 凸台 → 底板外观 → 底板。
  撤销完 6 步回到运行前状态；`Document::nextBodyId()` 不回退（沿用 `Document::undo` 的既有行为，后续再运行从 4 开始）。
- 原文档的撤销/重做历史被保留：示例运行前后原有步骤仍在，redo 可重放插件步骤。撤销全部插件步骤后，redo 全部也可恢复。
- `Document` 的既有历史预算（默认 50 步 / 128 MiB）照常生效：若原文档已有很深的历史，追加步骤可能裁掉最早的步骤。
  把每次运行上限设为 **16 个基元（≤32 步）**，是为了让满额运行从空/较短历史开始时完整落在默认 50 步预算内；
  更深的已有历史仍可能被裁剪。这是“不做单步合并、且不改 Document 接口”带来的已知限制。
- 撤销到插件运行前会回到原状态（实体/外观/特征历史/rev 递增），但 revision 会因 undo/redo 递增，故序列化字节与运行前不再相同
  （`Document::undo` 既有语义）；失败回滚路径则连序列化字节也完全一致（测试逐字节验证）。

### 与 R18 特征历史的关系

- 插件只能 `Document::add`，不能新增/修改参数特征。成功提交时若文档存在**未分离**的参数特征历史，
  `Document::add` 会按既有规则把历史标记为 `detached`，`detachReason == "Add body"`；已记录特征列表与几何保持不变。
- 失败运行不触碰特征历史（仍 attached、列表/内容不变，序列化字节一致）。
- 成功运行后逐次撤销完 6 步，历史恢复为 `detached == false`（撤销快照带回运行前状态）；之后参数重建 `rebuildFeatureHistory()` 可再次成功。
- 插件新增的实体不参与参数重建；这是直接编辑，不是参数特征。

---

## 6. 示例测试/故障注入开关（仅开发测试，不是 API 契约）

示例插件读取进程环境变量（同 CRT 动态运行时）。这些开关只用于验证宿主边界处理，随时可能调整；真实插件不应读取它们或故意抛异常。
未设置或设为空/`0` 时为默认支架行为。测试开始时会清空这些变量，每个用例用 RAII 恢复。

| 环境变量 | 行为 |
|---|---|
| `RAD3D_EXAMPLE_PLUGIN_FAIL=1` | 暂存全部 3 个基元后返回 0，error 为 `example plugin requested failure after staging 3 primitives ...`（日志 4 行，无 done 行）。验证回滚。 |
| `RAD3D_EXAMPLE_PLUGIN_THROW=1` | 暂存一个 box 后**故意**让 `std::runtime_error("example plugin test hook: uncaught C++ exception after staging")` 逃出 `rad3d_plugin_run`（绕过自身 catch；`C4297` 局部抑制）。验证宿主 ABI 边界 catch、日志保留、回滚。始终会抛（即使 add 失败）。 |
| `RAD3D_EXAMPLE_PLUGIN_IGNORE_ERROR=1` | 用非法颜色 `not-a-color` 调 `addBox`（返回 0），记录 `lastError`，然后返回 1。宿主必须因 `lastError` 非空拒绝整次运行。 |
| `RAD3D_EXAMPLE_PLUGIN_IGNORE_ERROR=2` | 同上，再追加一个合法 box（成功，得到 id），仍返回 1。验证宿主错误是粘性的：后续成功调用不清除，运行仍被拒绝、全部暂存丢弃。 |
| `RAD3D_EXAMPLE_PLUGIN_BAD_ABI=1` | `rad3d_plugin_abi_version()` 与 `Rad3DPluginInfo::abiVersion` 都返回 999。宿主在调用 `info`/`run` 前拒绝。`=throw` 时 ABI 查询函数抛 C++ 异常，验证宿主把它转成加载失败且不调用 `run`。 |
| `RAD3D_EXAMPLE_PLUGIN_BAD_INFO=<v>` | 返回坏元数据：`name`（空）、`utf8`（`bad\xFF\xFE`）、`id`（`Bad Plugin ID!`）、`version`（空）、`vendor`（空）、`minhost`（`99.0.0`）、`hostfmt`（`abc`）、`caps`（`0x80000000`）、`nocaps`（0）、`structsize`（8）、`abifield`（`abiVersion=7`）、`null`（`rad3d_plugin_info` 返回空指针）、`throw`（`rad3d_plugin_info` 抛 C++ 异常）。 |
| `RAD3D_EXAMPLE_PLUGIN_COUNT=<n>` | 改为追加 `n` 个 `插件阵列·1..n` 盒子（4×4×4，`#4A90D9`，PLA），`n` 解析为 1..1000；第 17 个起触发宿主上限。 |
| `RAD3D_EXAMPLE_PLUGIN_INVALID=<case>` | 发起一次非法 `add*` 并报告宿主拒绝；收到 0 后写 error 返回 0。用例：`box-zero-size`、`box-negative-size`、`box-nan-position`、`box-inf-size`、`name-empty`、`name-blank`、`name-control`、`name-invalid-utf8`、`name-too-long`、`name-null`、`color-short`、`color-word`、`color-non-hex`、`color-null`、`material-empty`、`material-control`、`material-too-long`、`material-invalid-utf8`、`material-null`、`cyl-zero-radius`、`cyl-negative-height`、`cyl-nan-base`、`sphere-zero-radius`、`sphere-negative-radius`、`sphere-inf-center`。 |
| `RAD3D_EXAMPLE_PLUGIN_PROBE=normalize` | 追加一个 box（名 `插件探针·归一化🧩`，颜色 `#a1b2c3`，材质 `  PLA  `）；验证小写颜色大写化、材质 trim、CJK + 中点 + 4 字节 emoji 名称。 |
| `RAD3D_EXAMPLE_PLUGIN_PROBE=boundary` | 追加一个 box，名称恰 128 字节、材质恰 64 字节；验证边界值被接受且完整保存。 |
| `RAD3D_EXAMPLE_PLUGIN_NOISY=1` | 先写一条 4096 字节长行，再写 2000 行噪声，然后照常执行支架；验证单行/总日志上限与 ` [truncated]` / `[log truncated]` 标记，且运行仍成功。 |

---

## 7. 测试覆盖（`tests/core/plugins.cpp` → `rad3d_verify plugins`）

- **构建/ABI**：示例 DLL 存在；常量；`sizeof` 布局（64/72）；`kPluginHostRequiredSize`。
- **inspect**：元数据全字段；`minHostVersion` 数值比较（0.0.8 拒绝、0.0.9/0.0.10/1.0.0/0.0.9.0 接受）；
  10 种非法宿主版本字符串；缺失文件、目录、文本文件、空文件、系统 `version.dll`（可加载但无导出）的错误信息；
  中文+空格目录中改名副本仍被识别。
- **scan**：非递归、仅普通 `*.dll`（大小写不敏感）；目录名 `folder.dll` 与非 DLL 文件被忽略；5 个条目按文件名排序；
  2 有效 + 3 无效；文本/空文件 → 加载错误；`no_exports.dll` → 缺导出错误；缺目录/空目录 → 空；普通文件路径 → “not a directory”。
- **空文档运行**：成功、id 1/2/3、rev 0→6、nextId 4、6 步历史、三个实体的名称/颜色/材质/可见性、尺寸与解析体积
  （14400、2592π、2048π/3，含 OCCT 实际度量）、5 行日志、`bodyCount()` 起始/结束值；
  撤销 1 步只回退球顶外观、撤销 6 步完全回退、redo 6 步恢复；同文档第二次运行 id 4/5/6、rev 18→24、
  `bodyCount` 看到 3→6、历史 12 步；另一文档从 id 1/rev 0 独立开始。
- **已有文档**：已有实体 + 自定义外观不被改动；新 id 2/3/4；rev 2→8、steps 2→8；undo 6 步 → 原状态且原历史仍可继续 undo/redo；
  一直 undo 到空文档、redo 回原状态及插件运行后状态（rev 8→14→16→18→24）；原实体名称/外观/体积保持。
- **R18 特征历史**：用 `Profile::rectangle` + `applySketchFeature` 建 20×15×8=2400 mm³ 参数实体；失败运行后特征历史仍 attached、字节不变；
  成功运行后 detached / `Add body`、列表与几何保留、`rebuildFeatureHistory` 因 detached 拒绝；undo 6 步后重新 attached、重建成功。
- **失败回滚**（均比较 revision、historySteps、historyBytes、nextId、实体数、undo/redo 可用性，并把文档另存为 `.rad3d` **逐字节比较**）：
  `FAIL`（暂存 3 个基元后失败，4 行日志）、`THROW`（跨 ABI 异常）、`IGNORE_ERROR`（=1 与 =2 粘性错误）、
  `COUNT=17`（第 17 个触发上限，前 16 个已暂存）、`BAD_ABI`（未调用 run，日志空）、旧宿主 `0.0.8`、13 种坏元数据
  （含空 info 指针、info 抛异常）、`BAD_ABI=throw`（ABI 查询抛异常被转成清晰失败且未调用 run）、
  5 种坏路径（缺失/文本/空/目录/无导出）、25 种非法 `add*` 参数（每个都验证宿主拒绝原因、日志、无 id、文档字节不变）。
- **配额边界**：`COUNT=16` 成功：16 实体、rev 32、32 步历史（≤ 默认 50）、id 1..16、undo 32 → 空且栈耗尽、redo 32 → 恢复、rev 96。
- **归一化/边界/日志**：`PROBE=normalize`（小写 hex→大写、材质 trim、CJK+中点+emoji 名称）、`PROBE=boundary`（128 字节名、64 字节材质）、
  `NOISY`（总日志 ≤ 64 KiB、两种截断标记、首行保留、单行 ≤ 1024+标记、保留 >500 行、运行仍成功且 3 个实体提交）。
- 清理：临时目录（`%TEMP%/rad3d-plugins-<random>`）RAII 删除；环境变量 RAII 恢复；每个用例的 `.rad3d` 快照留在临时目录内一并删除。
- 本轮实测：**696 项 PASS，0 失败，exit 0，约 1.0–1.2 s**（Release x64，2026-12-21）；`ctest -R "^geometry\.plugins$"` 通过；
  本任务完成时全量 `ctest --preset windows-release` 26/26 通过；随后 lead 在同一构建中接入 i18n（新增 `geometry.i18n`），
  最终全量回归以 lead 的运行与报告为准（i18n 接线后 `geometry.plugins` 仍为 696 PASS 并通过）。

---

## 8. 已知限制 / 未验证事项（如实）

1. **不是安全隔离**：见第 1 节。无沙箱/签名/权限隔离/插件商店；插件崩溃可拖垮宿主；不捕获 SEH/访问冲突；未做恶意 DLL/提权/越权访问测试（原型前提是可信开发者代码）。
2. **仅开发环境、Windows x64、同一 MSVC 工具链/动态 CRT**：未验证 Clang/MinGW、32 位、非 Windows、不同 CRT 或 Debug/Release 混用；
   C++ 异常跨 DLL 边界只在同工具链下由宿主 `catch`。`plugins.cpp` 在非 Windows 上 `#error`（如未来要跨平台需另行设计）。
3. **不是单步撤销**：每次运行按普通编辑追加撤销步骤（每基元 add + 外观 = 2 步）；`Document` 历史预算（默认 50 步/128 MiB）照常裁剪旧步骤。
   满额 16 基元 = 32 步；若原文档已有 >18 步历史，追加后仍可能裁掉最早步骤。未实现“整次运行一个撤销步骤”。
4. **特征历史被分离**：成功运行会因 `Document::add` 将活动参数历史标为 detached（`Add body`）；插件实体不是参数特征。
   undo 全部插件步骤可恢复 attached；但若用户先做了其它编辑，则按既有分离规则处理。
5. **仅有 3 种基元追加**：无读取/修改/删除/布尔/草图/文件/UI/命令/配置/事件/异步/事务回调；无法在运行中提交部分结果；不能返回几何数据。
6. **其他未做**：无默认插件目录、无 UI 入口、无安装/打包/升级/卸载/商店/签名/发布者展示、无许可证元数据、无插件间依赖/版本兼容仲裁、
   无重复 id 检查（调用方自行处理）、无插件隔离进程/超时/取消（死循环会挂住宿主）、无内存/句柄泄漏压力测试（RAII 卸载经成功与多类失败路径行使，但未用 ASan/计数验证）。
7. **测试专用开关**（第 6 节）读取环境变量并故意制造失败/异常，仅用于验证边界；不属于插件 API 契约。示例默认行为不依赖它们。
8. **错误/日志文案**：API 错误信息与示例日志为英文/中英混合（UTF-8），未接入本轮 i18n；插件元数据/实体名/材质支持 UTF-8。
9. **测试依赖**：`missing export` 用例依赖系统 `%SystemRoot%\System32\version.dll`；`RAD3D_EXAMPLE_PLUGIN` 宏指向构建目录，需先构建示例 DLL。
10. 未做插件搜索路径/默认目录策略；未做真实第三方插件验证；只验证了示例 DLL 与系统 DLL 负例、改名/Unicode 路径副本。
11. 未运行全量 CTest/窗口测试作为本任务验收（apps/windows 由其他工作流并行修改）；本任务只验收 `geometry.plugins` 与示例 DLL 构建，详见交付说明。
12. `kHostVersion` 与 `CMakeLists.txt` 的工程版本需手工同步（`1.0.0`）；示例 `minHostVersion` 固定为 API 引入基线 `0.0.9`；版本升级时请同步修改并重跑测试。

---

## 9. 本轮改动清单（供 lead 合并 README/报告）

- 新增 `core/include/rad3d/plugins.hpp`、`core/src/plugins/plugins.cpp`、`plugins/example/example_plugin.cpp`、`plugins/example/README.md`、`tests/core/plugins.cpp`。
- `CMakeLists.txt`：`rad3d_core` 加 `core/src/plugins/plugins.cpp`；新增 `rad3d_example_plugin` SHARED target（`RAD3D_PLUGIN_BUILD`、`/W4 /permissive- /utf-8`、
  Release 输出到 `build/windows-x64/Release/rad3d_example_plugin.dll`）；`rad3d_verify` 加 `tests/core/plugins.cpp`、`RAD3D_EXAMPLE_PLUGIN` 宏、
  scenario 列表加入 `plugins`（CTest 名 `geometry.plugins`）。
- `tests/core/verify.cpp`：仅新增 `verifyPlugins()` 声明与 `mode == "plugins"` 分支。
- 未改 `apps/windows`、`document.hpp`、`docs/`、根 `README.md`、其他核心/测试源。
