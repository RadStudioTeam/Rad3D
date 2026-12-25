cmake_minimum_required(VERSION 3.25)
project(Rad3D VERSION 1.0.0 LANGUAGES CXX)
include(CTest)

option(RAD3D_INTERACTION_ONLY "Build tablet interaction and replay without OCCT" OFF)
option(RAD3D_ANDROID_CLIENT "Build the minimal Android JNI client bridge" OFF)
add_library(rad3d_interaction STATIC core/interaction/drag.cpp core/interaction/selection.cpp
  core/interaction/motion.cpp core/interaction/sketch_edit.cpp
  core/interaction/recognition.cpp core/interaction/slot.cpp
  core/interaction/solid_interaction.cpp)
target_include_directories(rad3d_interaction PUBLIC core/include)
target_compile_features(rad3d_interaction PUBLIC cxx_std_20)
set_target_properties(rad3d_interaction PROPERTIES POSITION_INDEPENDENT_CODE ON)
# Aggregate initializers omit trailing fields that C++ value-initializes by rule;
# keep all other -Wall -Wextra diagnostics enabled. Target-local so ExternalProject
# OCCT builds are not rebuilt when warning flags change.
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  target_compile_options(rad3d_interaction PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
endif()
if(BUILD_TESTING AND NOT CMAKE_CROSSCOMPILING)
  find_path(RAPIDJSON_INCLUDE_DIR rapidjson/document.h REQUIRED)
  add_executable(rad3d_replay tests/interaction_replay.cpp)
  target_include_directories(rad3d_replay SYSTEM PRIVATE "${RAPIDJSON_INCLUDE_DIR}")
  target_link_libraries(rad3d_replay PRIVATE rad3d_interaction)
  add_test(NAME interaction.replay COMMAND rad3d_replay
    "${CMAKE_CURRENT_SOURCE_DIR}/docs/examples/sketch-drag-v1.json")
  add_executable(rad3d_selection_test tests/interaction_selection.cpp)
  target_link_libraries(rad3d_selection_test PRIVATE rad3d_interaction)
  add_test(NAME interaction.selection COMMAND rad3d_selection_test)
  add_executable(rad3d_motion_test tests/interaction_motion.cpp)
  target_link_libraries(rad3d_motion_test PRIVATE rad3d_interaction)
  add_test(NAME interaction.motion COMMAND rad3d_motion_test)
  add_executable(rad3d_edit_test tests/interaction_edit.cpp)
  target_link_libraries(rad3d_edit_test PRIVATE rad3d_interaction)
  add_test(NAME interaction.edit COMMAND rad3d_edit_test)
  add_executable(rad3d_recognition_test tests/interaction_recognition.cpp)
  target_link_libraries(rad3d_recognition_test PRIVATE rad3d_interaction)
  add_test(NAME interaction.recognition COMMAND rad3d_recognition_test)
  add_executable(rad3d_slot_test tests/interaction_slot.cpp)
  target_link_libraries(rad3d_slot_test PRIVATE rad3d_interaction)
  add_test(NAME interaction.slot COMMAND rad3d_slot_test)
  add_executable(rad3d_solid_test tests/interaction_solid.cpp)
  target_link_libraries(rad3d_solid_test PRIVATE rad3d_interaction)
  add_test(NAME interaction.solid3d COMMAND rad3d_solid_test)
  add_executable(rad3d_interaction_bench tests/interaction_bench.cpp)
  target_link_libraries(rad3d_interaction_bench PRIVATE rad3d_interaction)
endif()
if(RAD3D_INTERACTION_ONLY)
  return()
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
  enable_language(Swift OBJCXX)
  option(RAD3D_UI_PREVIEW "Build the iPad UI without geometry" OFF)
  if(RAD3D_UI_PREVIEW)
    add_subdirectory(apps/ipad)
    return()
  endif()
endif()

find_package(OpenCASCADE 8.0.2 EXACT CONFIG REQUIRED)
message(STATUS "OCCT ${OpenCASCADE_VERSION} at ${OpenCASCADE_DIR}")

find_package(ZLIB REQUIRED)
find_path(RAPIDJSON_INCLUDE_DIR rapidjson/document.h REQUIRED)
add_library(rad3d_core STATIC core/api/c_api.cpp core/geometry/solid.cpp core/document/document.cpp
  core/storage/files.cpp core/storage/archive.cpp core/geometry/sketch.cpp
  core/sketch/constraints.cpp core/sketch/edit_tools.cpp core/geometry/regions.cpp
  core/storage/projects.cpp core/storage/recovery.cpp
  core/geometry/advanced.cpp core/exchange/threemf.cpp core/i18n/i18n.cpp
  core/i18n/strings_core.cpp core/i18n/strings_sketch.cpp core/i18n/strings_features.cpp core/i18n/strings_projects.cpp)
# NDK 27 libc++ still gates std::stop_token behind experimental support. M2
# does not use the asynchronous preview job; host/Apple builds keep it.
if(NOT ANDROID)
  target_sources(rad3d_core PRIVATE core/execution/preview_job.cpp)
endif()
if(WIN32)
  target_sources(rad3d_core PRIVATE core/plugins/plugins.cpp)
endif()
add_library(Rad3D::Core ALIAS rad3d_core)
target_include_directories(rad3d_core PUBLIC core/include)
target_include_directories(rad3d_core SYSTEM PRIVATE "${OpenCASCADE_INCLUDE_DIR}")
target_include_directories(rad3d_core SYSTEM PRIVATE "${RAPIDJSON_INCLUDE_DIR}")
target_link_libraries(rad3d_core PRIVATE TKPrim TKBO TKFillet TKOffset TKDESTEP TKDESTL TKMesh ZLIB::ZLIB)
target_compile_features(rad3d_core PUBLIC cxx_std_20)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  target_compile_options(rad3d_core PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
endif()
if(RAD3D_ANDROID_CLIENT)
  if(NOT ANDROID)
    message(FATAL_ERROR "RAD3D_ANDROID_CLIENT requires the Android NDK toolchain")
  endif()
  find_library(RAD3D_ANDROID_LOG_LIBRARY log REQUIRED)
  add_library(rad3d_android SHARED apps/android/native/rad3d_jni.cpp)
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

if(WIN32 AND NOT CMAKE_CROSSCOMPILING)
  enable_language(RC)
  set(RAD3D_WINDOWS_RESOURCE_HEADER "${CMAKE_CURRENT_SOURCE_DIR}/apps/windows/resource.h")
  set(RAD3D_WINDOWS_RESOURCES "${CMAKE_CURRENT_SOURCE_DIR}/apps/windows/resources")
  configure_file(apps/windows/rad3d.rc.in "${CMAKE_CURRENT_BINARY_DIR}/rad3d.rc" @ONLY)
  add_executable(rad3d_viewer WIN32 apps/windows/main.cpp apps/windows/viewport.cpp apps/windows/panel.cpp apps/windows/files.cpp
    "${CMAKE_CURRENT_BINARY_DIR}/rad3d.rc")
  set_target_properties(rad3d_viewer PROPERTIES OUTPUT_NAME Rad3D
      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/app/${PROJECT_VERSION}")
  target_sources(rad3d_viewer PRIVATE apps/windows/tools.cpp apps/windows/sketch.cpp apps/windows/projects.cpp apps/windows/measure.cpp apps/windows/features.cpp apps/windows/appearance.cpp apps/windows/advanced.cpp apps/windows/i18n_check.cpp)
  target_include_directories(rad3d_viewer PRIVATE core/geometry)
  target_include_directories(rad3d_viewer SYSTEM PRIVATE "${OpenCASCADE_INCLUDE_DIR}")
  target_compile_definitions(rad3d_viewer PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
  target_link_libraries(rad3d_viewer PRIVATE Rad3D::Core TKV3d TKOpenGl comdlg32 gdiplus shlwapi)
  if(MSVC)
    target_compile_options(rad3d_viewer PRIVATE /W4 /utf-8 /permissive-)
    set_property(TARGET rad3d_viewer PROPERTY VS_DEBUGGER_ENVIRONMENT
      "PATH=${OpenCASCADE_BINARY_DIR};%PATH%")
  endif()
endif()

if(BUILD_TESTING)
  option(RAD3D_VIEWER_TEST "Run the desktop OpenGL smoke test with CTest" OFF)
  if(TARGET rad3d_viewer AND RAD3D_VIEWER_TEST)
    add_test(NAME viewer.windows COMMAND rad3d_viewer --smoke)
set_tests_properties(viewer.windows PROPERTIES TIMEOUT 120
      ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${OpenCASCADE_BINARY_DIR}")
    add_test(NAME viewer.i18n COMMAND rad3d_viewer --verify-i18n)
    set_tests_properties(viewer.i18n PROPERTIES TIMEOUT 60
      ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${OpenCASCADE_BINARY_DIR}")
  endif()
  add_executable(rad3d_verify tests/verify.cpp tests/files.cpp tests/tools.cpp tests/sketch.cpp tests/s3.cpp tests/s4.cpp tests/s5.cpp)
  target_sources(rad3d_verify PRIVATE tests/sketch_objects.cpp tests/sketch_style.cpp tests/constraints.cpp tests/constraints_r17.cpp tests/constraints_io.cpp tests/features.cpp tests/features_io.cpp tests/features_projects.cpp tests/advanced.cpp tests/threemf.cpp tests/appearance_io.cpp tests/regions.cpp
    tests/projects.cpp tests/recovery.cpp tests/preview.cpp tests/i18n.cpp)
  target_compile_definitions(rad3d_verify PRIVATE RAD3D_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
  if(TARGET rad3d_example_plugin)
    target_sources(rad3d_verify PRIVATE tests/plugins.cpp)
    target_compile_definitions(rad3d_verify PRIVATE RAD3D_TEST_PLUGINS
      RAD3D_EXAMPLE_PLUGIN="$<TARGET_FILE:rad3d_example_plugin>")
    add_dependencies(rad3d_verify rad3d_example_plugin)
    set(plugin_scenario plugins)
  endif()
  if(MSVC)
    target_compile_options(rad3d_verify PRIVATE /utf-8)
  endif()
  target_link_libraries(rad3d_verify PRIVATE Rad3D::Core)
  foreach(scenario IN ITEMS mobile sketch_api plate step invalid modeling files tools sketch sketch_objects sketch_style constraints constraints_r17 constraints_io features features_io features_projects advanced threemf appearance_io regions s3 s4 s5 projects recovery preview ${plugin_scenario} i18n)
    add_test(NAME geometry.${scenario} COMMAND rad3d_verify ${scenario})
    if(WIN32)
      set_tests_properties(geometry.${scenario} PROPERTIES ENVIRONMENT_MODIFICATION
        "PATH=path_list_prepend:${OpenCASCADE_BINARY_DIR}")
    endif()
  endforeach()
  add_executable(rad3d_step_import_test tests/step_import.cpp)
  target_link_libraries(rad3d_step_import_test PRIVATE Rad3D::Core)
  target_compile_definitions(rad3d_step_import_test PRIVATE
    RAD3D_STEP_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/docs/examples/inch-plate.step"
    RAD3D_STEP_PAIR_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/docs/examples/inch-pair.step")
  add_test(NAME geometry.step_import COMMAND rad3d_step_import_test)
  foreach(beta_suite IN ITEMS beta_geometry beta_storage beta_sketch beta_c_api)
    add_executable(rad3d_${beta_suite}_test tests/${beta_suite}.cpp)
    target_link_libraries(rad3d_${beta_suite}_test PRIVATE Rad3D::Core rad3d_interaction)
    target_include_directories(rad3d_${beta_suite}_test SYSTEM PRIVATE
      "${OpenCASCADE_INCLUDE_DIR}" "${RAPIDJSON_INCLUDE_DIR}")
    target_compile_definitions(rad3d_${beta_suite}_test PRIVATE
      RAD3D_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures"
      RAD3D_STEP_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/docs/examples/inch-plate.step"
      RAD3D_STEP_PAIR_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/docs/examples/inch-pair.step")
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
      target_compile_options(rad3d_${beta_suite}_test PRIVATE
        -Wall -Wextra -Wno-missing-field-initializers)
    endif()
    add_test(NAME geometry.${beta_suite} COMMAND rad3d_${beta_suite}_test)
  endforeach()
endif()
