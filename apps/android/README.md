# Rad3D

最小 Android 15 arm64 交互验证客户端：原生 `SketchView` 画布 + JNI 批次 + 共享 C++20 `rad3d_interaction` + 现有 `rad3d_core`/OCCT 的 C ABI。完整范围、实测和未验证项见 [M2 报告](../../docs/reports/m2-android.md)。M3 在 APK 的原生库中加入共享选择/测量/motion/edit/recognition/slot C ABI 探针并全部通过；M4 增加共享 3D 选择/面推拉探针 `PASS m4 solid3d=1`，并通过 `mode=interop` 的 C ABI 路径与 iPad 验证 `.rad3d` 新建、板件编辑、回存与互读。**Android 画布已有「切换草图」按钮，可在默认可编辑直线草图与被特征引用的只读矩形草图之间循环并显示只读原因；仍没有多草图列表、多选、弧/笔迹/数值/三维编辑**，这些 Android 验证是原生探针/文件测试而非 UI 操作，见 [M3 完成报告](../../docs/reports/m3-shared-interaction.md)、[M4 报告](../../docs/reports/m4-shared-picking-interop.md) 与 [切换草图记录](../../docs/reports/android-sketch-switch.md)。

## 画布开发入口

在 [Java 包](app/src/main/java/org/rad3d/android) 内，SketchView 负责视图生命周期，SketchInput 将触笔或鼠标事件及历史样本按时间送入 SketchSession，SketchProjection 在逻辑坐标和像素间转换。会话固定起始修订、草图及投影，调用 NativeEngine 完成预览与提交。SketchRenderer 仅读取显示状态。调整尺寸、后台切换、换草图、第二触点和取消均结束拖动。几何与吸附规则留在共享层。

修改后从仓库根目录运行 `./scripts/build-android.sh app` 和 `./scripts/test-android.sh`。SketchProbe 经真实 View 检查历史批次、取消、换触点、变换失效、单次提交与只读切换，核对 `build/android/m2-ui.png` 和 ui-report.txt。原生文件与共享算法探针见 SelfTest。失败时保留报告，并检查脚本使用的测试设备、APK 版本和日志。

## 前置

本案在 macOS arm64 上验证。需要 JDK 17。下列路径可由环境变量覆盖：

- `ANDROID_HOME`：本机为 `/opt/homebrew/share/android-commandlinetools`（Homebrew `android-commandlinetools` 的默认位置）
- `ANDROID_NDK_HOME`：本机为 `$ANDROID_HOME/ndk/27.0.12077973`
- `RAPIDJSON_INCLUDE_DIR`：本机为 `/opt/homebrew/include`
- `JAVA_HOME`：默认 `/opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home`
- 构建脚本默认使用 `.deps/gradle/gradle-8.9/bin/gradle`，否则使用项目 `./gradlew`。

本机已安装的 SDK 包：`platform-tools`、`platforms;android-35`、`build-tools;35.0.0`、`cmake;3.31.6`、`ndk;27.0.12077973`、`emulator`、`system-images;android-35;google_apis;arm64-v8a`。
顶层 CMake 要求 ≥ 3.25；Gradle 指定 SDK CMake 3.31.6，不使用默认 3.22.1。

```sh
export JAVA_HOME=/opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home
export ANDROID_HOME=/opt/homebrew/share/android-commandlinetools
export ANDROID_SDK_ROOT="$ANDROID_HOME"
export ANDROID_NDK_HOME="$ANDROID_HOME/ndk/27.0.12077973"
export RAPIDJSON_INCLUDE_DIR=/opt/homebrew/include

# 仅首次需要；会下载 SDK 组件并接受许可。
yes | sdkmanager --licenses
sdkmanager --install "platform-tools" "platforms;android-35" "build-tools;35.0.0" \
  "cmake;3.31.6" "ndk;27.0.12077973" "emulator" "system-images;android-35;google_apis;arm64-v8a"
avdmanager create avd -n rad3d-m2-api35 \
  -k "system-images;android-35;google_apis;arm64-v8a" -d medium_tablet
```

Gradle 8.9（SHA-256 `d725d707bfabd4dfdc958c624003b3c80accc03f7037b5122c4b1d0ef15cecab`）可解压到 `.deps/gradle/gradle-8.9`；也可以直接运行 `./gradlew`（首次会下载同一版本）。.deps、build、.gradle、.cxx 均不入库。

## 构建与验证

```sh
./scripts/build-android.sh interaction   # 同一顶层 CMake 目标，无 OCCT，可单独验证共享库
./scripts/build-android.sh occt          # 固定 OCCT 8.0.2 源码，Android arm64 静态库
./scripts/build-android.sh app           # 顶层 CMake + JNI；Gradle assembleDebug
./scripts/test-android.sh                # 无设备时冷启动 rad3d-m2-api35，完成后关闭模拟器
```

主要输出（均被 `.gitignore` 忽略）：`build/android-interaction/librad3d_interaction.a`、`build/occt-android-arm64`、`build/android/Rad3D-debug.apk`、`build/android/m2-report.txt`、`build/android/ui-report.txt`、`build/android/m2-ui.png`。

`test-android.sh` 也可在已运行的设备/模拟器上运行；`ANDROID_SERIAL` 可指定目标。它会用仅 Debug 可用的 `run-as` 读取报告，并在模拟器上关闭动画以稳定启动。它不会修改非模拟器设备的全局动画设置。

## 应用内入口

- 正常启动：显示两条线，选中第一条边；触笔或鼠标拖动端点，抬起提交；`撤销`、`切换草图`、`重置`、`保存并重开` 四个按钮。`切换草图` 循环当前可见草图；被特征引用的矩形显示为只读并给出原因，不会写入。`mode=ui-cycle` 探针输出 `PASS ui-sketch-cycle start=1 mid=2 back=1 midReadOnly=1 reason=...`。
- 调试自检：`adb shell am start -W -n org.rad3d.android/.MainActivity --es mode verify` 写 `files/m2-report.txt` 后结束；现在包含 `PASS m3 selection=1 measure=1` 与 `PASS m3 motion=1 edit=1 recognition=1 slot=1`（共享 C ABI 原生探针，不是 Android UI 选择/编辑）。
- M4 互读：仓库根目录的 `./scripts/test-interop.sh` 自动在 iPad 模拟器和 Android 设备/AVD 间传输 `.rad3d`，通过 `am start ... --es mode interop --ei action <0|1|2|3>`（create/edit/verify/resave）运行同一 C API；结果写 `files/interop-report.txt`。这是 C ABI 文件级互读，不是用户 UI 的导入/导出；自由建模文件在 Android 仅验证/回存。
- 合成 UI 探针：`adb shell am start -W -n org.rad3d.android/.MainActivity --es mode ui` 通过 `SketchView.dispatchTouchEvent` 注入带一个历史样本的 `TOOL_TYPE_STYLUS` MotionEvent，写 `files/ui-report.txt`。这是适配器的模拟验证，不是 Android 实体笔设备验证。

当前范围是 M2 模拟器最小画布 + M3/M4 共享 C ABI 探针与文件级互读；实体 Android 触笔设备、真实硬件延迟、Android 全工具 UI 和产品级移动验收仍是后续工作。
