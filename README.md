**简体中文** · [English](README.en.md)

# Rad3D

Rad3D 是一款为 iPad 和 Android 平板设计的开源 3D 建模工具。用笔画出轮廓，用手指旋转视角，点按尺寸精确调整模型。

在 iPad 上，你可以从一张草图开始，拉伸成实体、开孔、倒圆，再导出 STEP 文件继续设计，或导出 STL 文件用于 3D 打印。

| 绘制草图与标注尺寸 | 编辑三维模型 | 查看对象与历史 |
| :---: | :---: | :---: |
| ![iPad 草图约束与尺寸](docs/references/device-constraints.png) | ![iPad 三维工作区](docs/references/device-workspace.png) | ![iPad 对象与特征历史](docs/references/device-library.png) |

## 开发进度

**iPad 和 Android 版均在开发中，尚未正式发布。** 上图来自 iPad 真机。

| 平台 | 当前功能 | 从源码构建 |
| --- | --- | --- |
| iPad | 使用 Apple Pencil 绘图，支持草图约束、实体编辑、本地保存与恢复、STEP 导入导出及 STL 导出 | [iPad 指南](https://github.com/RadStudioTeam/Rad3D/blob/3e289e71b168c01c1566c8ca7756f1e07d012f34/docs/05-ipad-plan.md) |
| Android | 模拟器已验证直线草图、视图导航和工程读写，三维编辑尚未接入画布 | [Android 指南](https://github.com/RadStudioTeam/Rad3D/blob/3e289e71b168c01c1566c8ca7756f1e07d012f34/apps/android/README.md) |
| Windows x64 | 桌面开发与测试，支持建模和文件交换 | [Windows 指南](DEVELOPMENT.md#windows-一键构建) |

`main` 分支包含 Windows 开发版本。要构建平板应用，请克隆[移动端开发分支](https://github.com/RadStudioTeam/Rad3D/tree/codex/ipad-pencil-modeling)。

```sh
git clone --branch codex/ipad-pencil-modeling https://github.com/RadStudioTeam/Rad3D.git
cd Rad3D
```

## 参与贡献

- **反馈体验**　欢迎在 [Issues](https://github.com/RadStudioTeam/Rad3D/issues) 分享你想做的模型和遇到的困难。报告问题时请附上设备型号、系统版本和复现步骤。
- **改进文档**　可以从修正翻译、补充构建说明或分享一个简单的建模教程开始。
- **贡献代码**　请先阅读[开发指南](https://github.com/RadStudioTeam/Rad3D/blob/3e289e71b168c01c1566c8ca7756f1e07d012f34/AGENTS.md)。提交 Pull Request 时说明改动内容、测试平台和验证结果。

## 许可证

Rad3D 源码采用 [Mozilla Public License 2.0](LICENSE)，另有声明的部分除外。第三方组件保留各自的许可证。
