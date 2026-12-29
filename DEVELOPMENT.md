# Rad3D 开发指南

[English quickstart](docs/engineering/quickstart.en.md) · [文档中心](docs/README.md) · [当前进度与下一步](docs/engineering/plan.md) · [贡献约定](CONTRIBUTING.md) · [Agent 规则](AGENTS.md)

从仓库根目录执行。当前长期开发分支为 `develop`。第一次贡献推荐先跑不依赖移动 SDK 的共享交互测试。产品支持范围与发布状态见 [STATUS](STATUS.md)；工程重构各批验收、E7 交接与未解除阻塞以[执行计划](docs/engineering/plan.md)为准。CMake 版本号及历史 Windows 版本不代表移动产品版本。

涉及建模事务时，先核对[现有工程入口](docs/engineering/structure.md)和 [P3 事务设计](docs/decisions/0004-modeling-transactions.md)。按[执行计划](docs/engineering/plan.md)核对范围。主机构建后执行 `ctest --test-dir build/docs-host -R "^geometry.transactions$" --no-tests=error --output-on-failure`，再执行 `bash scripts/test-transaction-delivery.sh build/docs-host`，后一步需要 Gmsh 和前一步的导出物。接入客户端前先读[分流例外和会话生命周期](docs/reports/arch-p3-transactions.md#p37-适配与-p4-接手)。

## 1. 最小可运行路径

需要 Git、CMake ≥ 3.25、C++20 编译器、构建工具、RapidJSON 头文件及 Python 3。Ubuntu 可安装 `cmake build-essential clang python3 rapidjson-dev`，macOS 需 Xcode 命令行工具及 Homebrew 的 `cmake rapidjson`。从自己的克隆或分支开始，先检查 `git status --short`，保留已有改动。

```sh
cmake -S . -B build/docs-quickstart -DRAD3D_INTERACTION_ONLY=ON -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build/docs-quickstart --parallel 4
ctest --test-dir build/docs-quickstart --output-on-failure --no-tests=error
```

基线为 7 个 interaction 测试。想跟踪一次真实改动，可从[选择测试](tests/interaction/interaction_selection.cpp)到[公开接口](core/include/rad3d/selection.h)和[实现](core/src/interaction/selection.cpp)，再到 [Swift 适配](apps/ipad/Rad3D/Adapters/Interaction/SharedSelection.swift)。先增加一个能复现问题的断言，再改共享规则，重新构建并用 `ctest --test-dir build/docs-quickstart -R '^interaction[.]selection$' --output-on-failure --no-tests=error` 缩小反馈范围。提交前按[验收矩阵](docs/engineering/review.md)补全相关平台测试。

## 2. 完整主机内核

修改文档、几何、文件或导出时，在 Apple Silicon Mac 上准备 OCCT **8.0.2**、RapidJSON 和 zlib。以下命令与 [CI](.github/workflows/ci.yml) 一致，从 iPad 使用的同一份源码校验并编译主机内核。首次运行需要下载依赖。若已有匹配版本，可跳过第一步并替换 OpenCASCADE_DIR。

```sh
./scripts/build-ipad.sh macos-kernel
cmake -S . -B build/docs-host -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$(brew --prefix)" \
  -DOpenCASCADE_DIR="$PWD/build/occt-macos" \
  -DRAPIDJSON_INCLUDE_DIR="$(brew --prefix rapidjson)/include"
cmake --build build/docs-host --parallel 4
ctest --test-dir build/docs-host --output-on-failure --no-tests=error
```

用 `ctest --test-dir build/docs-host -N` 查看注册项。仅编译一个目标不能证明完整套件已更新。新用例在 [cmake/Tests.cmake](cmake/Tests.cmake) 注册；根 [CMakeLists.txt](CMakeLists.txt) 只装配各模块。

### 工程读写与测试样件

当前内核仅接受 [schema 23 与引用版本 1](docs/decisions/0003-persistent-references.md#p2-6-format)。请先复制测试数据到独立临时目录。用 [C 接口](core/include/rad3d/c_api.h) 打开或恢复时，成功后才替换活动会话，释放旧会话。失败时检查 `rad3d_last_error()` 并保留当前编辑。普通保存、独立副本、诊断副本和检查点不能混用。恢复时仅将可信原档传给 `rad3d_open_checkpoint`，传空路径指针取得未绑定会话。授权另存独立副本才能切换身份。

```sh
fixtures=$(mktemp -d)
build/docs-host/rad3d_dependencies_test --generate-fixtures "$fixtures"
ctest --test-dir build/docs-host -R 'geometry\.(dependencies|topology_readback|features_io|projects|recovery|beta_storage)$' --output-on-failure --no-tests=error
```

生成器只写入指定目录，CTest 使用仓库中已核准的样件。核对体积、约束、输入来源和故障原因后再更新[当前样件](tests/fixtures/v23/)与[诊断样件](tests/fixtures/arch-p1.1-broken.rad3d)，不要复制锁和备份。旧版 v1–v6 原件只验证拒绝并保留原始字节。完整回归另跑上面的全套测试及双端互读。

## 3. 平板开发

**iPad** 需要完整 Xcode、可用的 iPad 模拟器和 RapidJSON。首次构建需下载并编译依赖。先启动测试专用模拟器。构建和自检使用默认 Release 路径，避免复用含私人项目的设备。

```sh
RAPIDJSON_INCLUDE_DIR="$(brew --prefix rapidjson)/include" ./scripts/build-ipad.sh iphonesimulator
./scripts/test-ipad.sh
```

多台模拟器时传入选定模拟器 ID。打开生成的 `build/iphonesimulator/Rad3D.xcodeproj`，选 Rad3D。UI_PREVIEW 不包含真实内核。通常从首页新建，进入空白三维工作区，选择草图与平面后再绘制。手势、计算器与空白行为遵守[交互规范](docs/06-interaction-rules.md)。真机会重装应用，先备份，按[iPad 计划](docs/guides/ipad.md)操作。

**Android** 按[平台指南](apps/android/README.md)准备 JDK 17、SDK、NDK、Gradle 和 arm64 AVD。执行 `./scripts/build-android.sh interaction`、`./scripts/build-android.sh occt`、`./scripts/build-android.sh app`、`./scripts/test-android.sh`。互读前准备好 APK 和 iPad 模拟器，执行 `./scripts/test-interop.sh`。当前 Android 画布能力与共享探针覆盖范围见[计划](docs/engineering/plan.md)。

## 4. 常见失败与交接

| 现象 | 先检查 |
|---|---|
| 找不到 rapidjson/document.h | 显式设置 RAPIDJSON_INCLUDE_DIR 为包含 rapidjson 子目录的路径。CMake 用 -D，平台脚本用环境变量 |
| 找不到 OCCT 或架构错误 | OpenCASCADE_DIR 指向含 OpenCASCADEConfig.cmake 的目录。主机、模拟器和真机分开构建 |
| 没有测试或运行旧二进制 | 核对 BUILD_TESTING、构建目录与目标，先构建后运行。配置切换使用新目录 |
| 自检卡住或拿错包 | 核对 Xcode 开发目录、模拟器启动状态、构建配置和运行目标。保留失败阶段日志，勿盲目清空用户数据 |

接任务先看[目录与调用路径](docs/engineering/structure.md)，填写[工作单](docs/templates/task.md)。交付时附实际命令、结果、未验项与回退办法。只有文档变化时按[文档审查](docs/engineering/review.md)检查链接、状态和改动范围。

结构或路径变更后运行 `python3 -B scripts/check-structure.py`；CI 在干净检出中执行同一检查，负向注入只在临时副本中进行。
