# Rad3D 当前状态更正（2026-12-21）

Windows x64 为开发验证基线。iPad 已接入 OCCT 并通过模拟器样件自检，真机原型待验收。

产品需求（[docs/01-product.md](docs/01-product.md)）明确：

- 目标平台是 **Android 平板与 iPad**；Windows 仅用于开发验证（[:7](docs/01-product.md#L7)、[:19](docs/01-product.md#L19)）。
- **0.1 技术原型要求真机**完成安装板建模与导出（[:15](docs/01-product.md#L15)）；**0.5 MVP 要求双端 P0**（[:16](docs/01-product.md#L16)）；**1.0 在双端质量验收之后**（[:17](docs/01-product.md#L17)）。
- 技术架构为 Android Compose + JNI、iPad SwiftUI/UIKit + Objective-C++、共享 C ABI / ARM64 内核（[docs/02-architecture.md](docs/02-architecture.md)）。

因此：

1. 仓库中的 Windows 程序（`apps/windows`、`dist/Rad3D-1.0.0-windows-x64.zip` 等）**不能算作 Rad3D 1.0**，也不能算 0.1 移动原型；它是 Windows 开发验证基线。
2. 此前把 Windows 构建标为 `1.0.0` 并标记目标完成的结论**已撤回**；`docs/releases/1.0.0.md`、`CHANGELOG.md` 与 S9 报告中的“1.0.0 发布”仅保留为 Windows 开发基线记录，不再作为产品版本声明。
3. iOS 27.3 SDK 的 iphoneos 和 iphonesimulator 各构建 27 个 arm64 OCCT 8.0.2 静态库，均已链接 Rad3DiPad Release。iPad A16 模拟器从 SwiftUI 经 Objective-C++、C ABI 调用真实内核，连续 10 轮建板、体积校验、撤销和重做通过，结果为 1 个实体、23482.407105255374 mm³。签名 Debug 版在 iPad Air 11 英寸（M4，iPadOS 27.2.1）上通过相同的内核自检、自由建模、恢复副本、重开改参及 STEP/STL 导出回读。Android 待验证。
4. arm64 Mac 搭配 Xcode 27.3、CMake 4.5.2、Homebrew OCCT 8.0.2 和 RapidJSON 1.1.0，CTest 26/26 通过。geometry.mobile 覆盖 10 轮创建、体积、撤销、重做和销毁。Windows 插件及 Win32 文件锁争用测试未在 Mac 执行。

iPad Air M4 上的签名 Debug 版已集成 Apple Pencil 单平面推拉。自动化用已打孔并倒圆的 6 mm 安装板验证向内切除 1 mm 的预览、放弃、向外拉伸 2 mm 并保存。重开后将推拉改为 −1 mm，体积与 5 mm 厚样件一致。Metal 拾取和拖动投影换算通过，尚未用实体笔验证触感。Mac 回归另覆盖六向推拉、无效距离、撤销与重做。

[iPad 自由建模阶段](docs/05-ipad-plan.md) 已接入 Apple Pencil 输入、手指导航、平面草图、预览、实体工具和对象历史。空工程默认进入 XY 草图，「输入」中保留安装板向导。支持本地保存、重开、独立恢复副本和 STEP / STL 导出。模拟器用矩形拉伸、面上圆贯穿和四边圆角生成同体积样件，验证了重开、修改圆角和孔径、撤销及恢复副本读取。自动化通过模型命令驱动，尚未测试物理笔触。完整约束、面关联重建、导入、工程管理和真机性能仍待完成。

模拟器自检通过三步提交、预览丢弃、确认复用、撤销和重做。终止应用后重新打开中文名工程，STEP 与 STL 回读通过。macOS 26 项回归包含 Apple 保存锁争用、同名拒绝和过期保存保护。键盘及手势操作、系统文件选择器交付与取消待复核。

iPad A16 模拟器 Metal 自检已从六向命中不同面，测得板厚 6 mm、孔径 10 mm、圆角切点间距 74 mm，复核了双面间距和孔径截图。同一组 Metal 检查在 M4 真机上通过。真实触控、Apple Pencil、系统文件交付和性能基线仍待验证。
