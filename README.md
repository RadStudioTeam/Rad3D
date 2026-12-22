**简体中文** · [English](README.en.md)

# Rad3D

**自由设计，精确创造。** · Design freely. Create precisely.

[![License MPL-2.0](https://img.shields.io/badge/License-MPL--2.0-2364AA)](LICENSE) [项目愿景与免费承诺](docs/vision.md) · [商业化规划](docs/vision.md#收费项目如何划分)

Rad3D 是一款面向 iPad 和 Android 平板的开源 3D 建模软件。**社区版核心建模永久免费，允许商业使用。**

用笔画出轮廓，用手指转动模型，点一下尺寸就能修改设计。Rad3D 希望让初学者做出第一件可打印的作品，让工程师在现场调整零件，也让创意工作者随手把构思变成可以拿在手里的原型。

[看建模示例](#从四条线开始) · [查看开发进度](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/STATUS.md) · [从源码构建](#从源码构建) · [参与项目](#参与项目)

![Rad3D iPad 真机工作区，三维实体上叠加了可见草图](docs/references/device-workspace.png)

> **开发中，iPad 和 Android 均未发布。** 目前 iPad 的建模功能最完整，绘图需要 Apple Pencil。Android 仍处于直线草图原型阶段。Windows 1.0.0 是桌面开发基线。

## 我们想做怎样的建模工具

我们希望把常用的设计工作留在平板上。首版聚焦单人、离线、以毫米为单位的零件设计。目标是无需注册，核心建模和高质量导出免费，工程文件由你自己保存、备份和迁移。

| 如果你是 | 可以从这样的设计开始 |
| --- | --- |
| 初学者 | 画一块钥匙牌，拉出厚度，打一个挂孔。改一改圆角半径，看看边缘怎样变化。 |
| 工程师 | 按实测尺寸画转接板，用约束保持两条边平行，核对孔径和板厚，再导出 STEP 交给桌面 CAD。 |
| 创意工作者 | 为桌面小物设计外壳，复制几个版本，尝试不同的比例和圆角，选一个导出 STL 打样。 |

## 哪些功能永久免费？

从空白草图到打印文件，社区版保留完整的本地工作流。你可以离线绘图、修改尺寸、编辑实体、保存任意数量的本地工程，并导出高精度 STEP 和 STL。我们不会为促销降低导出精度、添加水印或限制撤销次数。

未来计划提供可买断的专业工具、可选的云同步订阅和团队服务。比如，手工设计并导出一个齿轮始终免费，自动生成一系列规格的齿轮可以作为付费扩展。上述付费项目尚未推出。详见[免费范围与停止付费后的工程保障](docs/vision.md)。

## 从四条线开始

以一块 **80 × 50 × 6 mm** 的圆角板为例。它从空白草图画起，你可以把长宽、孔径和厚度换成自己的尺寸。

1. **画轮廓**　在 XY 平面用 Apple Pencil 画四条首尾相接的直线。点按尺寸标签，把长和宽设为 80 mm 和 50 mm。
2. **拉出厚度**　选中闭合轮廓，拉伸 6 mm。用单指旋转模型，双指平移或缩放。
3. **开孔和倒圆**　在顶面中心画一个半径 5 mm 的圆，贯穿切除。选中四条竖直外边，添加半径 3 mm 的圆角。
4. **检查并导出**　测量板厚和孔径，保存为 `.rad3d` 工程。要继续在其他 CAD 中编辑实体，导出 STEP。要送入切片软件，导出 STL。

| 在草图上调整尺寸和约束 | 在对象面板中查看模型和历史 |
| --- | --- |
| ![iPad 真机草图约束界面](docs/references/device-constraints.png) | ![iPad 真机对象与历史面板](docs/references/device-library.png) |

这条流程已通过 [iPad 模拟器和真机自动测试](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/reports/ipad-general-modeling-a.md)。导出的文件也分别由 [Bambu Studio 切片](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/reports/ipad-independent-readback.md) 和 [Gmsh 回读](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/reports/ipad-independent-step.md)。实际持笔体验、复杂装配导入和长时间混合操作仍待验证。

## 从源码构建

桌面开发基线在 `main`。构建 iPad 或 Android 应用，请使用[移动端开发分支](https://github.com/RadStudioTeam/Rad3D/tree/codex/ipad-pencil-modeling)。下方移动端文档对应已验证的源码版本。

| 平台 | 当前能验证的内容 | 开发入口 |
| --- | --- | --- |
| iPad | 草图、尺寸约束、实体编辑、本地保存与恢复、STEP 导入导出、STL 导出 | [构建与真机自检](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/05-ipad-plan.md) |
| Android | 模拟器上的直线草图、导航与工程读写。多选、圆弧和三维编辑尚未接入画布 | [构建与模拟器自检](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/apps/android/README.md) |
| Windows x64 | 桌面建模、文件交换与内核回归测试 | [操作手册与构建命令](DEVELOPMENT.md#windows-一键构建) |

iPad 和 Android 共用 C++ 几何与交互逻辑，通过 C ABI 调用。iPad 和 Android 已在[共享接口层验证工程互读](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/reports/m4-shared-picking-interop.md)，完整的跨端界面操作仍待验收。

## 参与项目

- **分享使用场景**　在 [Issues](https://github.com/RadStudioTeam/Rad3D/issues) 告诉我们你想做什么、使用哪款平板，以及哪一步最费力。
- **报告问题**　附上系统版本、输入方式、最短复现步骤、预期和实际结果。请用简单样件复现，避免上传私人工程、设备标识或原始笔迹。
- **贡献代码或文档**　先读[开发入口](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/AGENTS.md)和[技术架构](docs/02-architecture.md)。修改触控、拾取或草图前，请阅读[跨平台交互规则](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/06-interaction-rules.md)。提交 PR 时说明验证过的平台和仍待测试的部分。

## 开源许可

除另有声明外，Rad3D 自有源码采用 [Mozilla Public License 2.0](LICENSE)。欢迎使用、修改和商业分发。分发时请遵守 MPL 对受许可文件的源码提供要求。第三方组件沿用各自的许可。

使用 Rad3D 创作的模型可以自行保留、分享或用于商业项目。

[开发计划](docs/04-development-plan.md#移动端交付与长期发展) · [产品需求](docs/01-product.md) · [移动端交付计划](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/07-mobile-delivery-plan.md) · [开发与操作指南](DEVELOPMENT.md) · [更新日志](CHANGELOG.md)
