# Rad3D 版权、灵感来源与第三方开源声明

本文件对应[官网“版权与致谢”](website/open-source.html#credits)，供仓库读者、贡献者与再分发者核对来源和许可证。完整许可证原文见 [`website/licenses/`](website/licenses/)。

## 1. 版本与平台

- 当前对外版本：**Beta 0.0.1，即将上线**。
- 目标平台：**iPad 与 Android 平板**。本项目不提供任何桌面产品版本、安装包或下载入口。
- 仓库 `docs/`、`docs/reports/`、`DEVELOPMENT.md` 中出现的桌面工程记录，仅作为内部开发验证的历史归档，不是产品版本、发布说明或支持承诺。

## 2. 灵感来源与独立声明

Rad3D 的触控建模产品方向受到 **[Shapr3D](https://www.shapr3d.com/)** 的启发，尤其是它在 iPad 上组织草图、选择、约束与推拉的整体思路。

- Rad3D 的界面、图标、文案、交互实现与源代码均为独立开发或使用已声明许可的第三方开源组件实现。
- Rad3D 与 Shapr3D 的权利人之间**不存在隶属、合作、赞助或背书关系**。
- Shapr3D 是其各自权利人的商标或注册商标；官网与文档中对它的提及仅用于说明灵感来源，不代表认可或推荐。
- 仓库中的同类产品研究与功能对照只用于理解通用建模任务与行业交互，不代表复制或分发其软件、界面素材或专有代码。

所有第三方名称、标志、产品名和服务名均为其各自权利人的商标或注册商标。

## 3. 项目版权与主要许可证

除另有声明外，Rad3D 自有源代码采用 **Mozilla Public License 2.0（MPL-2.0）** 发布，见 [LICENSE](LICENSE) 与 [NOTICE](NOTICE)。源码文件附带 MPL-2.0 Exhibit A 声明。

- **项目版权：** © 2026 RadStudioTeam。
- **模型与工程：** 用户使用 Rad3D 创作的模型、工程文件及其设计成果归创作者所有。
- **品牌资产：** Rad3D 标志与名称的使用约定见 [docs/brand/README.md](docs/brand/README.md)；商标权利不因源代码开源而转移。

MPL-2.0 是文件级开源许可证：修改受 MPL 许可的文件并分发时，应按许可证要求提供相应源码。独立编写且不含 MPL 代码的新文件可以采用其他许可；商业模块应通过明确接口调用共享功能并保留各自声明。

## 4. 技术栈

| 范围 | 使用的技术与工具 |
| --- | --- |
| 共享内核 | C++20、CMake、Open CASCADE Technology 8.0.2、RapidJSON 1.1.0 |
| iPad 客户端 | Swift、SwiftUI、UIKit、Metal、Objective-C++ |
| Android 客户端 | Kotlin、Jetpack Compose、Android NDK、JNI |
| 官网 | HTML、CSS、原生 JavaScript、esbuild 0.28.2、Morphicons 2.0.2、Lucide 1.96.0 |
| 构建与验证工具 | CMake、CTest、Gradle 8.9、Gmsh 4.15.2、Bambu Studio（用于独立回读与切片验证） |

## 5. 使用的开源组件与版权声明

| 组件 | 版本 | 用途 / 引入位置 | 许可证 | 版权声明（原文） | 许可证全文 |
| --- | --- | --- | --- | --- | --- |
| [Open CASCADE Technology（OCCT）](https://github.com/Open-Cascade-SAS/OCCT) | 8.0.2 | 共享几何内核，由 iPad 与 Android 客户端链接 | GNU LGPL 2.1 + Open CASCADE Exception 1.0 | `Copyright (c) Open CASCADE SAS` | [occt-license.md](website/licenses/occt-license.md) |
| [RapidJSON](https://github.com/Tencent/rapidjson) | 1.1.0 | 工程与文件格式的 JSON 处理 | MIT（随附第三方组件另有说明） | `Copyright (C) 2015 THL A29 Limited, a Tencent company, and Milo Yip. All rights reserved.` | [rapidjson.txt](website/licenses/rapidjson.txt) |
| [zlib](https://zlib.net/) | SDK / NDK 提供的实现 | `.rad3d` 工程归档读写 | zlib License | `Copyright (C) 1995-2022 Jean-loup Gailly and Mark Adler` | [zlib.txt](website/licenses/zlib.txt) |
| [LLVM libc++](https://github.com/llvm/llvm-project) | Android NDK 27 | Android APK 随附的 `libc++_shared.so` | Apache 2.0 with LLVM Exceptions | LLVM Project and contributors | [licenses/llvm-libc++.txt](licenses/llvm-libc++.txt) |
| [Morphicons](https://www.morphicons.com/) | 2.0.2 | 官网 SVG 图标渲染与路径变形，打包进 `website/assets/js/site.js` | MIT | `Copyright (c) 2026 Guillermo` | [morphicons.txt](website/licenses/morphicons.txt) |
| [Lucide](https://lucide.dev/) | 1.96.0 | 官网图标数据，经 Morphicons 渲染 | ISC；部分 Feather 衍生图标为 MIT | `Copyright (c) 2026 Lucide Icons and Contributors`；Feather 部分 `Copyright (c) 2013-present Cole Bemis` | [lucide.txt](website/licenses/lucide.txt) |
| [esbuild](https://esbuild.github.io/) | 0.28.2 | 构建工具，仅用于打包官网脚本，不进入运行时依赖 | MIT | `Copyright (c) 2020 Evan Wallace` | [esbuild.txt](website/licenses/esbuild.txt) |

### 其中几项需要特别留意的义务

- **OCCT（LGPL-2.1 + OCCT Exception 1.0）**：发布包含 OCCT 的可执行文件前，必须逐项履行通知、源码获取方式、可重建方式及随附许可证等义务，并保留其附加例外条款。静态链接时尤其需要复核。详见 [OCCT 许可证原文](website/licenses/occt-license.md)。
- **RapidJSON（MIT）**：其许可证文件同时包含随附第三方组件声明，再分发时应保留其许可证文件与版权声明，见 [rapidjson.txt](website/licenses/rapidjson.txt)。
- **zlib**：再分发时应保留版权与许可声明，见 [zlib.txt](website/licenses/zlib.txt)。产品文档中的致谢受欢迎，但不是强制条件。
- **LLVM libc++**：Android 发布包分发 `libc++_shared.so` 时，应随附 Apache 2.0 with LLVM Exceptions 声明，见 [licenses/llvm-libc++.txt](licenses/llvm-libc++.txt)。

官方网站与本文档引用的其他构建、验证工具（CMake、CTest、Gradle、Gmsh、Bambu Studio 等）不随核心产品分发，各自归其项目与贡献者所有，具体条款以各自项目为准。提及这些工具仅用于说明实际开发与验证流程，不表示其开发者与 Rad3D 存在合作或背书关系。

## 6. 维护要求

1. 新增或升级第三方依赖时，核对实际版本、许可证原文、版权行与再分发义务，再更新本文件、[官网版权与致谢](website/open-source.html#credits)及 [`website/licenses/`](website/licenses/)。
2. 不要用根目录的 `LICENSE` 代替逐项第三方检查。
3. 保留第三方组件原有版权、许可证与免责声明，不将第三方代码或商标声称为 RadStudioTeam 原创。
4. 如果调整灵感来源表述，继续明确独立开发及无隶属、合作或背书关系。
