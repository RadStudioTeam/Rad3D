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

## 真机调试

保存当前工作后再运行。先用 `./scripts/build-ipad.sh iphoneos` 生成设备工程，Xcode 登录开发账号，连接、配对并解锁启用开发者模式的 iPad。运行 `./scripts/test-ipad-device.sh <设备UDID> <开发团队ID>`。脚本允许 Xcode 注册设备并自动签名，安装 Debug 版，重启应用执行内核、Metal 拾取、工程重开与 UI-flow 三组测试。首次如需信任，在 iPad 设置中核对自己的开发者身份后再运行。

测试由 RAD3D_DEVICE_TEST 编译开关启用。每次运行使用独立的 Projects/.tests 子目录，报告复制到 build/ipad-device 下。成功后应用回到正常启动状态。测试覆盖 OCCT、Metal 拾取、恢复、工程重开、导出回读，以及独立草图的约束/尺寸/复制/重命名/显隐/删除/重建撤销。物理笔触、掌触、文件选择器和交付取消需要单独操作。

## 复验与交接

- 建模从空白工程开始。按 [A 样件](../reports/ipad-general-modeling-a.md) 核对草图、拉伸、贯穿和圆角。旧板件仅限兼容与自动夹具。
- 用 `./scripts/test-ipad-routing.sh` 检查文件路由，保留系统提供者的人工验证。按[审查规则](../engineering/review.md)区分模拟器、真机自动和真人持笔。
- 设备脚本会安装开发版并重启应用。先保存工程并确认设备可用。使用 `./scripts/test-ipad-frame-large.sh <设备UDID> <开发团队ID>` 检查大模型，使用 `SOAK_KIND=mixed ./scripts/test-ipad-soak.sh <设备UDID> <开发团队ID> 1800` 检查混合长稳。记录同一修订、失败步骤与未验项，报告去除设备标识和签名材料。
