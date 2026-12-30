# iPad 构建与真机调试

[开发环境与主机测试](../../DEVELOPMENT.md) · [人工验收](ipad-manual-acceptance.md) · [交互规则](../06-interaction-rules.md) · [工程地图](../engineering/structure.md)

从仓库根运行。先用 `./scripts/check-ipad.sh` 检查工具。完整应用依赖 Xcode、RapidJSON 和构建脚本固定的 OCCT。模拟器、真机和主机的产物分别构建。预览仅供界面检查。

## 界面预览

```sh
cmake -S . -B build/ipad-simulator -G Xcode -DCMAKE_SYSTEM_NAME=iOS \
  -DCMAKE_OSX_SYSROOT=iphonesimulator -DCMAKE_OSX_ARCHITECTURES=arm64 \
  -DCMAKE_OSX_DEPLOYMENT_TARGET=16.0 -DBUILD_TESTING=OFF -DRAD3D_UI_PREVIEW=ON
cmake --build build/ipad-simulator --target Rad3D --config Debug
```

## 完整应用

```sh
./scripts/build-ipad.sh iphonesimulator
./scripts/build-ipad.sh iphoneos
# 启动一台 iPad 模拟器后运行，多台并存时在命令后传入目标 UDID
./scripts/test-ipad.sh
```

Xcode 工程在 build/<sdk>/Rad3D.xcodeproj。应用直接使用 build/occt-<sdk> 的 CMake 导出目标，另在 .deps/<sdk> 安装静态库与头文件。两种 arm64 库不能互换。设备构建关闭签名，只验证编译链接。上机前需在 Xcode 选择开发团队并签名。

## Release 复建与校验

应用的「开源许可」第三方声明末尾提供[公开仓库](https://github.com/RadStudioTeam/Rad3D)与实际源码修订。发布维护者应在分发前确认该修订和依赖源码可由接收者取得，保留归档、校验值、构建日志和许可证。使用独立 Git 检出，切到对应提交，避免在有未提交成果的目录内复建。缺少 Git 元数据的解压包可作本地实验，不能作为候选核验依据。

1. 用 `git rev-parse HEAD` 对照完整修订，`git status --porcelain` 须为空。安装 Xcode、CMake ≥3.25、Python 3 和 RapidJSON 1.1.0。按[脚本](../../scripts/build-ipad.sh)固定的 OCCT 快照与 SHA-256 下载、校验和构建静态库。授权说明及源码地址见[随包声明](../../licenses/THIRD_PARTY_NOTICES.md)。
2. [release.json](../../apps/ipad/release.json) 给出默认产品版本和构建号。正式分发按同一产品版本上次登记值递增，使用 1–9999 的无前导零整数。下面的 2 是复建示例，不会预留上传编号。每次变更修订、源码或构建号都要重新配置。生成的 Xcode 工程会保留配置时的值。
3. 在仓库根目录运行以下命令。保留版本、构建号、源码修订、输入指纹、工具链、包摘要和 CI 链接。不要把设备标识、签名材料或日志打入应用。

```sh
export RAD3D_IPAD_BUILD_NUMBER=2
python3 -B scripts/check-licenses.py
python3 -B tests/release/ipad_release_checks.py
./scripts/build-ipad.sh iphoneos
python3 -B scripts/check-ipad-beta.py --require-clean-source
./scripts/audit-ipad-q05.sh
unset RAD3D_IPAD_BUILD_NUMBER
```

通过时包内版本、构建号、HEAD、工程指纹与检出相符，包含双语资源和许可，未包含测试入口及额外文件。另一个终端可用 `--expected-build 2` 显式指定预期构建号。签名归档按实际 .app 路径另传 `--require-release-signature`，同时检查干净检出。无签名包仅作编译与内容检查。若检查失败，隔离该产物，恢复最后通过的修订及匹配依赖后在新目录重建，不剥离已有签名或覆盖已有用户工程。

### 替换 OCCT 后重新链接

在另一份本地检出中按需修改已解压的 OCCT 源码，保留原始归档和声明。用独立的 `RAD3D_BUILD_ROOT` 重新执行上述设备构建，脚本将重新编译 OCCT 并链接 Rad3D。也可将兼容的 8.0.2 CMake 导出目录传给 `-DOpenCASCADE_DIR`，沿用脚本中的 SDK、arm64、部署目标与 RapidJSON 参数。设备与模拟器库不得混用。修改依赖后另记源码差异与构建来源，本地重建物不继承发行方签名。应用工程指纹不包含 .deps，不能用来证明第三方库未变更。

## 真机调试

保存当前工作后再运行。先用 `./scripts/build-ipad.sh iphoneos` 生成设备工程，Xcode 登录开发账号，连接、配对并解锁启用开发者模式的 iPad。运行 `./scripts/test-ipad-device.sh <设备UDID> <开发团队ID>`。脚本允许 Xcode 注册设备并自动签名，安装 Debug 版，多次重启应用执行内核、Metal 拾取、工程重开、恢复、UI 和性能等测试。任务 C 会读取本轮隔离建模进程的启动回执，在收到自动保存成功报告并取回导出样件后，按该 PID 强制终止测试进程。重启后检查恢复、另存、重开、继续编辑、六次同名切换及各 30 次撤销和重做。若启动或终止回执缺失，应停止并核对设备状态，不按进程名猜测目标。首次如需信任，在 iPad 设置中核对自己的开发者身份后再运行。

测试由 RAD3D_DEVICE_TEST 编译开关启用。每次运行使用独立的 Projects/.tests 子目录，报告复制到 build/ipad-device 下。成功后应用回到正常启动状态。测试覆盖 OCCT、Metal 拾取、恢复、工程重开、导出回读，以及独立草图的约束/尺寸/复制/重命名/显隐/删除/重建撤销。物理笔触、掌触、文件选择器和交付取消需要单独操作。

## 复验与交接

- 建模从空白工程开始。按 [A 样件](../reports/ipad-general-modeling-a.md) 核对草图、拉伸、贯穿和圆角。旧板件仅限兼容与自动夹具。
- 用 `./scripts/test-ipad-routing.sh` 检查文件路由，保留系统提供者的人工验证。按[审查规则](../engineering/review.md)区分模拟器、真机自动和真人持笔。
- 设备脚本会安装开发版并重启应用。先保存工程并确认设备可用。使用 `./scripts/test-ipad-frame-large.sh <设备UDID> <开发团队ID>` 检查大模型，使用 `SOAK_KIND=mixed ./scripts/test-ipad-soak.sh <设备UDID> <开发团队ID> 1800` 检查混合长稳。记录同一修订、失败步骤与未验项，报告去除设备标识和签名材料。
