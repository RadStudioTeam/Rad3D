# Rad3D 官网

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/brand/Rad3D-horizontal-dark.svg">
    <img src="assets/brand/Rad3D-horizontal-color.svg" alt="Rad3D" width="260">
  </picture>
</p>

这是 Rad3D 的静态官网源码：中文与英语各 4 个页面，站点运行时不需要构建环境，也没有外部字体或脚本请求。可以直接部署到任意静态托管服务。

当前对外版本：**Beta 0.0.1，即将上线**。
本站工具包版本为 `0.0.1-beta`，对外展示名称统一写作 `Beta 0.0.1`。

在线地址：中文 <https://3d.radstudio.app/>，英语 <https://3d.radstudio.app/en/>。

![Rad3D 官网首页桌面预览](preview/desktop.jpg)

英语首页预览：

![Rad3D English homepage preview](preview/en-desktop.jpg)

## 本地预览

在仓库根目录运行：

```bash
python3 -m http.server 4173 --directory website
```

然后打开 <http://127.0.0.1:4173/>。

不要用 `file://` 直接打开：相对路径资源、导航和交互需要通过 HTTP 预览。

## 页面

| 内容 | 中文 | English |
| --- | --- | --- |
| 首页：产品定位、能力概览、建模流程、免费原则、开发状态与常见问题 | [index.html](index.html) | [en/index.html](en/index.html) |
| 产品能力：草图与约束、实体与修改、工程与文件、平台范围 | [features.html](features.html) | [en/features.html](en/features.html) |
| 开发进度：平台现状、能做与未做、阶段记录、验证方法和下一步 | [roadmap.html](roadmap.html) | [en/roadmap.html](en/roadmap.html) |
| 开源与社区：免费范围、收费边界、MPL-2.0、参与方式、群组入口、GitHub 仓库、版权与致谢 | [open-source.html](open-source.html) | [en/open-source.html](en/open-source.html) |

## 多语言

- 中文页面位于 `website/` 根目录，英语页面位于 `website/en/`；文件名和锚点保持一致。
- 每个页面都声明自引用 `canonical`、`hreflang="zh-CN"`、`hreflang="en"` 与 `x-default`（指向中文版），并带有 `og:locale` 和 `og:locale:alternate`。
- 页头的语言菜单使用 Morphicons 的语言图标与下拉箭头；展开后列出“简体中文 / English”，当前语言带勾选标记，选择对应项会进入该页面的另一语言版本。菜单不依赖浏览器设置自动判断或机器翻译。
- 英语社交预览图是 `assets/social/rad3d-og-en.jpg`，中文页面继续使用 `assets/social/rad3d-og.jpg`。
- 英文页面必须与中文页面保持同一版本、平台范围、验证边界、品牌与许可证口径。只改一侧时，另一侧要同步检查链接与图片路径。

资源：

- `assets/brand/`：Rad3D 官方标志与应用图标，来自 `docs/brand/Rad3D/`，保持原比例与颜色。
- `assets/screenshots/`：来自 `docs/references/` 的 iPad 真实界面截图，转为 WebP。
- `assets/qrcodes/`：QQ 频道、企业微信群与 Telegram 群二维码，均转存为无损 WebP。
- `assets/social/`：中文与英语的 1200 × 630 社交预览图。
- `assets/css/site.css`：设计令牌、导航、按钮、首页与全站共用组件。
- `assets/css/pages.css`：三个内页的版式、表格、时间线与文档样式。
- `src/site.js`：JavaScript 源文件，包含图标注册、按页面语言更新的移动导航、常见问题展开状态。
- `assets/js/site.js`：打包后的站点脚本，已经提交，不需要在部署时运行 npm。
- `licenses/`：OCCT、RapidJSON、Morphicons、Lucide 与 esbuild 的许可证原文，以及目录说明。
- `preview/`：当前官网页面的桌面与移动端预览图。
- `package.json`、`package-lock.json`：只在修改图标或 JS 时需要。

## 图标与界面规则

