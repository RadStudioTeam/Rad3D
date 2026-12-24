# Rad3D 品牌资产

本目录集中保存 RadStudioTeam 交付的 Rad3D 标志源文件，供应用图标、文档和后续物料统一取用。全部源文件位于 [Rad3D/](Rad3D/)，请保持原有配色、比例与间距，只做等比例缩放。本仓库是 Rad3D 单产品仓库，因此这里只纳入交付包中的 Rad3D 文件；DeepWrite 与 RadStudio 分别由各自产品维护。

## 标志含义

Rad3D 面向 iPad 三维建模，文案为「从草图到实体」。青色顶面代表选中的草图轮廓，蓝色侧面表现拉伸后的体积，右侧切口中的圆点代表可拖动的控制点。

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
| 项目首页 | `Rad3D-horizontal-color.svg`（浅色）、`Rad3D-horizontal-dark.svg`（深色） | [README](../../README.md) |
| iPad 应用图标 | 首选 `Rad3D-app-navy.png`，1024 × 1024 | [Assets.xcassets](../../apps/ipad/Resources/Assets.xcassets/AppIcon.appiconset/Contents.json) |
| Android 自适应图标 | `app-navy` 的墨蓝底与 `symbol-dark` 的字形配色 | [ic_launcher.xml](../../apps/android/app/src/main/res/mipmap-anydpi-v26/ic_launcher.xml) |
| Android 旧式图标回退 | 由 `Rad3D-app-navy.png` 等比缩放 | [mipmap-xxxhdpi](../../apps/android/app/src/main/res/mipmap-xxxhdpi/ic_launcher.png) 等五档 |
| Windows 程序与任务栏图标 | 由 `Rad3D-app-navy.png` 生成多尺寸 ICO | [Rad3D.ico](../../apps/windows/resources/Rad3D.ico) |
| Windows 主窗口字标 | 浅色背景使用 `Rad3D-horizontal-color.png` | [Rad3D-horizontal-color.png](../../apps/windows/resources/Rad3D-horizontal-color.png) |

应用图标与资源脚本分别由 [iPad CMake 配置](../../apps/ipad/CMakeLists.txt)、[Android 清单](../../apps/android/app/src/main/AndroidManifest.xml) 和 [Windows 资源脚本](../../apps/windows/rad3d.rc.in) 引用。

> 本版为设计提案，未进行商标近似检索。团队署名 `RadStudioTeam` 用于关于页或联合物料底部。
