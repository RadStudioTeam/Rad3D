# Rad3D 当前状态更正（2026-12-21）

本仓库当前只有 **Windows x64 开发验证程序**，**不是移动端 Rad3D 应用**。

产品需求（[docs/01-product.md](docs/01-product.md)）明确：

- 目标平台是 **Android 平板与 iPad**；Windows 仅用于开发验证（[:7](docs/01-product.md#L7)、[:19](docs/01-product.md#L19)）。
- **0.1 技术原型要求真机**完成安装板建模与导出（[:15](docs/01-product.md#L15)）；**0.5 MVP 要求双端 P0**（[:16](docs/01-product.md#L16)）；**1.0 在双端质量验收之后**（[:17](docs/01-product.md#L17)）。
- 技术架构为 Android Compose + JNI、iPad SwiftUI/UIKit + Objective-C++、共享 C ABI / ARM64 内核（[docs/02-architecture.md](docs/02-architecture.md)）。

因此：

1. 仓库中的 Windows 程序（`apps/windows`、`dist/Rad3D-1.0.0-windows-x64.zip` 等）**不能算作 Rad3D 1.0**，也不能算 0.1 移动原型；它是 Windows 开发验证基线。
2. 此前把 Windows 构建标为 `1.0.0` 并标记目标完成的结论**已撤回**；`docs/releases/1.0.0.md`、`CHANGELOG.md` 与 S9 报告中的“1.0.0 发布”仅保留为 Windows 开发基线记录，不再作为产品版本声明。
3. 当前仓库**没有** Android/iPad 应用、APK/IPA、JNI/Objective-C++ 桥接、ARM64 移动内核或真机验证记录。
4. 本机环境现状：Flutter 3.50.1 已安装，但 Android SDK/JDK/NDK 缺失；无 macOS/Xcode，无法在 Windows 上构建或验证 iPad。

下一步应按文档先补齐移动端：Android 平板工具链/设备 → C ABI/ARM64 内核与 Android 原生界面 → 0.1 真机原型 → P0/0.5；iPad 需要 macOS + Xcode + 设备。详见 [README](README.md)。
