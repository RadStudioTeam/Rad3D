[简体中文](README.md) · **English**

# Rad3D

[![Version Beta 0.0.1 coming soon](https://img.shields.io/badge/version-Beta%200.0.1%20coming%20soon-234DE4)](CHANGELOG.md) [![License MPL-2.0](https://img.shields.io/badge/License-MPL--2.0-2364AA)](LICENSE)

**Design freely. Create precisely.** Rad3D is an open-source 3D modeling tool for **iPad and Android tablets**. The core modeling workflow in the Community edition is free forever and may be used commercially.

Sketch with a stylus, orbit the model with your fingers, and tap a dimension to refine the design. Rad3D is built so beginners can create their first printable part, engineers can adjust a bracket on site, and makers can turn an idea into a physical prototype.

> **Release status: Beta 0.0.1 is coming soon.** No public download is open yet. See the [website progress page](website/roadmap.html), [STATUS.md](STATUS.md), and [CHANGELOG.md](CHANGELOG.md) for the exact scope and remaining validation. Rad3D targets iPad and Android tablets only and does not offer a desktop product edition.

| Sketch and dimension | Edit a solid | Inspect objects and history |
| :---: | :---: | :---: |
| ![Sketch constraints and dimensions on iPad](docs/references/device-constraints.png) | ![3D workspace on iPad](docs/references/device-workspace.png) | ![Objects and feature history on iPad](docs/references/device-library.png) |

## Website

The website source lives in [website/](website/) and contains four Simplified Chinese pages: home, product capabilities, development progress, and open source and community. It is a static site with no runtime dependencies on Node.js, external fonts, or third-party scripts.

```sh
python3 -m http.server 4173 --directory website
# open http://127.0.0.1:4173/
```

See [website/README.md](website/README.md) for page details, asset structure, and content rules.

## Platforms and current status

| Platform | Current scope | Status |
| --- | --- | --- |
| iPad | Sketches, dimensions and constraints, extrude/cut/fillet/chamfer/shell, push-pull and booleans, local save and recovery, STEP import/export, STL export | Most complete. Physical-device automated checks pass; manual stylus feel, system file picker, and full hands-on acceptance remain open |
| Android | Shared kernel and C ABI, line sketch, navigation, and project read/write in the emulator | Development prototype. Multi-select, arcs, 3D editing UI, physical stylus, and device validation remain to be done |

Both platforms share the C++ geometry and interaction layer through a C ABI. See [product capabilities](website/features.html) and [development progress](website/roadmap.html) (Chinese) for verified scope and open work. Historical desktop engineering records in `docs/` are archived internal material, not product editions or support commitments.

## Inspiration, technology, and open-source credits

Rad3D's touch-first modeling direction was inspired by **[Shapr3D](https://www.shapr3d.com/)**. The interface, icons, copy, and implementation are independent work. Rad3D has no affiliation, partnership, sponsorship, or endorsement relationship with Shapr3D.

| Area | Technologies |
| --- | --- |
| Shared kernel | C++20, CMake, Open CASCADE Technology 8.0.2, RapidJSON 1.1.0 |
| iPad | Swift, SwiftUI, UIKit, Metal, Objective-C++ |
| Android | Kotlin, Jetpack Compose, Android NDK, JNI |
| Website | HTML, CSS, vanilla JavaScript, esbuild 0.28.2, Morphicons 2.0.2, Lucide 1.96.0 |
| Build and validation | CMake, CTest, Gradle 8.9, Gmsh 4.15.2, Bambu Studio |

| Open-source component | Use | License and copyright |
| --- | --- | --- |
| [Open CASCADE Technology 8.0.2](https://github.com/Open-Cascade-SAS/OCCT) | Geometry kernel | LGPL-2.1 with OCCT Exception 1.0; © Open CASCADE SAS |
| [RapidJSON 1.1.0](https://github.com/Tencent/rapidjson) | Project serialization | MIT; © 2015 THL A29 Limited, a Tencent company, and Milo Yip |
| [Morphicons 2.0.2](https://www.morphicons.com/) | Website SVG icon rendering and morphing | MIT; © 2026 Guillermo |
| [Lucide 1.96.0](https://lucide.dev/) | Website icon data | ISC; Feather-derived icons under MIT; © Lucide Icons and Contributors / Cole Bemis |
| [esbuild 0.28.2](https://esbuild.github.io/) | Website bundle build | MIT; © 2020 Evan Wallace |

Per-component copyright notices, redistribution notes, and full license texts are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) and [website/licenses/](website/licenses/). Third-party names, logos, and product names are trademarks of their respective owners.

## Contributing

- **Share a use case.** Tell us [what you want to model](https://github.com/RadStudioTeam/Rad3D/issues), which tablet you use, and where the workflow gets in the way.
- **Report a bug.** Include the OS version, input method, shortest reproduction steps, expected result, and actual result. Use a simple sample part and do not upload private projects, device identifiers, or raw pen traces.
- **Contribute code or docs.** Read the [development guide](DEVELOPMENT.md) and [architecture](docs/02-architecture.md) (Chinese) first. Describe what changed, which platforms you verified, and what remains untested in your pull request.

Community links (QQ channel, WeCom group, Telegram group) are listed on the [open source and community page](website/open-source.html).

## Brand and license

- See [docs/brand/README.md](docs/brand/README.md) for brand usage rules. Source assets are under [docs/brand/Rad3D/](docs/brand/Rad3D/).
- Unless otherwise noted, Rad3D-owned source code is licensed under the [Mozilla Public License 2.0](LICENSE). Third-party components retain their own licenses; see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
- The permanent free scope, planned commercial directions, and continued project access after a subscription ends are described in the [vision and free commitment](docs/vision.md) (Chinese).
- Models and project files you create with Rad3D belong to you.

[Product requirements](docs/01-product.md) · [Architecture](docs/02-architecture.md) · [Status](STATUS.md) · [Changelog](CHANGELOG.md) · [Copyright and third-party notices](THIRD_PARTY_NOTICES.md) · [Website source](website/README.md)
