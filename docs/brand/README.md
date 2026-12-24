# Rad3D 品牌资产

本目录集中保存 RadStudioTeam 交付的 Rad3D 标志源文件，供官网、文档和后续物料统一取用。全部源文件位于 [Rad3D/](Rad3D/)，请保持原有配色、比例与间距，只做等比例缩放。

当前对外版本为 **Beta 0.0.1，即将上线**；目标平台为 iPad 与 Android 平板。

## 标志含义

Rad3D 面向 iPad 与 Android 平板的三维建模，文案为「从草图到实体」。青色顶面代表选中的草图轮廓，蓝色侧面表现拉伸后的体积，右侧切口中的圆点代表可拖动的控制点。

| 色彩角色 | 色值 |
| --- | --- |
| 研究蓝 | `#234DE4` |
| 探索青 | `#00A998` |
| 墨蓝 | `#0C2043` |
| 深底亮青 | `#32E0C0` |

推荐产品文案：「选中一个面，拉出一个形体。」

## 文件选择

- `Rad3D-horizontal-*.svg` / `.png`：横版组合，建议显示高度至少 32 px。`color` 用于白色或浅色背景，`dark` 用于深色背景，`black` 与 `white` 用于单色印刷、反白或水印。
- `Rad3D-symbol-*.svg` / `.png`：透明底独立图形，建议不小于 24 px，四周至少留出一个圆点直径。`color`、`dark`、`black`、`white` 的适用背景同上。
- `Rad3D-app-navy.png` / `.svg` 与 `Rad3D-app-light.png` / `.svg`：不透明方形应用图标，首选深底的 `app-navy`。1024 × 1024 为母版；交付包另附 32、64、180、192、512 px 深底 PNG。导出文件保持方角，设备上的圆角仅由系统遮罩模拟。
- SVG 字标已经转曲，无需安装字体；PNG 可直接用于文稿。不要拉伸、改色、裁切或改变组合间距。

![Rad3D 横版彩色标志](Rad3D/Rad3D-horizontal-color.svg)

## 项目内落点

| 使用位置 | 采用的源资产 | 仓库内文件 |
| --- | --- | --- |
| 项目首页 | `Rad3D-horizontal-color.svg`（浅色）、`Rad3D-horizontal-dark.svg`（深色） | [README](../../README.md)、[README.en.md](../../README.en.md) |
| 官网导航与页脚 | `Rad3D-horizontal-color.svg`（浅色）、`Rad3D-horizontal-dark.svg`（深色） | [website/assets/brand](../../website/assets/brand/) |
| 官网站点图标 | `Rad3D-app-32.png`、`Rad3D-app-180.png` | [website/assets/brand](../../website/assets/brand/) |
| 品牌源文件 | 全部横版、图形与方形应用图标 | [Rad3D/](Rad3D/) |

## 灵感来源与独立声明

Rad3D 的触控建模产品方向受到 **[Shapr3D](https://www.shapr3d.com/)** 的启发。Rad3D 的名称、标志、界面、图标和文案均为独立设计，与 Shapr3D 不存在隶属、合作、赞助或背书关系；Shapr3D 是其权利人的商标。

Rad3D 标志归 RadStudioTeam 所有，源代码的开源许可不自动授予商标使用权。第三方名称、图标或截图如进入官网与文档，应按 [THIRD_PARTY_NOTICES.md](../../THIRD_PARTY_NOTICES.md) 保留各自版权和许可证声明。

> 本版为设计提案，未进行商标近似检索。团队署名 `RadStudioTeam` 用于关于页、官网页脚或联合物料底部。
