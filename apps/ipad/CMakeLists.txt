add_executable(Rad3DiPad MACOSX_BUNDLE Rad3D/Rad3DApp.swift)
set_target_properties(Rad3DiPad PROPERTIES
  XCODE_GENERATE_SCHEME YES
  XCODE_ATTRIBUTE_SWIFT_VERSION "5.0"
  XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "2"
  XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "org.rad3d.ipad"
  XCODE_ATTRIBUTE_GENERATE_INFOPLIST_FILE YES
  XCODE_ATTRIBUTE_MARKETING_VERSION "0.1.0"
  XCODE_ATTRIBUTE_CURRENT_PROJECT_VERSION "1"
  XCODE_ATTRIBUTE_INFOPLIST_KEY_UISupportedInterfaceOrientations "UIInterfaceOrientationPortrait UIInterfaceOrientationPortraitUpsideDown UIInterfaceOrientationLandscapeLeft UIInterfaceOrientationLandscapeRight"
  XCODE_ATTRIBUTE_INFOPLIST_KEY_UILaunchScreen_Generation YES
  XCODE_ATTRIBUTE_INFOPLIST_KEY_UIApplicationSceneManifest_Generation YES
  MACOSX_BUNDLE_BUNDLE_VERSION 1
  MACOSX_BUNDLE_SHORT_VERSION_STRING "0.1.0")
if(RAD3D_UI_PREVIEW)
  set_target_properties(Rad3DiPad PROPERTIES
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "org.rad3d.ipad.preview"
    XCODE_ATTRIBUTE_SWIFT_ACTIVE_COMPILATION_CONDITIONS "UI_PREVIEW")
else()
  target_sources(Rad3DiPad PRIVATE Bridge/Rad3DCoreBridge.mm Viewport/Viewport.swift
    Rad3D/Modeling.swift Rad3D/SketchModel.swift Rad3D/WorkspaceControls.swift)
  set(replay "${PROJECT_SOURCE_DIR}/docs/examples/sketch-drag-v1.json")
  set_source_files_properties("${replay}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  set(stepFixture "${PROJECT_SOURCE_DIR}/docs/examples/inch-plate.step")
  set_source_files_properties("${stepFixture}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  set(stepPairFixture "${PROJECT_SOURCE_DIR}/docs/examples/inch-pair.step")
  set_source_files_properties("${stepPairFixture}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  target_sources(Rad3DiPad PRIVATE Rad3D/SharedDrag.swift Rad3D/SharedSelection.swift
    Rad3D/SharedMeasure.swift Rad3D/SharedMotion.swift Rad3D/SharedSlot.swift
    Rad3D/InteropCheck.swift
    Rad3D/DragReplay.swift "${replay}" "${stepFixture}" "${stepPairFixture}")
  target_link_libraries(Rad3DiPad PRIVATE Rad3D::Core rad3d_interaction)
  set_target_properties(Rad3DiPad PROPERTIES
    XCODE_ATTRIBUTE_CLANG_ENABLE_OBJC_ARC YES
    XCODE_ATTRIBUTE_SWIFT_OBJC_BRIDGING_HEADER "${CMAKE_CURRENT_SOURCE_DIR}/Bridge/Rad3DCoreBridge.h")
endif()
