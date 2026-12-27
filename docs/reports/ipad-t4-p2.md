# iPad Beta · T4 全量国际化与 P2 修复记录

2026-12-27，工作区包含前面的未提交 iPad 修改。本次针对 P2 审查中 T4、P2-01、P2-02 及复审查出的 P2-03 至 P2-06 进行修复。

## 实现

- [AppText.swift](../../apps/ipad/Rad3D/Localization/AppText.swift) 新增 UI 表查询与格式化助手；静态文案走进程内缓存，避免 SwiftUI 重绘时重复查询字符串表。
- [UI.xcstrings](../../apps/ipad/Resources/UI.xcstrings) 共 648 个 `en` / `zh-Hans` 双语键；[Files.xcstrings](../../apps/ipad/Resources/Files.xcstrings)（94 键）与 [InfoPlist.xcstrings](../../apps/ipad/Resources/InfoPlist.xcstrings)（3 键）保持独立，合计 745 个双语键。
- 首页、项目管理、偏好设置、文件操作、草图、建模、变换、测量、约束诊断、视口与辅助功能标签均改用 `AppText`；仅保留生成文件/草图名称等持久化数据中的中文，避免改写用户数据。
- [HomeView.swift](../../apps/ipad/Rad3D/Home/HomeView.swift) 接收并显示 `message` 提示，修复 P2-01 中忙碌或编辑未结束时的拒绝原因在首页不可见；选中侧栏项、选中描边与「当前」徽标改用更深的蓝色填充和白色文字，提升亮暗背景上的可读性。
- [Rad3DApp.swift](../../apps/ipad/Rad3D/App/Rad3DApp.swift) 对 `--verify-document-host` 放行真实前后台处理；[test-ipad-openurl.py](../../scripts/test-ipad-openurl.py) 先切到「设置」使应用进入后台，再分发系统文件 URL，覆盖恢复前台路径。
- [check-ipad-i18n.py](../../scripts/check-ipad-i18n.py) 校验三份 iPad 字符串表、占位符顺序、`AppText` 键引用与 UI 源码中文硬编码扫描；已接入 [CI](../../.github/workflows/ci.yml)。[check-ipad-beta.py](../../scripts/check-ipad-beta.py) 同时核对编译后的 `UI.strings`。
- [ipad/CMakeLists.txt](../../apps/ipad/CMakeLists.txt) 将 `UI.xcstrings` 与 `AppText.swift` 纳入应用目标。
- **P2-03**：[OpenSourceLicensesView.swift](../../apps/ipad/Rad3D/Licenses/OpenSourceLicensesView.swift) 承载许可页标题、说明、列表导航和按钮双语；[OpenSourceLicenses.swift](../../apps/ipad/Rad3D/Licenses/OpenSourceLicenses.swift) 只保留逐字许可原文，静态检查豁免缩小到该内容文件，许可页界面纳入检查。
- **P2-04**：[CoreIssue.swift](../../apps/ipad/Rad3D/Localization/CoreIssue.swift) 统一映射 `com.rad3d.core` 原始错误为本地化提示，并把原始技术文本保留到共享错误详情；草图、建模、尺寸编辑和视口错误入口统一接入。桥接层空错误兜底改为英文技术诊断，静态检查禁止 UI 文件绕过映射直接展示 `error.localizedDescription`。
- **P2-05**：[test-ipad-openurl.py](../../scripts/test-ipad-openurl.py) 在真实后台→前台打开 `.rad3d` 与 STEP 后断言最终工作区状态（`home=0`、项目名、实体数、`canUndo`/`canRedo`），中英文均通过；对模拟器偶发 `simctl openurl` 超时先等待已投递证据再重试，避免误判和重复投递。
- **P2-06**：补齐中文亮色、中文暗色、英文亮色、英文暗色组合下的首页、建模工作区、草图与计算器、文件管理与许可页截图，修短英文多边形草图栏中会截断的 `Circumcircle`/`Incircle` 短标签。

## 自动验证

- `python3 scripts/check-ipad-i18n.py`：通过，`Files=94, InfoPlist=3, UI=648 keys, 822 AppText calls, 0 hardcoded Chinese UI strings`
- `python3 scripts/check-i18n-keys.py`：通过，`593 entries, 599 literal UI calls, 14 dynamic constraint names`
- `python3 scripts/check-sketch-style.py`、`python3 -B tests/ipad_release_checks.py`、`git diff --check`：通过
- `cmake --build build/iphonesimulator --config Debug/Release --target Rad3D`：均 `BUILD SUCCEEDED`，应用包包含 `en.lproj/UI.strings` 与 `zh-Hans.lproj/UI.strings`
- `./scripts/test-ipad-routing.sh`：英文与简体中文 `PASS documentRouting`
- `./scripts/test-ipad.sh "$SIMULATOR_UDID"`：完整模拟器套件通过（退出码 0），包含 kernel、reopen、fileDelivery、generalModeling、crashResume、undoDepth、inputLatency（`inputP95=16.812 ms`、`dragP95=22.219 ms`、`cutP95=26.817 ms`）、frameRate、startupProbe、memoryProbe、stepImport、ui-flow、中英文 documentRouting、`openurl` 中英文四组用例；日志 `build/ipad-p2-final-test.log`
- 四种语言/外观组合截图与许可页：`build/ipad-p2-visual/contact.png`、`build/ipad-p2-visual/licenses-contact.png`
- `./scripts/test-ipad-device.sh "$DEVICE_UDID" "$DEVELOPMENT_TEAM"`：最终修改已重新签名安装到真机 iPad Air 11-inch (M4) 并启动；kernel、reopen、fileDelivery、generalModeling、crashResume、undoDepth、frameRate、inputLatency（`inputP95=16.799 ms`、`dragP95=16.717 ms`、`cutP95=13.993 ms`）、startupProbe、memoryProbe、stepImport、ui-flow、documentRouting 与 Bambu Studio/Gmsh 独立回读全部通过；日志 `build/ipad-device-p2-final.log`

## 未覆盖

- 四种组合截图已完成并目检文字截断/控件重叠/颜色对比度，但仍未做人工视觉签收与 VoiceOver 逐屏检查。
- 真机 VoiceOver、真实 Apple Pencil 手感、系统文件提供者人工点选及 TestFlight 签名归档仍按原计划待人工验收。
