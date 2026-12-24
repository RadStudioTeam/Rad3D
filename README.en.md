[简体中文](README.md) · **English**

<h1 align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/brand/Rad3D/Rad3D-horizontal-dark.svg">
    <img src="docs/brand/Rad3D/Rad3D-horizontal-color.svg" alt="Rad3D" width="320">
  </picture>
</h1>

<p align="center"><strong>Design freely. Create precisely.</strong><br>Open-source 3D modeling for iPad and Android tablets</p>

<p align="center">
  <a href="CHANGELOG.md"><img alt="Version Beta 0.0.1 coming soon" src="https://img.shields.io/badge/version-Beta%200.0.1%20coming%20soon-234DE4"></a>
  <a href="LICENSE"><img alt="License MPL-2.0" src="https://img.shields.io/badge/license-MPL--2.0-2364AA"></a>
  <a href="#current-progress"><img alt="Platform iPad and Android" src="https://img.shields.io/badge/platform-iPad%20%7C%20Android-0C2043"></a>
  <a href="https://github.com/RadStudioTeam/Rad3D/issues"><img alt="PRs welcome" src="https://img.shields.io/badge/PRs-welcome-00A998"></a>
</p>

Rad3D keeps a practical part-design workflow on a tablet: sketch with a stylus, orbit the view with your fingers, tap a dimension to refine the model, then export STEP or STL for the next step or for printing. **Core modeling in the Community edition is free forever and may be used commercially; your models and project files belong to you.**

