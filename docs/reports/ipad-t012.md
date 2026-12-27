# iPad Beta · T0 至 T2 开发与验收

基线 `bd410b0`，对应[语言、主题和打开计划](../engineering/ipad-language-theme-files.md)第 0 至 2 阶段。T3 明暗画布见[T3 记录](ipad-t3.md)，T4 全界面翻译单独验收。

## T0 · 基线与回归约定

- Xcode 27.3、iOS 27.3 SDK、iPad A16 模拟器。执行 `./scripts/check-ipad.sh` 和 `./scripts/audit-ipad-q05-runtime.sh`，明暗、左右手、旋转标注及计算器基线留在本机 build/q05-runtime。原版 appTheme 默认暗色，亮色仍有深色画布。
- 原始中文范围包括文件菜单、工程库、保存状态、选择器前后提示、回收站和错误。现有自动保存重试通过中文前缀清错。选择器只过滤 .item，外部工程先复制再询问，STEP 追加误用放弃提示。启动只读取恢复列表，无自动恢复决策弹窗。
- [样件 A](ipad-general-modeling-a.md) 使用自动合成的 80 × 50 × 6 mm 板件，体积 23482.407105 mm³。[样件 B](../examples/inch-plate.step) 用于 STEP 单位验证。临时生成只读、同名、中英文长名、大写扩展名、类型伪装、损坏及目录夹具，不提交工程和设备数据。
- 操作顺序为先处理正在进行的笔画、手柄与预览，再检查打开意图、文件类型及核心内容。Pencil 选取与手指导航不变，空白取消不触发导入。正在编辑时拒绝切换，不自动提交。正式工程、源文件、相机、选中、撤销深度在失败或取消后不变。允许显式保存的结果保留。
- 从“文件”打开工程只创建独立副本，从外部打开 STEP 新建未保存工程。应用内追加 STEP 保留文件关联，只增加一次可撤销操作。系统入口在启动完成前暂存，重复事件不重复写入。用合成输入、系统分发、人工真机三类证据分别签收。

## T1 · 语言基础

- [FileText.swift](../../apps/ipad/Rad3D/Projects/FileText.swift) 使用稳定的语义键。[Files.xcstrings](../../apps/ipad/Resources/Files.xcstrings) 含 94 个双语键，[InfoPlist.xcstrings](../../apps/ipad/Resources/InfoPlist.xcstrings) 含应用及两种文档的显示名。系统选择简体中文或英文，开发语言为英文。切换语言后重启应用。
- 覆盖文件菜单、项目管理、回收站、保存与恢复、文件操作确认、工作区工程摘要及错误。文件操作失败时提供本地化提示，存在底层诊断时可在文件菜单查看详情。自动保存状态由 recoveryFailed 独立控制，重试成功不会清除其他错误。
- 传入名称和路径保留原文。测试以法语地区分别启动英文和简体中文，验证 12.5 mm 几何保存与重开、中文混合名称及数字占位符。全量工具文案、画布标注、计算器和其他地区的输入验收保留给 T4/T5。

## T2 · 系统关联与数据保护

- [Info.plist.in](../../apps/ipad/Resources/Info.plist.in) 声明 .rad3d 为自有类型，.step/.stp 为导入类型。只读打开，未注册 .stl 或任意文件。选择器按意图过滤，STEP 同时查询设备上已注册的同扩展名标识。
- [FileIntake.swift](../../apps/ipad/Rad3D/Projects/FileIntake.swift) 在访问权限有效期内协调读取普通文件，复制到独立临时目录。拒绝类型冲突、目录、符号链接及不支持的扩展名。具体内容由原有几何核心判定。操作结束或取消时清理临时文件。
- [Rad3DApp.swift](../../apps/ipad/Rad3D/App/Rad3DApp.swift) 的系统打开和应用内选择器共用入口。启动或忙碌时保留一个系统请求，同一在途请求去重。独立会话先完成工程快照或 STEP 解析，未保存时提供保存并继续、放弃、取消。确认后才将工程副本移入 Projects，重名添加数字后缀。外部 STEP 在新会话生成恢复副本。应用内 STEP 在原会话追加并保留原文件关联。
- 首轮发现 SwiftUI 延迟释放旧状态导致取消后临时副本仍存在。已显式清理并保留释放时的兜底。测试同时检查临时路径和工程列表。工程已保存时按原 URL 更新，不从显示标题重新构造路径。

