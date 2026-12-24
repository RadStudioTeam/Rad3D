**简体中文** · [English](README.en.md)

<h1 align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/brand/Rad3D/Rad3D-horizontal-dark.svg">
    <img src="docs/brand/Rad3D/Rad3D-horizontal-color.svg" alt="Rad3D" width="320">
  </picture>
</h1>

<p align="center"><strong>自由设计，精确创造。</strong><br>面向 iPad 与 Android 平板的开源三维建模工具</p>

<p align="center">
  <a href="CHANGELOG.md"><img alt="版本 Beta 0.0.1 即将上线" src="https://img.shields.io/badge/version-Beta%200.0.1%20%E5%8D%B3%E5%B0%86%E4%B8%8A%E7%BA%BF-234DE4"></a>
  <a href="LICENSE"><img alt="许可证 MPL-2.0" src="https://img.shields.io/badge/license-MPL--2.0-2364AA"></a>
  <a href="#当前进展"><img alt="平台 iPad 与 Android" src="https://img.shields.io/badge/platform-iPad%20%7C%20Android-0C2043"></a>
  <a href="https://github.com/RadStudioTeam/Rad3D/issues"><img alt="欢迎提交 Pull Request" src="https://img.shields.io/badge/PRs-welcome-00A998"></a>
</p>

Rad3D 把常用的零件设计流程留在平板上：用笔绘制轮廓，用手指转动视角，点按尺寸精确修改，再导出 STEP 或 STL 继续设计或打印。**社区版核心建模永久免费，允许商业使用；模型与工程文件归创作者所有。**

