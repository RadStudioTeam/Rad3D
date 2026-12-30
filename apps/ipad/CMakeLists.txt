# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
# Product identity is independent of the host project version and file schema.
set(metadata "${CMAKE_CURRENT_SOURCE_DIR}/release.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${metadata}")
file(READ "${metadata}" release_json)
foreach(field IN ITEMS version build)
  string(JSON field_type TYPE "${release_json}" "${field}")
  if(NOT field_type STREQUAL "STRING")
    message(FATAL_ERROR "Expected a string for iPad ${field}")
  endif()
  string(JSON ipad_${field} GET "${release_json}" "${field}")
endforeach()
if(DEFINED ENV{RAD3D_IPAD_BUILD_NUMBER})
  set(ipad_build "$ENV{RAD3D_IPAD_BUILD_NUMBER}")
endif()
if(NOT ipad_version MATCHES "^(0|[1-9][0-9]*)[.](0|[1-9][0-9]*)[.](0|[1-9][0-9]*)$"
   OR NOT ipad_build MATCHES "^[1-9][0-9]?[0-9]?[0-9]?$")
  message(FATAL_ERROR "Invalid iPad version or build number: ${ipad_version} (${ipad_build})")
endif()

# Fresh release configurations come from a Git checkout. Source archives can
# still build locally but cannot pass a release provenance check.
set(ipad_revision "unversioned")
set(ipad_fingerprint "unversioned")
set(ipad_input_state "unversioned")
if(EXISTS "${PROJECT_SOURCE_DIR}/.git")
  execute_process(COMMAND git rev-parse --verify HEAD WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
    OUTPUT_VARIABLE revision OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE git_result)
  if(git_result EQUAL 0)
    set(ipad_revision "${revision}")
    execute_process(COMMAND python3 -B "${PROJECT_SOURCE_DIR}/scripts/workspace-fingerprint.py" --json
      OUTPUT_VARIABLE inputs COMMAND_ERROR_IS_FATAL ANY)
    string(JSON ipad_fingerprint GET "${inputs}" sha256)
    string(JSON ipad_input_state GET "${inputs}" inputState)
  endif()
