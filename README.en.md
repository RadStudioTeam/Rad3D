[简体中文](README.md) · **English**

# Rad3D

**Design freely. Create precisely.**

[![License MPL-2.0](https://img.shields.io/badge/License-MPL--2.0-2364AA)](LICENSE) [Our commitment](#what-stays-free) · [Model a part](#start-with-four-lines) · [Build from source](#build-from-source) · [Contribute](#contribute)

Rad3D is an open-source 3D CAD project for iPad and Android tablets. Sketch a profile with a stylus, rotate the model with your fingers, and tap a dimension to change the design. **Core modeling will always be free, including for commercial use.**

![Rad3D on an iPad with a sketch overlaid on a solid model](docs/references/device-workspace.png)

> **In development.** Neither tablet app has been released. The iPad build currently requires Apple Pencil for drawing. The Android canvas supports basic line sketches. Windows 1.0.0 is a desktop development baseline. [Mobile progress report in Chinese](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/STATUS.md)

## Who is Rad3D for?

Our first release focuses on designing individual parts offline in millimeters. Here are three projects we want you to be able to finish on a tablet.

| If you are… | Try this |
| --- | --- |
| Learning CAD | Draw a key tag, give it thickness, and cut a hole for the ring. Change the corner radius to see how it affects the shape. |
| An engineer | Size an adapter plate from measurements, constrain two edges to stay parallel, check the bore and thickness, and hand off a STEP file to desktop CAD. |
| A designer or maker | Duplicate an enclosure, compare proportions and corner radii, then export your favorite as an STL for a test print. |

## What stays free

The Community edition will let you work offline without an account, edit sketches and solids, save unlimited local projects, and export high-quality STEP and STL files. We won't charge for undo steps, reduce export quality, or add watermarks.

We plan to fund development through optional one-time purchases of professional tools, cloud sync subscriptions, and team services. For example, designing and exporting a gear by hand will stay free. Generating a whole family of gears could be a paid extension. Nothing is on sale yet. [Product commitments and funding plan in Chinese](docs/vision.md)

## Start with four lines

This **80 × 50 × 6 mm** plate starts with an empty sketch in the iPad development build.

1. **Sketch the outline.** Draw four connected lines on the XY plane with Apple Pencil. Tap the dimension labels to set the length to 80 mm and the width to 50 mm.
2. **Add thickness.** Select the closed profile and extrude it 6 mm. Drag with one finger to orbit. Use two fingers to pan or zoom.
3. **Cut the hole and round the corners.** Sketch a circle with a 5 mm radius at the center of the top face. Cut through the plate, then apply a 3 mm fillet to the four outer vertical edges.
4. **Check and export.** Measure the thickness and hole diameter. Save a local `.rad3d` project. Export STEP for another CAD tool or STL for a slicer.

| Sketch dimensions and constraints | Objects and feature history |
| --- | --- |
| ![Editing sketch constraints on iPad](docs/references/device-constraints.png) | ![Inspecting objects and history on iPad](docs/references/device-library.png) |

[Automated tests on the simulator and an iPad](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/reports/ipad-general-modeling-a.md) covered this workflow. [Bambu Studio](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/reports/ipad-independent-readback.md) sliced the exported STL and [Gmsh](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/reports/ipad-independent-step.md) read back the STEP geometry. Hands-on stylus testing, complex assembly imports, and sustained mixed workloads still need validation.

## Build from source

The `main` branch contains the Windows baseline. For tablet development, clone the [mobile branch](https://github.com/RadStudioTeam/Rad3D/tree/codex/ipad-pencil-modeling). The linked mobile guides describe a tested revision. Detailed project documents are currently in Chinese.

```sh
git clone --branch codex/ipad-pencil-modeling https://github.com/RadStudioTeam/Rad3D.git
cd Rad3D
```

| Platform | What you can test | Setup |
| --- | --- | --- |
| iPad | Constraints, solid editing, local recovery, STEP import and export, STL export | [Build and device checks](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/05-ipad-plan.md) |
| Android | Line sketches, navigation, and project I/O in the emulator. Multi-selection, arcs, and 3D editing are still missing from the canvas. | [Android build and emulator checks](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/apps/android/README.md) |
| Windows x64 | Desktop modeling, file exchange, and kernel regression tests | [Build instructions](DEVELOPMENT.md#windows-一键构建) |

Both tablet apps call shared C++ geometry and interaction code through a C ABI. [Cross-platform file tests](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/reports/m4-shared-picking-interop.md) passed at that interface. A complete round trip through both apps’ user interfaces remains unverified.

## Contribute

- [Open an issue](https://github.com/RadStudioTeam/Rad3D/issues) describing what you want to make, your tablet, and the step that slowed you down.
- For bugs, include the OS version, input method, steps to reproduce, expected result, and actual result. Use a simple example. Leave out private projects, device IDs, and raw stylus traces.
- For code or documentation changes, see the [developer guide](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/AGENTS.md) and [architecture](docs/02-architecture.md). Read the [interaction rules](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/06-interaction-rules.md) before changing input, picking, or sketches. Tell reviewers which platforms you tested and what remains unverified.

## License

Unless otherwise noted, Rad3D's own source code is licensed under the [Mozilla Public License 2.0](LICENSE). Commercial use, modification, and redistribution are welcome. Follow the MPL's source availability requirements when distributing covered software. Third-party components retain their own licenses.

You can keep your own designs private, share them, or sell products you make from them.

[Long-term roadmap](docs/04-development-plan.md#long-term-roadmap) · [Product requirements](docs/01-product.md) · [Mobile delivery plan](https://github.com/RadStudioTeam/Rad3D/blob/9bf03288267c0ab1c3398e1fdfc691560c8a32df/docs/07-mobile-delivery-plan.md) · [Developer manual](DEVELOPMENT.md) · [Changelog](CHANGELOG.md)