> **当前状态：Beta 0.0.1，即将上线。** 公开下载尚未开放。Rad3D 仅面向 iPad 与 Android 平板；产品范围、已验证内容与尚待完成事项见[开发进度](https://3d.radstudio.app/roadmap)、[STATUS.md](STATUS.md) 和 [CHANGELOG.md](CHANGELOG.md)。

| 绘制草图与标注尺寸 | 编辑三维模型 | 查看对象与历史 |
| :---: | :---: | :---: |
| ![iPad 草图约束与尺寸](docs/references/device-constraints.png) | ![iPad 三维工作区](docs/references/device-workspace.png) | ![iPad 对象与特征历史](docs/references/device-library.png) |

**快速导航：** [官网](https://3d.radstudio.app/) · [当前进展](#当前进展) · [从源码开始](#从源码开始) · [参与社区](#参与社区) · [版权与开源致谢](THIRD_PARTY_NOTICES.md)

## 当前进展

| 平台 | 现在能做什么 | 仍需推进 |
| --- | --- | --- |
| iPad | 草图、尺寸与约束、拉伸/切除/圆角/倒角/抽壳、推拉、布尔、本地保存与恢复、STEP 导入导出、STL 导出 | 真人 Apple Pencil 手感、系统文件选择器、完整人工验收 |
| Android | 共享内核与 C ABI、模拟器上的直线草图、导航与工程读写 | 完整交互画布、多选/圆弧/三维编辑 UI、实体触笔与真机验证 |

两个平台共用 C++ 几何与交互逻辑，通过 C ABI 调用。完整功能说明见[产品能力](https://3d.radstudio.app/features)，未完成事项见[开发进度](https://3d.radstudio.app/roadmap)。模拟器结果、真机自动检查与真人持笔验收分别记录、不能互相替代；仓库中的历史开发记录仅用于工程溯源，不属于当前产品版本。

## 从源码开始

`main` 分支承载官网与公开文档。iPad 与 Android 客户端实现、平台构建指南和阶段验证记录目前在[移动开发分支 `codex/ipad-pencil-modeling`](https://github.com/RadStudioTeam/Rad3D/tree/codex/ipad-pencil-modeling)：

```sh
git clone --branch codex/ipad-pencil-modeling https://github.com/RadStudioTeam/Rad3D.git
cd Rad3D
```

| 想做什么 | 从哪里开始 |
| --- | --- |
| 构建或调试 iPad 客户端 | [iPad 构建与开发计划](https://github.com/RadStudioTeam/Rad3D/blob/codex/ipad-pencil-modeling/docs/05-ipad-plan.md) |
| 构建或调试 Android 客户端 | [Android 构建与模拟器自检](https://github.com/RadStudioTeam/Rad3D/blob/codex/ipad-pencil-modeling/apps/android/README.md) |
| 了解共享内核、测试与开发约定 | [开发指南](https://github.com/RadStudioTeam/Rad3D/blob/codex/ipad-pencil-modeling/DEVELOPMENT.md) · [技术架构](docs/02-architecture.md) |
| 修改触控、草图或约束功能 | [跨平台交互与草图开发规则](https://github.com/RadStudioTeam/Rad3D/blob/codex/ipad-pencil-modeling/docs/06-interaction-rules.md) |
| 改进官网 | [官网源码说明](website/README.md) |

官网是无需构建即可部署的中英双语静态站点，可在本地预览：

```sh
python3 -m http.server 4173 --directory website
# 中文 http://127.0.0.1:4173/ · English http://127.0.0.1:4173/en/
```

## 参与社区

Rad3D 仍处于早期阶段，真实使用反馈、文档纠错和可复现问题都很重要。不需要先写代码，你可以从这些方向参与：

- **分享真实场景**　在 [Issues](https://github.com/RadStudioTeam/Rad3D/issues/new) 告诉我们你想做什么模型、使用哪台平板、哪一步最费力。
- **报告可复现问题**　附上设备型号、系统版本、输入方式、复现步骤、预期结果与实际结果；请使用简单样件。
- **改进文档与翻译**　修正中英文术语、补充步骤，或分享一个简明的建模教程。
- **贡献代码**　先读[开发指南](https://github.com/RadStudioTeam/Rad3D/blob/codex/ipad-pencil-modeling/DEVELOPMENT.md)与[技术架构](docs/02-architecture.md)，再从一个清晰、可验证的小改动开始。
- **补足验证证据**　Android 完整画布与真机触笔、iPad 人工持笔和系统文件选择器等，都需要更多实际设备与使用场景。
- **改进官网**　无障碍、响应式布局、文案准确性与可访问性都欢迎贡献，入口见[官网源码说明](website/README.md)。

提交 Pull Request 时，请说明改了什么、为什么这样改、影响哪些平台、实际运行了哪些检查及结果，并明确区分已验证和未验证的部分。一次 PR 尽量聚焦一个主题。请先搜索已有 [Issues](https://github.com/RadStudioTeam/Rad3D/issues)，避免重复；不要在公开 Issue、PR 或群组中上传私人工程、设备标识、签名材料或原始笔迹。

**交流渠道：** [GitHub Issues](https://github.com/RadStudioTeam/Rad3D/issues) · [QQ 频道 rad3dgroup](https://pd.qq.com/s/0k5005fia4?b=5) · [Telegram @RAD3DGROUP](https://t.me/rad3dgroup) · [企业微信群](https://work.weixin.qq.com/gm/3d7c26c04bb66306178bfe063ab42572)。各群二维码也列在[开源与社区页](https://3d.radstudio.app/open-source#join)。

## 灵感、技术栈与许可

Rad3D 的触控建模方向受到 **[Shapr3D](https://www.shapr3d.com/)** 的启发。界面、图标、文案和代码均为独立实现；Rad3D 与 Shapr3D 不存在隶属、合作、赞助或背书关系。Shapr3D 是其权利人的商标。

| 范围 | 使用的技术 |
| --- | --- |
| 共享内核 | C++20、CMake、Open CASCADE Technology 8.0.2、RapidJSON 1.1.0 |
| iPad | Swift、SwiftUI、UIKit、Metal、Objective-C++ |
| Android | Kotlin、Jetpack Compose、Android NDK、JNI |
| 官网 | HTML、CSS、原生 JavaScript、esbuild 0.28.2、Morphicons 2.0.2、Lucide 1.96.0 |

主要开源组件的许可证与版权：

- **Open CASCADE Technology 8.0.2** — 共享几何内核，LGPL-2.1，附 OCCT Exception 1.0；© Open CASCADE SAS。
- **RapidJSON 1.1.0** — 工程序列化，MIT；© 2015 THL A29 Limited, a Tencent company, and Milo Yip。
- **Morphicons 2.0.2** — 官网 SVG 图标渲染与变形，MIT；© 2026 Guillermo。
- **Lucide 1.96.0** — 官网图标数据，ISC；部分 Feather 衍生图标为 MIT；© Lucide Icons and Contributors / Cole Bemis。
- **esbuild 0.28.2** — 官网脚本构建，MIT；© 2020 Evan Wallace。

构建与验证还使用 CMake、CTest、Gradle 8.9、Gmsh 4.15.2 与 Bambu Studio，具体版本与许可见各自项目。逐项版权声明、再分发注意事项和许可证原文见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)、[website/licenses/](website/licenses/) 和[官网版权与致谢](https://3d.radstudio.app/open-source)。所有第三方名称、标志与产品名均为其各自权利人的商标或注册商标。

除另有声明外，Rad3D 自有源代码采用 [Mozilla Public License 2.0](LICENSE)。这是文件级开源许可：修改受 MPL 许可的文件并分发时，请按要求提供对应源码。品牌名称与标志的使用约定见 [docs/brand/README.md](docs/brand/README.md)；使用者用 Rad3D 创作的模型与工程归创作者所有。免费范围、未来商业化方向与停止付费后的工程保障见[项目愿景与免费承诺](docs/vision.md)。

## 品牌与标志

<p align="center">
  <img src="docs/brand/Rad3D/Rad3D-app-navy.png" alt="Rad3D 应用图标" width="96" height="96">
</p>

Rad3D 的横版标志、图形标志、应用图标与配色规范见 [docs/brand/README.md](docs/brand/README.md)；官网使用的品牌文件位于 [website/assets/brand/](website/assets/brand/)。再分发或制作衍生物料时，请保持原配色、比例与间距，不将第三方标志用作 Rad3D 品牌。

**更多资料：** [产品需求](docs/01-product.md) · [技术架构](docs/02-architecture.md) · [当前状态](STATUS.md) · [更新日志](CHANGELOG.md) · [品牌资产](docs/brand/README.md) · [官网源码](website/README.md)