endif()
message(STATUS "Rad3D iPad ${ipad_version} (${ipad_build}) at ${ipad_revision}")
add_executable(Rad3D MACOSX_BUNDLE Rad3D/App/Rad3DApp.swift)
set(assets "${CMAKE_CURRENT_SOURCE_DIR}/Resources/Assets.xcassets")
set(privacy "${CMAKE_CURRENT_SOURCE_DIR}/Resources/PrivacyInfo.xcprivacy")
set(project_license "${PROJECT_SOURCE_DIR}/LICENSE")
set_source_files_properties("${assets}" "${privacy}" "${project_license}"
  PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
target_sources(Rad3D PRIVATE "${assets}" "${privacy}" "${project_license}")
set_target_properties(Rad3D PROPERTIES
  XCODE_GENERATE_SCHEME YES
  XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME "AppIcon"
  XCODE_ATTRIBUTE_SWIFT_VERSION "5.0"
  XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "2"
  XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "org.rad3d.ipad"
  XCODE_ATTRIBUTE_GENERATE_INFOPLIST_FILE YES
  XCODE_ATTRIBUTE_INFOPLIST_KEY_CFBundleDisplayName "Rad3D"
  XCODE_ATTRIBUTE_MARKETING_VERSION "${ipad_version}"
  XCODE_ATTRIBUTE_CURRENT_PROJECT_VERSION "${ipad_build}"
  XCODE_ATTRIBUTE_RAD3D_INPUT_STATE "${ipad_input_state}"
  XCODE_ATTRIBUTE_RAD3D_INPUT_FINGERPRINT "${ipad_fingerprint}"
  XCODE_ATTRIBUTE_RAD3D_SOURCE_REVISION "${ipad_revision}"
  XCODE_ATTRIBUTE_INFOPLIST_KEY_UISupportedInterfaceOrientations "UIInterfaceOrientationPortrait UIInterfaceOrientationPortraitUpsideDown UIInterfaceOrientationLandscapeLeft UIInterfaceOrientationLandscapeRight"
  XCODE_ATTRIBUTE_INFOPLIST_KEY_UILaunchScreen_Generation YES
  XCODE_ATTRIBUTE_INFOPLIST_KEY_UIApplicationSceneManifest_Generation YES
  MACOSX_BUNDLE_BUNDLE_VERSION "${ipad_build}"
  MACOSX_BUNDLE_SHORT_VERSION_STRING "${ipad_version}")
if(RAD3D_UI_PREVIEW)
  set_target_properties(Rad3D PROPERTIES
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "org.rad3d.ipad.preview"
    XCODE_ATTRIBUTE_SWIFT_ACTIVE_COMPILATION_CONDITIONS "UI_PREVIEW")
  target_sources(Rad3D PRIVATE Rad3D/DesignSystem/SketchStyle.swift)
else()
  set_target_properties(Rad3D PROPERTIES
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Resources/Info.plist.in")
  set(catalogs Resources/Files.xcstrings Resources/InfoPlist.xcstrings Resources/UI.xcstrings)
  set_source_files_properties(${catalogs} PROPERTIES MACOSX_PACKAGE_LOCATION Resources
    XCODE_EXPLICIT_FILE_TYPE text.json.xcstrings)
  target_sources(Rad3D PRIVATE ${catalogs} Rad3D/Projects/FileText.swift Rad3D/Localization/AppText.swift
    Rad3D/Localization/CoreIssue.swift Rad3D/Projects/FileIntake.swift)
  target_sources(Rad3D PRIVATE Bridge/Rad3DCoreBridge.mm
    Viewport/ViewportTypes.swift
    Viewport/Viewport.swift
    Viewport/ViewportInput.swift
    Viewport/ViewportSelection.swift
    Viewport/PlateView+Gestures.swift
    Viewport/PlateView+Rendering.swift
    Viewport/PlateView+Picking.swift
    Viewport/PlateView+Selection.swift
    Viewport/PlateView+Verification.swift
    Rad3D/Projects/Storage/ProjectStorage.swift
    Rad3D/Editor/Session/PlateSession.swift
    Rad3D/Editor/Session/DocumentSession.swift
    Rad3D/Editor/EditorStore.swift
    Rad3D/Editor/PreviewCoordinator.swift
    Rad3D/Projects/ProjectCoordinator.swift
    Rad3D/Projects/ContentView+Files.swift
    Rad3D/Editor/Tools/Sketch/ContentView+Sketch.swift
    Rad3D/Editor/Tools/Modeling/ContentView+Modeling.swift
    Rad3D/Editor/Tools/Modeling/ExtrusionTool.swift
    Rad3D/Editor/Tools/Modeling/RotationTool.swift
    Rad3D/Editor/Tools/Modeling/HistoryTool.swift
    Rad3D/Editor/Tools/Sketch/SketchEditor.swift
    Rad3D/Editor/Tools/Sketch/PencilStroke.swift
    Rad3D/Editor/Tools/Sketch/SketchEditTool.swift
    Rad3D/Editor/ContentView+Controls.swift
    Rad3D/Home/HomeView.swift
    Rad3D/Editor/Tools/Sketch/SketchTypes.swift
    Rad3D/Editor/Tools/Sketch/SketchDraft.swift
    Rad3D/Editor/Tools/Sketch/SketchMotionAndMeasure.swift
    Rad3D/Editor/Tools/Sketch/ProfileEdit.swift
    Rad3D/Editor/Tools/Sketch/Canvas/SketchSurface+Touches.swift
    Rad3D/Editor/Tools/Sketch/Canvas/SketchSurface+Drawing.swift
    Rad3D/Verification/PlateSession+Verification.swift
    Rad3D/Verification/ContentView+VerifyFlow.swift
    Rad3D/Verification/ContentView+VerifyPerformance.swift
    Rad3D/Verification/ContentView+VerifyBootstrap.swift
    Rad3D/Verification/SketchSurface+Verification.swift
    Rad3D/Editor/Modeling.swift Rad3D/Editor/Tools/Sketch/SketchPrimitives.swift Rad3D/Editor/Tools/Sketch/SketchModel.swift
    Rad3D/DesignSystem/SketchStyle.swift Rad3D/DesignSystem/ToolIcons.swift Rad3D/Editor/WorkspaceControls.swift
    Rad3D/Editor/Tools/Sketch/Canvas/SketchProjection.swift
    Rad3D/Editor/Tools/Sketch/Canvas/SketchRenderer.swift
    Rad3D/DesignSystem/DimensionPad.swift
    Rad3D/DesignSystem/SketchFloatingLayout.swift Rad3D/Licenses/OpenSourceLicenses.swift
    Rad3D/Licenses/OpenSourceLicensesView.swift)
  set(_fixture_default OFF)
  if(CMAKE_OSX_SYSROOT STREQUAL "iphonesimulator" OR CMAKE_OSX_SYSROOT MATCHES "Simulator")
    set(_fixture_default ON)
  endif()
  option(RAD3D_BUNDLE_TEST_FIXTURES "Bundle replay and STEP fixtures in app resources" "${_fixture_default}")
  if(RAD3D_BUNDLE_TEST_FIXTURES)
    set(replay "${PROJECT_SOURCE_DIR}/docs/examples/sketch-drag-v1.json")
    set_source_files_properties("${replay}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    set(stepFixture "${PROJECT_SOURCE_DIR}/docs/examples/inch-plate.step")
    set_source_files_properties("${stepFixture}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    set(stepPairFixture "${PROJECT_SOURCE_DIR}/docs/examples/inch-pair.step")
    set_source_files_properties("${stepPairFixture}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    set(brokenFixture "${PROJECT_SOURCE_DIR}/tests/fixtures/arch-p1.1-broken.rad3d")
    set_source_files_properties("${brokenFixture}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    target_sources(Rad3D PRIVATE "${replay}" "${stepFixture}" "${stepPairFixture}" "${brokenFixture}")
  endif()
  target_sources(Rad3D PRIVATE Rad3D/Adapters/Interaction/SharedDrag.swift Rad3D/Adapters/Interaction/SharedSelection.swift
    Rad3D/Adapters/Interaction/SharedMeasure.swift Rad3D/Adapters/Interaction/SharedMotion.swift Rad3D/Adapters/Interaction/SharedSlot.swift
    Rad3D/Verification/InteropCheck.swift
    Rad3D/Verification/DragReplay.swift)
  target_link_libraries(Rad3D PRIVATE Rad3D::Core rad3d_interaction)
  set_target_properties(Rad3D PROPERTIES
    XCODE_ATTRIBUTE_CLANG_ENABLE_OBJC_ARC YES
    XCODE_ATTRIBUTE_SWIFT_OBJC_BRIDGING_HEADER "${CMAKE_CURRENT_SOURCE_DIR}/Bridge/Rad3DCoreBridge.h")
endif()