## 自动验收与复现

环境为 iPad A16 模拟器、iOS 27.3、Release 0.0.1（1）。使用已有 OCCT 构建缓存，执行 `cmake -S . -B build/iphonesimulator` 和 `cmake --build build/iphonesimulator --config Release --target Rad3D -- -quiet`。设备构建目录改为 build/iphoneos 并追加 `CODE_SIGNING_ALLOWED=NO`。

| 检查 | 观察结果 |
|---|---|
| `ctest --test-dir build/mac --output-on-failure` 和 `ctest --test-dir build/interaction --output-on-failure` | 已有主机构建 40/40、独立交互 7/7 通过，本轮未改核心 |
| `python3 -B tests/ipad_release_checks.py` | 5 组通过，覆盖键集合、两种语言翻译状态及占位符类型顺序 |
| `python3 scripts/check-ipad-beta.py` | 无签名 Release 包通过，核对实际编译后的两份语言表、文档类型及禁止原地打开设置 |
| `python3 scripts/check-sketch-style.py`、`./scripts/audit-ipad-q05.sh` | 通过，基线模拟器空闲套接字 10 次抽样为零 |
| [双语路由自检](../../scripts/test-ipad-routing.sh) | 简中和英文通过。覆盖启动排队、同一请求去重、忙碌及预览保护、只读大写扩展名、伪装文件、取消、保存失败、重复导入、追加撤销和磁盘不足重试 |
| [系统 URL 验收](../../scripts/test-ipad-openurl.py) | 运行中的模拟器通过 simctl openurl 分发 .rad3d、.step、.STP。核对新工程副本、恢复文件、原件字节及截图。板件体积 23482.407 mm³，英寸 STEP 原始板件为 8193.532 mm³。另测关闭应用后打开损坏的 .rad3d，应用启动并显示格式错误，源文件未改 |

最终执行 `RAD3D_REQUIRE_READBACK=1 ./scripts/test-ipad.sh <模拟器>`，完整自检和两组系统文件分发通过。Bambu Studio 切片通过，Gmsh 回读 A、B 各一个实体，体积分别为 23482.407105、7558.532 mm³。B 为切槽后导出件，区别于原始英寸板件。合成输入、拖动与切孔各 100 次，P95 分别为 16.157、16.063、24.996 ms。本机日志 `build/t012/final-full.log`。

真机 Debug 自动套件随后在 iPad Air 11-inch (M4)、iPadOS 27.3.1 上通过，含 `documentRouting language=zh-Hans`。100 工程列表原先用未解析符号链接的路径比较，真机上 `/var` 与 `/private/var` 不一致；已改为与其它工程操作相同的路径归一化。系统“文件”里的人工点选、提供者和取消仍待签收。

首次从 Mac 工程路径直接发出 file URL 未完成。最终测试先把合成文件放入模拟器可读临时目录，使用系统 URL 分发，测试工程隔离在本次运行的 .tests 目录。没有注入选择结果。截图保存在本机 build/ipad-openurl，测试入口已接入 scripts/test-ipad.sh。

## 未签收

- 模拟器的系统文件 URL 分发不覆盖用户在“文件”中点选、分享面板、iCloud 下载中断、第三方提供者授权及拒绝。仍需用 M4 真机对空闲、未保存、预览中和前后台状态逐项复测。逐项检查取消不写文件，保存失败不切换，重复打开不覆盖。有效文件的冷启动排队为自动自检，实际冷启动验证使用损坏文件。
- 真机 VoiceOver、Apple Pencil、TestFlight、远程 CI 未在本轮运行。T4–T5 和既有长历史性能风险另行跟进。
