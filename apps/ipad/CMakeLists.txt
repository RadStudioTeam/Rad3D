set(ipad_version "0.0.1")
add_executable(Rad3D MACOSX_BUNDLE Rad3D/Rad3DApp.swift)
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
  XCODE_ATTRIBUTE_CURRENT_PROJECT_VERSION "1"
  XCODE_ATTRIBUTE_INFOPLIST_KEY_UISupportedInterfaceOrientations "UIInterfaceOrientationPortrait UIInterfaceOrientationPortraitUpsideDown UIInterfaceOrientationLandscapeLeft UIInterfaceOrientationLandscapeRight"
  XCODE_ATTRIBUTE_INFOPLIST_KEY_UILaunchScreen_Generation YES
  XCODE_ATTRIBUTE_INFOPLIST_KEY_UIApplicationSceneManifest_Generation YES
  MACOSX_BUNDLE_BUNDLE_VERSION 1
  MACOSX_BUNDLE_SHORT_VERSION_STRING "${ipad_version}")
if(RAD3D_UI_PREVIEW)
  set_target_properties(Rad3D PROPERTIES
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "org.rad3d.ipad.preview"
    XCODE_ATTRIBUTE_SWIFT_ACTIVE_COMPILATION_CONDITIONS "UI_PREVIEW")
else()
  set_target_properties(Rad3D PROPERTIES
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Resources/Info.plist.in")
  set(catalogs Resources/Files.xcstrings Resources/InfoPlist.xcstrings)
  set_source_files_properties(${catalogs} PROPERTIES MACOSX_PACKAGE_LOCATION Resources
    XCODE_EXPLICIT_FILE_TYPE text.json.xcstrings)
  target_sources(Rad3D PRIVATE ${catalogs} Rad3D/FileText.swift Rad3D/FileIntake.swift)
  target_sources(Rad3D PRIVATE Bridge/Rad3DCoreBridge.mm
    Viewport/ViewportTypes.swift
    Viewport/Viewport.swift
    Viewport/PlateView+Selection.swift
    Viewport/PlateView+Verification.swift
    Rad3D/Session/ProjectStorage.swift
    Rad3D/Session/PlateSession.swift
    Rad3D/Views/ContentView+Files.swift
    Rad3D/Views/ContentView+Sketch.swift
    Rad3D/Views/ContentView+Modeling.swift
    Rad3D/Views/ContentView+Controls.swift
    Rad3D/HomeView.swift
    Rad3D/Sketch/SketchTypes.swift
    Rad3D/Sketch/SketchDraft.swift
    Rad3D/Sketch/SketchMotionAndMeasure.swift
    Rad3D/Sketch/ProfileEdit.swift
    Rad3D/Sketch/SketchSurface+Touches.swift
    Rad3D/Sketch/SketchSurface+Drawing.swift
    Rad3D/Verification/PlateSession+Verification.swift
    Rad3D/Verification/ContentView+VerifyFlow.swift
    Rad3D/Verification/ContentView+VerifyPerformance.swift
    Rad3D/Verification/ContentView+VerifyBootstrap.swift
    Rad3D/Verification/SketchSurface+Verification.swift
    Rad3D/Modeling.swift Rad3D/SketchPrimitives.swift Rad3D/SketchModel.swift
    Rad3D/SketchStyle.swift Rad3D/ToolIcons.swift Rad3D/WorkspaceControls.swift
    Rad3D/SketchFloatingLayout.swift Rad3D/OpenSourceLicenses.swift)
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
    target_sources(Rad3D PRIVATE "${replay}" "${stepFixture}" "${stepPairFixture}")
  endif()
  target_sources(Rad3D PRIVATE Rad3D/SharedDrag.swift Rad3D/SharedSelection.swift
    Rad3D/SharedMeasure.swift Rad3D/SharedMotion.swift Rad3D/SharedSlot.swift
    Rad3D/InteropCheck.swift
    Rad3D/DragReplay.swift)
  target_link_libraries(Rad3D PRIVATE Rad3D::Core rad3d_interaction)
  set_target_properties(Rad3D PROPERTIES
    XCODE_ATTRIBUTE_CLANG_ENABLE_OBJC_ARC YES
    XCODE_ATTRIBUTE_SWIFT_OBJC_BRIDGING_HEADER "${CMAKE_CURRENT_SOURCE_DIR}/Bridge/Rad3DCoreBridge.h")
endif()
