**简体中文** · [English](README.en.md)

# Rad3D

[![Version Beta 0.0.1 即将上线](https://img.shields.io/badge/version-Beta%200.0.1%20%E5%8D%B3%E5%B0%86%E4%B8%8A%E7%BA%BF-234DE4)](CHANGELOG.md) [![License MPL-2.0](https://img.shields.io/badge/License-MPL--2.0-2364AA)](LICENSE)

**自由设计，精确创造。** Rad3D 是一款面向 **iPad 与 Android 平板**的开源三维建模软件。**社区版核心建模永久免费，允许商业使用。**

用笔画出轮廓，用手指转动模型，点一下尺寸就能修改设计。Rad3D 希望让初学者做出第一件能打印的作品，让工程师在现场调整零件，也让创意工作者随手把构思变成可以拿在手里的原型。

> **版本状态：Beta 0.0.1，即将上线。** 下载入口尚未开放；官网、版本范围与待完成验证以 [官网开发进度](website/roadmap.html)、[STATUS.md](STATUS.md) 和 [CHANGELOG.md](CHANGELOG.md) 为准。产品仅面向 iPad 与 Android 平板，不提供桌面产品版本。

| 绘制草图与标注尺寸 | 编辑三维模型 | 查看对象与历史 |
| :---: | :---: | :---: |
| ![iPad 草图约束与尺寸](docs/references/device-constraints.png) | ![iPad 三维工作区](docs/references/device-workspace.png) | ![iPad 对象与特征历史](docs/references/device-library.png) |

## 官网

官网源码位于 [website/](website/)，包含首页、产品能力、开发进度与开源社区 4 个中文页面。站点为纯静态页面，运行时不依赖 Node.js 或外部字体、脚本请求。

```sh
python3 -m http.server 4173 --directory website
# 打开 http://127.0.0.1:4173/
```

详细页面说明、构建步骤与内容口径见 [website/README.md](website/README.md)。

## 产品范围与开发状态

| 平台 | 当前范围 | 状态 |
| --- | --- | --- |
| iPad | 草图、尺寸与约束、拉伸/切除/圆角/倒角/抽壳、推拉与布尔、本地保存与恢复、STEP 导入导出、STL 导出 | 功能最完整；真机自动检查通过，仍待真人持笔、系统文件选择器与完整人工验收 |
| Android | 共享内核与 C ABI、模拟器上的直线草图、导航与工程读写 | 仍是开发原型；多选、圆弧、三维编辑 UI、实体触笔与真机验证待完成 |

两个平台共用 C++ 几何与交互逻辑，通过 C ABI 调用。完整功能说明见[产品能力](website/features.html)；已验证范围和仍待完成事项见[开发进度](website/roadmap.html)与 [STATUS.md](STATUS.md)。仓库中历史内部开发验证记录仅用于工程溯源，不构成产品版本或支持承诺。

## 灵感、技术栈与开源致谢

Rad3D 的触控建模产品方向受到 **[Shapr3D](https://www.shapr3d.com/)** 的启发；界面、图标、文案和代码均为独立实现。Rad3D 与 Shapr3D 不存在隶属、合作、赞助或背书关系。

| 范围 | 使用的技术 |
| --- | --- |
| 共享内核 | C++20、CMake、Open CASCADE Technology 8.0.2、RapidJSON 1.1.0 |
| iPad | Swift、SwiftUI、UIKit、Metal、Objective-C++ |
| Android | Kotlin、Jetpack Compose、Android NDK、JNI |
| 官网 | HTML、CSS、原生 JavaScript、esbuild 0.28.2、Morphicons 2.0.2、Lucide 1.96.0 |
| 构建与验证 | CMake、CTest、Gradle 8.9、Gmsh 4.15.2、Bambu Studio |

| 开源组件 | 用途 | 许可证与版权 |
| --- | --- | --- |
| [Open CASCADE Technology 8.0.2](https://github.com/Open-Cascade-SAS/OCCT) | 几何内核 | LGPL-2.1，附 OCCT Exception 1.0；© Open CASCADE SAS |
| [RapidJSON 1.1.0](https://github.com/Tencent/rapidjson) | 工程序列化 | MIT；© 2015 THL A29 Limited, a Tencent company, and Milo Yip |
| [Morphicons 2.0.2](https://www.morphicons.com/) | 官网 SVG 图标渲染与变形 | MIT；© 2026 Guillermo |
| [Lucide 1.96.0](https://lucide.dev/) | 官网图标数据 | ISC；部分 Feather 衍生图标为 MIT；© Lucide Icons and Contributors / Cole Bemis |
| [esbuild 0.28.2](https://esbuild.github.io/) | 官网脚本构建 | MIT；© 2020 Evan Wallace |

逐项版权声明、再分发注意事项与许可证原文索引见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)、[website/licenses/](website/licenses/) 和[官网版权与致谢](website/open-source.html)。所有第三方名称、标志与产品名均为其各自权利人的商标或注册商标。

## 参与贡献

- **分享使用场景**　在 [Issues](https://github.com/RadStudioTeam/Rad3D/issues) 告诉我们你想做什么、使用哪款平板，以及哪一步最费力。
- **报告问题**　附上系统版本、输入方式、最短复现步骤、预期和实际结果。请用简单样件复现，避免上传私人工程、设备标识或原始笔迹。
- **贡献代码或文档**　先读[开发指南](DEVELOPMENT.md)与[技术架构](docs/02-architecture.md)。提交 Pull Request 时说明改动内容、验证过的平台和仍待测试的部分。

社区交流方式（QQ 频道、企业微信群、Telegram 群组）与 GitHub 入口见[开源与社区](website/open-source.html)。

## 品牌与许可证

- Rad3D 标志、名称与使用约定见 [docs/brand/README.md](docs/brand/README.md)。品牌资产位于 [docs/brand/Rad3D/](docs/brand/Rad3D/)。
- 除另有声明外，Rad3D 自有源码采用 [Mozilla Public License 2.0](LICENSE)；第三方组件保留各自的许可证，详见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
- 免费范围、未来商业化方向与停止付费后的工程保障见[项目愿景与免费承诺](docs/vision.md)。
- 使用 Rad3D 创作的模型与工程文件归创作者所有。

[产品需求](docs/01-product.md) · [技术架构](docs/02-architecture.md) · [当前状态](STATUS.md) · [更新日志](CHANGELOG.md) · [版权与第三方声明](THIRD_PARTY_NOTICES.md) · [官网源码](website/README.md)
