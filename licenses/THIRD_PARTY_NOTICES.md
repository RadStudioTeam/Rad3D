# Rad3D 第三方组件声明与开源许可

本文件为随发布包与移动端“开源许可”页共同分发的自包含第三方声明。文中的许可全文位于同一 `licenses/` 目录下（移动端许可页内嵌完全相同的原文），不依赖外部仓库目录。

## 1. Open CASCADE Technology (OCCT)

**重要声明（Open CASCADE exception 1.0 要求的醒目提示）**：
本产品包含并使用 **Open CASCADE Technology**（OCCT）软件库提供的几何建模、曲面与实体运算、网格离散化以及 STEP 数据交换功能。

- **版本**：8.0.2
- **版权**：Open CASCADE SAS（上游源码头注另含历史权利声明，如 `Copyright (c) 1991-1999 Matra Datavision` 与 `Copyright (c) 1999-2014 OPEN CASCADE SAS`，各文件版权归其对应权利人所有）。
- **许可证**：GNU Lesser General Public License version 2.1（LGPL-2.1）并附带 **Open CASCADE exception version 1.0**；上游亦说明可另行选择商业许可。
  - LGPL-2.1 全文：`OCCT-LGPL-2.1.txt`（与上游 `LICENSE_LGPL_21.txt` 逐字节一致）。
  - 例外条款全文：`OCCT_LGPL_EXCEPTION.txt`（与上游 `OCCT_LGPL_EXCEPTION.txt` 逐字节一致）。
- **静态与动态链接形态**：
  - Windows x64 便携包以动态库（`TK*.dll`）形式随包分发 OCCT；用户可用自行编译的兼容 OCCT 8.0.2 动态库替换包内对应文件。
  - iPad 与 Android 客户端在各自构建中静态链接 OCCT，相应源代码与构建脚本可按下列途径获取。
- **源码获取途径**：
  - 官方站点与发布源码页：`https://occt3d.com/`、`https://dev.opencascade.org/release`
  - 官方 Git 仓库：`https://github.com/Open-Cascade-SAS/OCCT`
  - iPad 与 Android 构建固定使用的上游源码快照 commit：`83f9abe9477af36e4ca218e1468068aed052779f`
    精确源码归档地址：`https://codeload.github.com/Open-Cascade-SAS/OCCT/tar.gz/83f9abe9477af36e4ca218e1468068aed052779f`
  - Windows 二进制来源：conda-forge `occt` 8.0.2（`novtk` 变体），精确包构建 `occt-8.0.2-novtk_hb4c1897_101`；包地址及 SHA256 见仓库 `scripts/occt-win-64.lock` 记录：
    `https://conda.anaconda.org/conda-forge/win-64/occt-8.0.2-novtk_hb4c1897_101.conda`
    对应上游 OCCT 8.0.2 源码可从上列官方发布页或官方 Git 仓库 8.0.2 版本取得。

## 2. RapidJSON

- **版本**：1.1.0（项目仅包含并使用 `rapidjson/document.h`、`rapidjson/stringbuffer.h`、`rapidjson/writer.h` 头文件）。
- **版权**：`Copyright (C) 2015 THL A29 Limited, a Tencent company, and Milo Yip.  All rights reserved.`
- **许可证**：MIT License；上游 `license.txt` 还完整列出了随上游分发包附带的 msinttypes（BSD 许可证）与 json.org / JSON_checker（JSON License）声明。Rad3D 不包含 `bin/jsonchecker` 测试工具。
  - 上述许可声明与 MIT 全文逐字照录于同目录 `rapidjson.txt`。
- **源码获取途径**：`http://rapidjson.org/`、`https://github.com/miloyip/rapidjson/`

## 3. zlib

- **用途**：`.rad3d` 工程归档读写，由共享内核直接调用。iPad 与 Android 使用各自 SDK / NDK 提供的 zlib。
- **版权**：`Copyright (C) 1995-2022 Jean-loup Gailly and Mark Adler`
- **许可证**：zlib License。全文见同目录 `zlib.txt`。
- **源码获取途径**：`https://zlib.net/`

## 4. LLVM libc++（仅 Android 发布包）

- **用途**：Android 客户端以 `c++_shared` 链接，并随 APK 分发 `libc++_shared.so`。
- **版权**：LLVM Project 及其贡献者。
- **许可证**：Apache License 2.0 with LLVM Exceptions。全文见同目录 `llvm-libc++.txt`；Apache 2.0 正文亦见 `Apache-2.0.txt`。
- **源码获取途径**：`https://github.com/llvm/llvm-project`、Android NDK 对应版本源码。

## 5. Rad3D 自有代码

除另有声明外，Rad3D 自有源代码采用 Mozilla Public License Version 2.0（MPL-2.0）发布；完整许可证原文见发布包根目录 `LICENSE` 文件（仓库根目录同名文件）。
项目版权：© 2026 RadStudioTeam。
Rad3D source and rebuild instructions / 源码与重建说明
https://github.com/RadStudioTeam/Rad3D
See docs/guides/ipad.md at the build revision. / 在构建对应修订中查阅 docs/guides/ipad.md。