- 不使用 emoji，也不把箭头、勾选符写成文本字符。
- 不手写界面图标 SVG。所有 UI 图标统一使用 `<morph-icon data-icon="…">`，由 [Morphicons](https://www.morphicons.com/) 自定义元素渲染，图标数据取自 Lucide。
- 图标注册集中在 `src/site.js` 的 `ICONS` 表中。新增图标时，先从 `lucide` 导入数据，再加入映射，然后在 HTML 中使用对应的 `data-icon` 名称。
- 移动菜单的 `Menu` 与 `X`、常见问题的 `Plus` 与 `Minus` 使用 Morphicons 的路径变形；`reducedMotion` 设为 `user`，会跟随系统的减少动态效果设置。
- 页面只使用产品真实截图和品牌标志，不添加装饰性插画或渐变背景。

修改 `src/site.js` 后，在 `website/` 目录运行：

```bash
npm install
npm run build
```

也可以直接修改 HTML 结构与 CSS；它们不需要构建。

## 版权与致谢

![版权与致谢区域](preview/credits.jpg)

[开源与社区页的“版权与致谢”区域](open-source.html#credits)列出：

- **灵感来源：** Shapr3D。文案明确产品方向受其启发，界面、图标、文案和代码独立实现，且不存在隶属、合作或背书关系。
- **技术栈：** C++20、CMake、OCCT、RapidJSON、Swift、SwiftUI、UIKit、Metal、Objective-C++、Kotlin、Jetpack Compose、Android NDK、JNI、HTML、CSS、原生 JavaScript、esbuild、Morphicons、Lucide，以及验证工具。
- **项目版权：** © 2026 RadStudioTeam；自有源代码以 MPL-2.0 发布，模型和工程归创作者所有。
- **开源组件：** OCCT 8.0.2、RapidJSON 1.1.0、Morphicons 2.0.2、Lucide 1.96.0、esbuild 0.28.2 的用途、版权与许可证。表格链接到 `licenses/` 中的原文。

仓库根目录的 [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md) 是完整的版权、灵感来源、技术栈与第三方许可证声明；[根 README](../README.md)、[品牌文档](../docs/brand/README.md)和 [STATUS](../STATUS.md) 使用同一口径。

更新技术栈、依赖版本或灵感来源表述时，同步修改 `open-source.html#credits`、这里的摘要与 `licenses/`。不要在未核对的情况下新增版权或背书声明。

## 群组入口

![群组与代码仓库区域](preview/join.jpg)

开源与社区页的“群组与代码仓库”区域包含以下三个入口。二维码文件均可被系统扫码识别，并跳转到对应链接：

| 群组 | 二维码文件 | 链接 |
| --- | --- | --- |
| QQ 频道（rad3dgroup） | `assets/qrcodes/qq-channel.webp` | <https://pd.qq.com/s/0k5005fia4?b=5> |
| 企业微信群 | `assets/qrcodes/wecom-group.webp` | <https://work.weixin.qq.com/gm/3d7c26c04bb66306178bfe063ab42572> |
| Telegram 群组 | `assets/qrcodes/telegram-group.webp` | <https://t.me/rad3dgroup> |

二维码链接若到期，需要同时更换图片与页面中的文字链接。替换后可用 macOS Vision 或任意二维码扫描工具核对目标地址。

## 内容口径

页面上的产品说法来自仓库内文档，并按下述日期核对：

- [README.md](../README.md)：产品定位、80 × 50 × 6 mm 示例与当前平台范围。
- [STATUS.md](../STATUS.md)（2026-12-24）：真机自动检查、未完成事项与证据边界。
- [docs/vision.md](../docs/vision.md)：永久免费原则、未来收费方向与许可证承诺。
- [docs/brand/README.md](../docs/brand/README.md)：标志配色、用法与推荐文案。

维护时请保留四条硬规则：

1. **统一版本口径。** 当前对外版本为 Beta 0.0.1，状态为“即将上线”；下载入口未开放前，不写成“已发布”，也不提供无效的下载按钮。不要补写未经确认的具体日期。
2. **不混用验证口径。** 真机自动检查、模拟器探针、独立软件回读与真人持笔是不同证据；“自动通过”不等于“发布通过”。
3. **不把 Android 写成第二款完整产品。** 当前 Android 仍是最小直线草图原型，完整交互画布、实体触笔和真机验收仍待完成。
4. **平台只写 iPad 与 Android。** 官网不增加其他桌面平台，也不把开发验证写成产品平台、下载版本或发布基线。
5. **中英文同步。** 修改版本、平台、价格、验证结论、链接、许可证或社群信息时，同时更新 `/` 与 `/en/` 的对应页面，并检查 `hreflang`、canonical 与 sitemap。

若仓库状态更新，请同步修改首页状态区、开发进度页、快照日期，以及各页中与平台状态相关的说明。

## 部署

生产站点部署在 **Cloudflare Pages** 项目 `rad3d`，自定义域名为 `https://3d.radstudio.app/`。Cloudflare Pages 的根目录为 `website`，不需要构建命令。

当前从 `main` 分支的 `website/` 直接上传。在仓库根目录执行：

```bash
npx wrangler@latest login
npx wrangler@latest pages deploy website --project-name rad3d --branch main
```

发布前确认 `website/` 来自 `main` 最新提交，不要把 `node_modules` 或其他开发文件一起上传。当前没有配置 Git push 自动部署。若 DNS 或自定义域名设置被修改，需要确认 `3d` 的 CNAME 指向 `rad3d.pages.dev`，并由 Cloudflare 握手 HTTPS。

页面已声明正式域名的 `canonical`、`og:url` 和绝对地址 `og:image`；中文社交预览图为 `assets/social/rad3d-og.jpg`，英语为 `assets/social/rad3d-og-en.jpg`（均为 1200 × 630）。Cloudflare Pages 会将 `features.html` 等地址重定向到无后缀的 `/features`，因此 `canonical`、`og:url` 和 sitemap 使用无后缀的最终地址。`robots.txt` 指向 `sitemap.xml`，其中列出 8 个页面，并带中英语 alternate 链接。若站点正式迁移域名，要同步更新这些元数据与 sitemap。

## 已做的浏览器检查

2026-12-25 在本地预览完成（中文 4 页、英语 4 页）：

- Chromium（Edge 通道）1440 / 1024 / 768 / 390 / 320 像素宽度：8 页均无页面横向溢出与标题孤行；能力对比表按设计保留横向滚动容器。
- 1440 / 390 视口检查了图片加载、重复 ID 与页内锚点；8 个页面的本地链接、图片、canonical、hreflang 与 sitemap 均通过检查。
- `html-validate` 8 页通过；`csstree-validator` 两份样式表通过。
- axe-core WCAG 2 A / AA 检查：8 页在桌面与移动视口、共 16 次运行，均为 0 条违规。
- 8 个页面的语言菜单都能打开并进入对应页面的另一语言，支持按 Escape 或点击外部关闭；英语移动导航使用 “Open navigation menu / Close navigation menu” 标签；常见问题项可展开，Morphicons 图标正常渲染。
- 页面中已扫描确认没有 emoji 或文本箭头字符，静态 HTML 中没有手写 `<svg>` 图标。

改动布局、换行或图标后，建议重新检查 320 与 390 宽度的标题断行，以及 1440 宽度的能力区、平台对比表和时间线。
