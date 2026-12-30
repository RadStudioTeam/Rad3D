# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
cmake_minimum_required(VERSION 3.25)
project(Rad3D VERSION 1.0.0 LANGUAGES CXX)
include(CTest)

option(RAD3D_INTERACTION_ONLY "Build tablet interaction and replay without OCCT" OFF)
option(RAD3D_ANDROID_CLIENT "Build the minimal Android JNI client bridge" OFF)

include(cmake/Dependencies.cmake)
include(cmake/Core.cmake)
include(cmake/Platforms.cmake)
include(cmake/Tests.cmake)

rad3d_add_interaction()
if(BUILD_TESTING AND NOT CMAKE_CROSSCOMPILING)
  rad3d_add_interaction_tests()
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

rad3d_find_core_dependencies()
rad3d_add_core()
rad3d_add_platform_targets()
if(WIN32 AND NOT CMAKE_CROSSCOMPILING)
  enable_language(RC)
  rad3d_add_windows_targets()
endif()
if(BUILD_TESTING)
  rad3d_add_tests()
endif()
