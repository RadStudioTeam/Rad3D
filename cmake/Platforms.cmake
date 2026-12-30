# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
function(rad3d_add_platform_targets)
  if(RAD3D_ANDROID_CLIENT)
    if(NOT ANDROID)
      message(FATAL_ERROR "RAD3D_ANDROID_CLIENT requires the Android NDK toolchain")
    endif()
    find_library(RAD3D_ANDROID_LOG_LIBRARY log REQUIRED)
    add_library(rad3d_android SHARED apps/android/app/src/main/cpp/rad3d_jni.cpp)
    target_include_directories(rad3d_android SYSTEM PRIVATE "${RAPIDJSON_INCLUDE_DIR}")
    target_link_libraries(rad3d_android PRIVATE Rad3D::Core rad3d_interaction
      ${RAD3D_ANDROID_LOG_LIBRARY})
    target_compile_options(rad3d_android PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    add_subdirectory(apps/ipad)
  endif()
  if(MSVC)
    target_compile_options(rad3d_core PRIVATE /W4 /permissive- /utf-8)
  endif()

  # R21 restricted plugin API prototype: development-only example plugin DLL.
  # The plugin only includes core/include/rad3d/plugins.hpp (C ABI table) and does
  # not link rad3d_core. Built with the default ALL target into build/.../Release.
  if(WIN32 AND NOT CMAKE_CROSSCOMPILING)
    add_library(rad3d_example_plugin SHARED plugins/example/example_plugin.cpp)
    target_include_directories(rad3d_example_plugin PRIVATE core/include)
    target_compile_features(rad3d_example_plugin PRIVATE cxx_std_20)
    target_compile_definitions(rad3d_example_plugin PRIVATE RAD3D_PLUGIN_BUILD)
    set_target_properties(rad3d_example_plugin PROPERTIES
        OUTPUT_NAME "rad3d_example_plugin"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
    if(MSVC)
      target_compile_options(rad3d_example_plugin PRIVATE /W4 /permissive- /utf-8)
    endif()
  endif()

endfunction()

function(rad3d_add_windows_targets)
  set(RAD3D_WINDOWS_RESOURCE_HEADER "${CMAKE_CURRENT_SOURCE_DIR}/apps/windows/resource.h")
  set(RAD3D_WINDOWS_RESOURCES "${CMAKE_CURRENT_SOURCE_DIR}/apps/windows/resources")
  configure_file(apps/windows/rad3d.rc.in "${CMAKE_CURRENT_BINARY_DIR}/rad3d.rc" @ONLY)
  add_executable(rad3d_viewer WIN32 apps/windows/main.cpp apps/windows/viewport.cpp apps/windows/panel.cpp apps/windows/files.cpp
    "${CMAKE_CURRENT_BINARY_DIR}/rad3d.rc")
  set_target_properties(rad3d_viewer PROPERTIES OUTPUT_NAME Rad3D
      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app/${PROJECT_VERSION}")
  target_sources(rad3d_viewer PRIVATE apps/windows/tools.cpp apps/windows/sketch.cpp apps/windows/projects.cpp apps/windows/measure.cpp apps/windows/features.cpp apps/windows/appearance.cpp apps/windows/advanced.cpp apps/windows/i18n_check.cpp)
  target_include_directories(rad3d_viewer PRIVATE core/src/geometry)
  target_include_directories(rad3d_viewer SYSTEM PRIVATE "${OpenCASCADE_INCLUDE_DIR}")
  target_compile_definitions(rad3d_viewer PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
  target_link_libraries(rad3d_viewer PRIVATE Rad3D::Core TKV3d TKOpenGl comdlg32 gdiplus shlwapi)
  if(MSVC)
    target_compile_options(rad3d_viewer PRIVATE /W4 /utf-8 /permissive-)
    set_property(TARGET rad3d_viewer PROPERTY VS_DEBUGGER_ENVIRONMENT
      "PATH=${OpenCASCADE_BINARY_DIR};%PATH%")
  endif()
endfunction()
