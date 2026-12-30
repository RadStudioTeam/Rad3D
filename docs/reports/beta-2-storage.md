# BETA-2 工程写入与恢复验证

[执行计划](../engineering/plan.md#beta-2-工程安全) · [任务 C](../01-product.md#c--失败与恢复) · [真机操作](../guides/ipad.md#真机调试)

基于 develop 的 `26d75ef`，macOS arm64、Xcode 27.3、OCCT 8.0.2，仅用测试夹具和临时工程。未提交网站内容不属于此候选。工程格式仍为 schema 23、引用版本 1，公开 ABI 不变。测试观察点仅编入启用测试的 Unix 主机内核。撤回时回退本阶段的工程改动，保留原件、检查点、旁车和备份，不用旧文件覆盖当前工程。

## 主机故障矩阵

在 `build/arch-p-host` 构建并运行下列命令。日志留在本地 `build/beta2/`。主机全量 43/43、交互 7/7、八组专项各连续三轮通过。单跑存储 963 项断言通过。独立 Gmsh 孔板与事务交付测试通过。

```sh
cmake --build build/arch-p-host --parallel 5
ctest --test-dir build/arch-p-host -j3 --output-on-failure --no-tests=error
ctest --test-dir build/arch-p-host -R 'geometry.(s4|beta_storage|recovery|files|dependencies|beta_c_api|projects|transactions)' --repeat until-fail:3 --output-on-failure --no-tests=error
ctest --test-dir build/interaction -R '^interaction\.' --no-tests=error --output-on-failure
bash scripts/test-step-hole.sh build/arch-p-host
bash scripts/test-transaction-delivery.sh build/arch-p-host
```

| 条件 | 观察与判定 |
|---|---|
| 正式保存开始、临时文件同步后、替换前、替换后 | 子进程逐点 SIGKILL，前三处旧文件逐字节相同，最后一处新工程可重开且备份是旧字节。父进程能重新取锁保存。 |
| STEP 暂存交付四处中断 | 先导出实际 STEP，提交期间终止。目标保留原字节或完整 STEP。 |
| 新检查点旁车四处中断 | 上一个完整对保留。缺旁车时普通恢复拒绝，发布后重开核对身份、修订、实体数和体积。 |
| 竞争写入 | 新建工程、故障副本、检查点与桌面恢复旁车在提交时遇到外来文件均拒绝。原工程和已有备份在提交点受扰均拒绝，检查竞争方字节、内存几何、撤销能力及保存基线。 |
| 空间及权限 | 文件大小上限触发 5 处真实 EFBIG，目录改为 0555 后拒写，恢复权限后可重试。没有填满整块磁盘。 |
| 损坏与版本 | 存储单跑拒绝 257 个损坏或篡改输入，含 200 个字节翻转以及数值版本 22 和 999，逐一检查拒绝后源字节不变。版本与跨工程保护另由文件、恢复和 C 接口测试覆盖。 |

新建目标在文件系统提交时排他发布。已存在目标使用协作锁、基线和提交前复查。绕过锁的外部写入仍可能落在最后一次检查和替换系统调用之间。进程强杀未模拟断电。Windows 和 Linux 的分支未在本机原生执行。

## iPad 与独立复核

初审发现已存在文件的提交点复查不足、局部会话未接收编辑器生命周期、检查点只查旁车存在。已补主机反例，调整编辑器测试。独立只读评审 p4audit 已复查上述代码。初版模拟器和 M4 三轮回执仅供对照，不能替代返工复验。

- 返工后应用编译输入按 `python3 -B scripts/workspace-fingerprint.py` 记录，267 个文件，`270c0126b63a8b63fd9022c81ecf8ecf1c3778624004cd079e87451fe42c4531`。随后仅增加主机测试的版本 22 与拒绝后字节断言，工作区指纹为 `22a22106f2b0250b01696b2bb8c36c9fe3370434c7ea09cf930203b968085716`。两次均不含网站，未将工作区结果认作干净检出或分发包验收。
- iPad 模拟器 Release 运行 `scripts/test-ipad.sh`，任务 C 自动保存 0.185 秒，恢复导出、另存新身份、重开续编及各 30 次撤销重做通过。完整日志 `build/b2sim2/ipad.log`。
- 同名工程测试通过应用的 `loadProject` 交替打开两个不同目录下的同名文件三轮。每次推拉、检查点、删除测试旁车后同修订补写、低内存通知、后台及前台处理、撤销，核对预览释放、身份、体积、恢复回执与源字节。直接调用应用的生命周期处理函数仅验证分支，不代表系统真实挂起。恢复列表将有同名元数据的工程排在孤立快照之前，真正打开时才验证配对。
- 真机使用 `scripts/test-ipad-device.sh` 的 Debug 安装、夹具、通用建模、强退、恢复与撤销深度段落。每次使用独立运行标识，回执在本机 `build/ipad-device/<运行标识>/`。中间构建在 M4 首次报 `FAIL crashResume resume`。拆分断言后发现列表和保存回执的 URL 对象不相等。改用项目已有的标准化路径比较，另外要求列表项重新开包通过，身份和修订均匹配。未放宽文件或模型要求。

### 最终本地回执

仅追加上述 iPad 验证代码，主机源码和测试未再变更。267 个输入的指纹为 `4b2be7d0614284ccfb83527577b92ce538754badcf099668345a618b22cf2a10`。模拟器重新构建并执行完整套件退出 0，日志 `build/b2sim3/ipad.log`。自动保存 0.071 秒，六次路径比较均无别名，中英文系统打开、独立 STEP 回读通过，输入、拖动、切割 P95 为 7.106、7.037、10.268 ms。

| iPad Air M4 轮次 | 自动保存秒数 | 续编与同名切换 | 撤销 / 重做 |
|---|---|---|---|
| 1 | 0.077 | 通过，6 次 | 30 / 30 |
| 2 | 0.070 | 通过，6 次 | 30 / 30 |
| 3 | 0.068 | 通过，6 次 | 30 / 30 |

三轮路径见本地 `build/beta2/third-runs`，各轮 `model-launch.json` 与 `model-termination.json` 进程号相同，终止请求均返回成功且信号为 SIGKILL。设备尽力报告的退出状态前两次为 0，第三次为信号 9，不据此推断退出码。三次均从恢复入口重开并导出回读，体积 27396.141623 mm³，另存后新身份可续编，原快照及旁车字节不变。每轮 6 次列表 URL 均存在别名，路径与内容校验全部通过。未做真人 Pencil、系统内存耗尽或掉电测试。

另记基线文档提交 `26d75ef` 的[CI](https://github.com/RadStudioTeam/Rad3D/actions/runs/52687993764) 首次系统打开期望 Sample，实际为 Sample-2。原修订重跑后六项成功。该问题未在本机三套模拟器回归复现，不能将其归因于上述 M4 路径别名。保留为间歇性问题跟踪。

独立只读复核 p4audit 已核对最终工作区指纹、主机与模拟器回归、三组真机原始回执和 URL 返工，结论为本地通过，可提交 develop 验证同候选 CI。

### 远程复验

`develop` 提交 `261c47c` 的[六项 CI](https://github.com/RadStudioTeam/Rad3D/actions/runs/52690973226)在第二轮全部成功。第一轮主机内核与模拟器两项未分配到 GitHub 托管 macOS ARM64 执行器，检查注释均为容量不足，仅重试失败项，未修改输入或阈值。此结果只适用于上述提交。

独立只读终审 p4audit 已复核本地和远端修订、指纹、CI 任务与取消原因，确认 BETA-2 工程验收通过。

## 后续回归

BETA-4 补测在 Android API 35 应用私有目录复现新建失败。上面的签收只对应当时已测范围。Android 专用发布分支改为同目录、禁止替换的原子重命名。修复、冲突与往返证据见 [BETA-4 补验](beta-4-performance.md#android-新建回归)。原有同名保护继续生效。
