# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
# Domain source registries aggregated by the existing static libraries.
# Keep core/src private: only core/include is exposed through Rad3D::Core.
set(RAD3D_INTERACTION_SOURCES
  core/src/interaction/drag.cpp
  core/src/interaction/selection.cpp
  core/src/interaction/motion.cpp
  core/src/interaction/sketch_edit.cpp
  core/src/interaction/recognition.cpp
  core/src/interaction/slot.cpp
  core/src/interaction/solid_interaction.cpp)

set(RAD3D_API_SOURCES
  core/src/api/c_api.cpp)
set(RAD3D_DOCUMENT_SOURCES
  core/src/document/document.cpp
  core/src/document/dependencies.cpp
  core/src/document/references.cpp
  core/src/document/repair.cpp)
set(RAD3D_EXECUTION_SOURCES
  core/src/execution/preview_job.cpp)
set(RAD3D_GEOMETRY_SOURCES
  core/src/geometry/topology.cpp
  core/src/geometry/solid.cpp
  core/src/geometry/sketch.cpp
  core/src/geometry/regions.cpp
  core/src/geometry/advanced.cpp)
set(RAD3D_I18N_SOURCES
  core/src/i18n/i18n.cpp
  core/src/i18n/strings_core.cpp
  core/src/i18n/strings_sketch.cpp
  core/src/i18n/strings_features.cpp
  core/src/i18n/strings_projects.cpp)
set(RAD3D_PLUGIN_SOURCES
  core/src/plugins/plugins.cpp)
set(RAD3D_SKETCH_SOURCES
  core/src/sketch/constraints.cpp
  core/src/sketch/edit_tools.cpp)
set(RAD3D_STORAGE_SOURCES
  core/src/storage/files.cpp
  core/src/storage/archive.cpp
  core/src/storage/projects.cpp
  core/src/storage/recovery.cpp)
set(RAD3D_EXCHANGE_SOURCES
  core/src/exchange/threemf.cpp)
set(RAD3D_TRANSACTION_SOURCES
  core/src/execution/plan.cpp
  core/src/execution/transaction.cpp
  core/src/execution/modeling.cpp)
set(RAD3D_CORE_SOURCES
  ${RAD3D_TRANSACTION_SOURCES}
  ${RAD3D_API_SOURCES}
  ${RAD3D_DOCUMENT_SOURCES}
  ${RAD3D_GEOMETRY_SOURCES}
  ${RAD3D_SKETCH_SOURCES}
  ${RAD3D_STORAGE_SOURCES}
  ${RAD3D_EXCHANGE_SOURCES}
  ${RAD3D_I18N_SOURCES})

function(rad3d_add_interaction)
  add_library(rad3d_interaction STATIC ${RAD3D_INTERACTION_SOURCES})
  target_include_directories(rad3d_interaction PUBLIC core/include)
  target_compile_features(rad3d_interaction PUBLIC cxx_std_20)
  set_target_properties(rad3d_interaction PROPERTIES POSITION_INDEPENDENT_CODE ON)
  # Aggregate initializers omit trailing fields that C++ value-initializes by rule;
  # keep all other -Wall -Wextra diagnostics enabled. Target-local so ExternalProject
  # OCCT builds are not rebuilt when warning flags change.
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    target_compile_options(rad3d_interaction PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
  endif()
endfunction()

function(rad3d_add_core)
  add_library(rad3d_core STATIC ${RAD3D_CORE_SOURCES})
  # NDK 27 libc++ still gates std::stop_token behind experimental support. M2
  # does not use the asynchronous preview job; host/Apple builds keep it.
  if(NOT ANDROID)
    target_sources(rad3d_core PRIVATE ${RAD3D_EXECUTION_SOURCES})
  endif()
  if(WIN32)
    target_sources(rad3d_core PRIVATE ${RAD3D_PLUGIN_SOURCES})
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
endfunction()
