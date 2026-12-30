# Rad3D contributor quickstart

[Project](../../README.en.md) · [Current status](../../STATUS.md) · [Engineering map](structure.md) · [Work queue](plan.md) · [Review requirements](review.md)

Rad3D targets iPad and Android tablets. Windows material is historical. Current engineering migration status, the E7 handoff and unresolved blockers are maintained in the [work queue](plan.md); the [ARCH-E7 closeout report](../reports/arch-e7-closeout.md) contains the handoff evidence. The approved [architecture](../10-production-architecture.md) also describes future features; do not assume commands, Agent capabilities or directories beyond the recorded handoff exist. The Chinese engineering documents contain the detailed acceptance rules.

For device setup see the [iPad guide](../guides/ipad.md) or [Android guide](../../apps/android/README.md). Check the [document index](../catalog.md) and [documentation rules](../../AGENTS.md#文档组织与清理规则) before adding or retiring a page.

The [P3 transaction design](../decisions/0004-modeling-transactions.md) has passed core acceptance. The C adapter routes a limited set of rectangular extrusions through the engine. The two-step hole plan remains internal. Read the [stage report](../reports/arch-p3-transactions.md) for ownership and fallback rules. P4 and P5 have passed engineering review. Use the [eight-stage iPad Beta plan](plan.md#beta-交付计划) and [review rules](review.md#beta-阶段审查) for release preparation. Android remains a technical preview. Validate the actual distribution build separately from instrumented device tests.

Review the [P2 persistent reference design](../decisions/0003-persistent-references.md) before changing model identity or storage. Breaking updates may reject older project formats. Preserve unsupported files and verify round trips between matching app versions.

## Run the shared tests first

From the repository root, use CMake 3.25 or later, a C++20 compiler, a build tool, RapidJSON headers and Python 3. Ubuntu packages include cmake, build-essential, clang, python3 and rapidjson-dev. On macOS use Xcode command line tools and Homebrew cmake and rapidjson. This path needs neither OCCT nor a mobile SDK.

```sh
cmake -S . -B build/docs-quickstart -DRAD3D_INTERACTION_ONLY=ON -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build/docs-quickstart --parallel 4
ctest --test-dir build/docs-quickstart --output-on-failure --no-tests=error
```

Expect seven tests at this baseline. Trace [selection tests](../../tests/interaction/interaction_selection.cpp) to the [public header](../../core/include/rad3d/selection.h), [implementation](../../core/src/interaction/selection.cpp) and [iPad adapter](../../apps/ipad/Rad3D/Adapters/Interaction/SharedSelection.swift). For full geometry tests use the [macOS instructions](../../DEVELOPMENT.md) with OCCT 8.0.2, RapidJSON and zlib. Keep separate build directories for each SDK.

## Select the relevant platform

- iPad requires Xcode and a booted test iPad simulator. Run `./scripts/build-ipad.sh iphonesimulator` then `./scripts/test-ipad.sh`. Device installation can replace the app. Back up data first.
- Android requires JDK 17 and the [documented SDK, NDK and emulator](../../apps/android/README.md). Run the Android build script with interaction, occt and app in order, then `./scripts/test-android.sh`. Use `./scripts/test-interop.sh` for file exchange with the iPad simulator. Native probes do not establish Android UI or physical stylus support.
- Pencil handles drawing and selection. Fingers navigate. Blank taps clear selection. Keep numerical input attached to the object using DimensionPad. A preview cannot change the document. A successful edit has one undo step. Failure or cancellation adds none.

For iPad releases, use a clean checkout and follow the [rebuild guide](../guides/ipad.md#release-复建与校验). Set RAD3D_IPAD_BUILD_NUMBER before configuring and checking the app. Record the revision, build number, input fingerprint and signing status. The [BETA-1 baseline](../reports/beta-1-baseline.md) lists the supported scope and negative tests.

## Submit evidence

Read [AGENTS](../../AGENTS.md) and [contribution terms](../../CONTRIBUTING.md). Identify the user scenario, affected platforms, expected behavior, reproduction, compatibility and rollback. Report exact commands, results and gaps separately for host, simulator, physical device automation and manual use. For documentation alone verify links, privacy and the Markdown diff. Keep private designs, device identifiers, signing details and raw strokes out of public reports. Contributions follow [MPL 2.0](../../LICENSE) unless otherwise agreed in writing.