> **Current status: Beta 0.0.1 is coming soon.** There is no public download yet. Rad3D targets iPad and Android tablets only. See the [progress page](https://3d.radstudio.app/en/roadmap), [STATUS.md](STATUS.md), and [CHANGELOG.md](CHANGELOG.md) for current scope, verified work, and remaining tasks.

| Sketch and dimension | Edit a solid | Inspect objects and history |
| :---: | :---: | :---: |
| ![Sketch constraints and dimensions on iPad](docs/references/device-constraints.png) | ![3D workspace on iPad](docs/references/device-workspace.png) | ![Objects and feature history on iPad](docs/references/device-library.png) |

**Quick links:** [Website](https://3d.radstudio.app/en/) · [Current progress](#current-progress) · [Getting started](#getting-started) · [Community](#community) · [Copyright and credits](THIRD_PARTY_NOTICES.md)

## Current progress

| Platform | What works today | What still needs work |
| --- | --- | --- |
| iPad | Sketches, dimensions and constraints, extrude/cut/fillet/chamfer/shell, push-pull, booleans, local save and recovery, STEP import/export, STL export | Hands-on Apple Pencil feel, system file picker, full manual acceptance |
| Android | Shared kernel and C ABI, line sketch, navigation, and project read/write in the emulator | Complete interaction canvas, multi-select/arcs/3D editing UI, physical stylus, device validation |

Both platforms share the C++ geometry and interaction layer through a C ABI. See [product capabilities](https://3d.radstudio.app/en/features) and [development progress](https://3d.radstudio.app/en/roadmap) for details. Emulator results, automated device checks, and hands-on stylus acceptance are recorded separately and are not interchangeable. Historical development records in the repository are kept for traceability and are not part of the current product release.

## Getting started

The `main` branch hosts the website and public documentation. iPad and Android client implementations, platform build guides, and stage validation records currently live on the [mobile development branch `codex/ipad-pencil-modeling`](https://github.com/RadStudioTeam/Rad3D/tree/codex/ipad-pencil-modeling):

```sh
git clone --branch codex/ipad-pencil-modeling https://github.com/RadStudioTeam/Rad3D.git
cd Rad3D
```

| Goal | Start here |
| --- | --- |
| Build or debug the iPad client | [iPad build and development plan](https://github.com/RadStudioTeam/Rad3D/blob/codex/ipad-pencil-modeling/docs/05-ipad-plan.md) |
| Build or debug the Android client | [Android build and emulator self-check](https://github.com/RadStudioTeam/Rad3D/blob/codex/ipad-pencil-modeling/apps/android/README.md) |
| Understand the shared kernel, tests, and development conventions | [Development guide](https://github.com/RadStudioTeam/Rad3D/blob/codex/ipad-pencil-modeling/DEVELOPMENT.md) · [Architecture](docs/02-architecture.md) |
| Work on touch, sketches, or constraints | [Cross-platform interaction and sketch rules](https://github.com/RadStudioTeam/Rad3D/blob/codex/ipad-pencil-modeling/docs/06-interaction-rules.md) |
| Improve the website | [Website source guide](website/README.md) |

The website is a bilingual static site that can be served without a build step:

```sh
python3 -m http.server 4173 --directory website
# Chinese http://127.0.0.1:4173/ · English http://127.0.0.1:4173/en/
```

## Community

Rad3D is still early. Feedback from real use, documentation fixes, and reproducible bug reports are all valuable. You do not need to write code to take part:

- **Share a real use case.** Open an [issue](https://github.com/RadStudioTeam/Rad3D/issues/new) and tell us what you want to model, which tablet you use, and where the workflow gets in the way.
- **Report a reproducible bug.** Include the device model, OS version, input method, steps to reproduce, expected result, and actual result. Use a simple sample part.
- **Improve docs and translations.** Fix terminology or steps in Chinese or English, or share a clear modeling tutorial.
- **Contribute code.** Read the [development guide](https://github.com/RadStudioTeam/Rad3D/blob/codex/ipad-pencil-modeling/DEVELOPMENT.md) and [architecture](docs/02-architecture.md), then start with a small, clearly testable change.
- **Add validation evidence.** The Android interaction canvas and physical stylus, plus manual iPad stylus and system file picker testing, all need more real devices and use cases.
- **Improve the website.** Accessibility, responsive layout, accurate copy, and contribution-friendly docs are welcome; start with the [website source guide](website/README.md).

In a pull request, describe what changed and why, which platforms are affected, which checks you actually ran and their results, and what remains untested. Keep each PR focused on one topic. Search existing [issues](https://github.com/RadStudioTeam/Rad3D/issues) first to avoid duplicates. Do not post private projects, device identifiers, signing material, or raw pen traces in public issues, pull requests, or chat groups.

**Where to talk:** [GitHub Issues](https://github.com/RadStudioTeam/Rad3D/issues) · [QQ channel rad3dgroup](https://pd.qq.com/s/0k5005fia4?b=5) · [Telegram @RAD3DGROUP](https://t.me/rad3dgroup) · [WeCom group](https://work.weixin.qq.com/gm/3d7c26c04bb66306178bfe063ab42572). QR codes for all groups are on the [open source and community page](https://3d.radstudio.app/en/open-source#join).

## Inspiration, technology, and license

Rad3D's touch-first modeling direction was inspired by **[Shapr3D](https://www.shapr3d.com/)**. The interface, icons, copy, and implementation are independent work. Rad3D has no affiliation, partnership, sponsorship, or endorsement relationship with Shapr3D. Shapr3D is a trademark of its owner.

| Area | Technologies |
| --- | --- |
| Shared kernel | C++20, CMake, Open CASCADE Technology 8.0.2, RapidJSON 1.1.0 |
| iPad | Swift, SwiftUI, UIKit, Metal, Objective-C++ |
| Android | Kotlin, Jetpack Compose, Android NDK, JNI |
| Website | HTML, CSS, vanilla JavaScript, esbuild 0.28.2, Morphicons 2.0.2, Lucide 1.96.0 |

License and copyright for the main open-source components:

- **Open CASCADE Technology 8.0.2** — shared geometry kernel, LGPL-2.1 with OCCT Exception 1.0; © Open CASCADE SAS.
- **RapidJSON 1.1.0** — project serialization, MIT; © 2015 THL A29 Limited, a Tencent company, and Milo Yip.
- **Morphicons 2.0.2** — website SVG icon rendering and morphing, MIT; © 2026 Guillermo.
- **Lucide 1.96.0** — website icon data, ISC; some Feather-derived icons are MIT; © Lucide Icons and Contributors / Cole Bemis.
- **esbuild 0.28.2** — website bundle build, MIT; © 2020 Evan Wallace.

Build and validation also use CMake, CTest, Gradle 8.9, Gmsh 4.15.2, and Bambu Studio; see each project for its exact version and license. Per-component notices, redistribution notes, and full license texts are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md), [website/licenses/](website/licenses/), and the [website credits](https://3d.radstudio.app/en/open-source). Third-party names, logos, and product names are trademarks of their respective owners.

Unless otherwise noted, Rad3D-owned source code is licensed under the [Mozilla Public License 2.0](LICENSE). For modifications to MPL-licensed files that you distribute, provide the corresponding source as required by the license. Brand usage rules are in [docs/brand/README.md](docs/brand/README.md). Models and project files you create with Rad3D belong to you. The free scope, future commercial plans, and continued access after a subscription ends are described in the [vision and free commitment](docs/vision.md).

## Brand and mark

<p align="center">
  <img src="docs/brand/Rad3D/Rad3D-app-navy.png" alt="Rad3D app icon" width="96" height="96">
</p>

See [docs/brand/README.md](docs/brand/README.md) for the horizontal logo, symbol, app icons, color palette, and usage rules. Website copies of the brand assets live in [website/assets/brand/](website/assets/brand/). If you redistribute the logo or make derivative material, keep its colors, proportions, and clear space intact, and do not use third-party marks as Rad3D branding.

**More:** [Requirements](docs/01-product.md) · [Architecture](docs/02-architecture.md) · [Status](STATUS.md) · [Changelog](CHANGELOG.md) · [Brand assets](docs/brand/README.md) · [Website source](website/README.md)
