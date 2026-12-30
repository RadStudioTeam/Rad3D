# BETA-1 发布基线与包验证

根据[交付计划](../engineering/plan.md#beta-1-发布基线)建立 iPad 0.0.1 的工程基线。起点 `8c4f729`，265 个输入，指纹 `1c4dbff43036213c894d79a82d28e4a53748db30a951e32b4d4dc0201f3411f6`。分批提交计划、许可、校验和构建接线。已有网站工作区补丁只留在本地，提交前后 `git patch-id --stable` 相同。main 保持不变。

## 首发范围

面向使用 iPad 和 Pencil 制作打印零件的创客、修改 STEP 的设计人员和初次使用者。最低部署 iPadOS 16.0，设备 arm64，仅 iPad。以 Air M4 为主测，基础款、高刷新率 Pro、接近最低系统版本的设备待第 7 阶段验证。部署目标不代表全系已测。Android 保留文件互读与直线编辑技术预览，Windows 工具不分发。

对照[产品定义](../01-product.md)及[现有限制](../engineering/beta-known-issues.md)。可用指已有工作流并列入本轮验证，受限指只覆盖所列子集，不开放指不列入本次 iPad 对外承诺。逐项最终签收在后续阶段完成。

| 项目 | 分类 | iPad 验证边界 |
|---|---|---|
| R01 | 可用 | 本地项目管理、复制、重命名、回收与恢复，重名及真实提供者待测 |
| R02 | 受限 | 旋转、平移、缩放、视图立方体与适配，不承诺全部投影切换 |
| R03 | 受限 | Pencil 顶点、边、面、双击整实体及多选，遮挡与无笔另验 |
| R04 | 可用 | 基准面和实体面基础草图，直线、矩形、圆和圆弧及尺寸编辑 |
| R05 | 受限 | 吸附和支持的尺寸约束，不承诺固定原点或零自由度 |
| R06 | 受限 | 一次一个闭合轮廓组及内孔，不承诺任意多个外轮廓批量成型 |
| R07 | 可用 | 拉伸、切除、旋转，核对方向、贯穿、预览与一次撤销 |
| R08 | 可用 | 布尔工具，验证目标体、工具体保留与空交集 |
| R09 | 可用 | 多边圆角、倒角、抽壳，失败可调整重试 |
| R10 | 可用 | 平移、轴旋转、镜像和线性阵列，核对整组撤销 |
| R11 | 受限 | 对象列表、分类与显隐，复杂隔离和依赖删除待验 |
| R12 | 受限 | 先核板厚、孔径及体积，不宣称任意几何组合可测 |
| R13 | 可用 | 会话撤销、重做和分支清理，不承诺重开后保留撤销栈 |
| R14 | 可用 | 正式保存、检查点、恢复另存，拒绝旧版、损坏及未知工程 |
| R15 | 可用 | STEP 实体、英寸转换、选定对象导出，不保留装配语义 |
| R16 | 受限 | STL 作为参考网格与打印输出，按毫米核对，不转为精确实体 |
| R17 | 受限 | 支持的高级约束、冲突与剩余自由度，角度输入按实际入口 |
| R18 | 受限 | 支持的编辑链及引用诊断与重选，不承诺全部历史参数编辑 |
| R19 | 受限 | 双截面放样和单路径扫掠，不含多路径、导轨和任意带孔截面 |
| R20 | 受限 | 已有外观和工程预览按界面核对，iPad 3MF 交付不开放 |
| R21 | 受限 | 中英文界面。本轮无客户端插件执行、商店或建模 Agent |

## 样件与预算

以本报告下列工程修订固定 [v23 正例](../../tests/fixtures/v23)、[故障工程](../../tests/fixtures/arch-p1.1-broken.rad3d)、仓库 v1–v6 拒绝样件、[英寸板与触笔回放](../examples)及[人工 A/B/C](../guides/ipad-manual-acceptance.md)。仅 schema 23、引用版本 1。新增样件单独记录输入及期望值，不能用更轻的场景替代基准。

- Q01–Q04 沿用[产品指标](../01-product.md#5-质量目标与发布标准)和[性能计划](../engineering/plan.md#beta-4-性能与长稳)。固定约 10 万三角形 60 秒，目标 60 FPS，脚本允许测量抖动至 59 FPS，帧 P95 ≤20 ms。每轮输入、拖动、切孔各至少 100 次，P95 ≤30/50/300 ms。双端文件回读核尺寸、体积和单位。长稳至少 1800 秒、撤销重做各 30 次、前台提交后 5 秒内启动自动保存。
- A 样件按矩形、拉伸、切孔、四边圆角分别重复，普通编辑从确认至首个可见结果，撤销从点击至上一有效状态可见。预热后三轮，每项每轮至少 100 次，冷启动、失败与取消单列。新增 P95 目标分别为 300、500 ms。长任务首次反馈 ≤200 ms，无反馈主线程阻塞不得超过 1 秒。操作组、主线程等待和写盘分别计时。
- Q05 覆盖真实离线、无笔、左右手、主题及读屏。Q06 单端至少 5 人，统一引导 2 分钟后至少 4 人在 15 分钟内独立完成 A 建模及导出。本报告不签收这些产品指标。

## 许可与重建

- `57b058d` 只增加 249 份注释，包含 CMake、Gradle、客户端、内核、插件示例、脚本、测试、网站和资源模板。只改第一方封装，保留脚本解释器首行、XML 声明、内嵌许可与第三方原文。预审发现 PowerShell 构建脚本漏扫，`4b3a7ed` 单独补齐。250 份是仓库源码检查范围。工作流 YAML、JSON、翻译目录与媒体按配置或资源管理，非源码头扫描项。Gradle 包装器、生成的站点 JS、第三方许可目录及依赖构建产物分别按上游与生成规则处理。
- [第三方声明](../../licenses/THIRD_PARTY_NOTICES.md)、[MPL 原文](../../LICENSE)、[OCCT 例外](../../licenses/OCCT_LGPL_EXCEPTION.txt)及[重建步骤](../guides/ipad.md#release-复建与校验)共同交付。应用内保留 OCCT 醒目声明、许可文本、上游归档、Rad3D 公开源码地址与修订。设备与模拟器各自静态链接 OCCT，不能混用。分发前核对公开源码、依赖、可重建材料与实际包的一致性，工程检查不代替法律意见。
- 本机 macOS arm64，Xcode 27.3，设备 SDK 27.3，Swift 6.4.4，CMake 4.5.2，Python 3.9.6，RapidJSON 1.1.0，SDK zlib，OCCT 8.0.2 的固定源码为 `83f9abe9477af36e4ca218e1468068aed052779f`，归档 SHA-256 `bfa7135a86b3c88db174637e5aa5eda72a32a21951b14ae82c79df6d7ffd4d8b`。全应用 `org.rad3d.ipad`，Release，关闭 UI 预览、测试夹具和设备签名。主机 Release 开启测试。本地干净检出重新编译应用与主机，复用对应 SDK 的 OCCT CMake 导出，未从零编译整套依赖。

## 本地证据

1. `7466350` 在独立检出 build/beta1/clean 首轮主机 43/43、共享 7/7、两次无签名 Release 通过。主工作区 `./scripts/build-android.sh app` 成功，未安装。预审未签收，指出遗漏 PowerShell、资源黑名单不完整及 HEAD 无法证明检出干净。返工加入许可范围、明确资源清单、设备身份字段检查与配置时指纹。开发中对非干净工作区过早退出，导致签名负例丢失诊断，调整为汇总错误后重测。
2. 复测提交 `20b1e787d3c34bac12966120a3c00774c93a5732`，在 build/beta1b/clean 重新检出，`python3 -B scripts/workspace-fingerprint.py` 输出 266 项，SHA-256 `8bb7da1b6353834e278a145206ac8d5845566067938b7be3aab3f05fca709e3d`。独立目录起止均无未提交文件。日志位于 build/beta1b，未提交原始产物。
3. check.log 记录 `python3 -B scripts/check-licenses.py` 250 份、`python3 -B tests/release/ipad_release_checks.py` 8 项、结构、样式、双语检查通过。以 `cmake --build build/host --parallel 3` 重建，`ctest --test-dir build/host --no-tests=error --output-on-failure -j2` 43/43，再筛选 `-R '^interaction\.'` 7/7。静态 Q05 通过，未代替离线实测。
4. 按[复建指南](../guides/ipad.md#release-复建与校验)使用预编译 OCCT 导出，设置 RAD3D_IPAD_BUILD_NUMBER 为 1 和 2，两次分别配置 Xcode 并执行 `cmake --build build/iphoneos --target Rad3D --config Release -- -quiet CODE_SIGNING_ALLOWED=NO`。两份 Info.plist 均为 0.0.1，构建号分别为 1、2。bundle1.log、bundle2.log 的修订与输入指纹匹配，state=clean，signing=unchecked。两次可执行文件 SHA-256 均为 `86891b3b02b7f938050cfca983a1095d519634b3386140eb5bdb52ded624b909`，版本差异在包元数据。
5. `python3 -B scripts/check-ipad-beta.py --require-clean-source --expected-build 2` 对实际包及干净副本通过。invalid、stale、fixture、unsigned 和 negative 日志分别记录配置号 01、预期构建号不符、混入样件、无签名冒充签名包等拒绝结果。真实包副本逐项加入 dSYM、xcresult、日志、改名 STEP、未知二进制、合成设备字段，篡改产品版本、修订、指纹、检出状态以及在独立检出临时加入未跟踪源码，均被拒。恢复副本和检出后再次通过。未在实际设备降级安装。
6. 回退时先停止分发，保留最后可用包及其工程副本。在独立目录检出旧修订，重新选择匹配的版本元数据、脚本、CMake 和依赖。撤回新增构建接线时同步撤回校验和调用方，保留许可声明。不要回写用户工程。Windows 本机编译、签名归档、TestFlight 安装与人工体验均未验。

## 远程与复核

[GitHub Actions 52675208225](https://github.com/RadStudioTeam/Rad3D/actions/runs/52675208225) 验证同一提交 `20b1e78`。首轮交互与防护、网站、Android 结构、iPad Release 通过。前两轮核心与模拟器、第三轮模拟器未获得托管 macOS ARM64 执行器，逐项注释确认容量不足，使用 `gh run rerun 52675208225 --failed --repo RadStudioTeam/Rad3D` 重试。第三轮核心通过，第四轮模拟器通过，最终 6/6 成功。未更改阈值。独立只读复核已确认两项预审阻断关闭，维护者认可声明及源码交付方式。实际分发前仍须对最终包复核。

独立只读终审确认候选、许可、构建、回退和六项 CI 的证据完整，BETA-1 工程验收通过。
