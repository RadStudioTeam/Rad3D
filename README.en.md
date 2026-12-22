[简体中文](README.md) · **English**

# Rad3D

Rad3D is an open-source 3D CAD tool for iPad and Android tablets. Sketch with a stylus, rotate the view with your fingers, and tap a dimension to fine-tune your model.

On iPad, you can extrude a sketch into a solid, cut holes, and round edges. Export a STEP file to continue working in another CAD tool or an STL file for 3D printing.

| Sketch and dimension | Edit a solid | Inspect objects and history |
| :---: | :---: | :---: |
| ![Sketch constraints and dimensions on iPad](docs/references/device-constraints.png) | ![3D workspace on iPad](docs/references/device-workspace.png) | ![Objects and feature history on iPad](docs/references/device-library.png) |

## Project status

**Both tablet apps are in development and have yet to ship.** The screenshots above are from an iPad.

| Platform | What works today | Build guides (Chinese) |
| --- | --- | --- |
| iPad | Sketching with Apple Pencil, constraints, solid editing, local save and recovery, STEP import and export, and STL export | [iPad](https://github.com/RadStudioTeam/Rad3D/blob/3e289e71b168c01c1566c8ca7756f1e07d012f34/docs/05-ipad-plan.md) |
| Android | Line sketches, navigation, and project files tested in the emulator. The canvas does not yet support 3D editing. | [Android](https://github.com/RadStudioTeam/Rad3D/blob/3e289e71b168c01c1566c8ca7756f1e07d012f34/apps/android/README.md) |
| Windows x64 | Desktop development and testing, including modeling and file exchange | [Windows](DEVELOPMENT.md#windows-一键构建) |

The `main` branch contains the Windows development build. To build either tablet app, clone the [mobile development branch](https://github.com/RadStudioTeam/Rad3D/tree/codex/ipad-pencil-modeling).

```sh
git clone --branch codex/ipad-pencil-modeling https://github.com/RadStudioTeam/Rad3D.git
cd Rad3D
```

## Contribute

- **Share feedback.** Tell us [what you want to model](https://github.com/RadStudioTeam/Rad3D/issues) and where you got stuck. For bugs, include your device model, OS version, and steps to reproduce.
- **Improve the docs.** Correct a translation, clarify a build step, or share a short modeling tutorial.
- **Contribute code.** Read the [developer guide (Chinese)](https://github.com/RadStudioTeam/Rad3D/blob/3e289e71b168c01c1566c8ca7756f1e07d012f34/AGENTS.md) first. In your pull request, describe what changed, which platforms you tested, and the results.

## License

Rad3D source code is licensed under the [Mozilla Public License 2.0](LICENSE) unless otherwise noted. Third-party components retain their own licenses.
