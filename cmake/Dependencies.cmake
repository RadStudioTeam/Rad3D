function(rad3d_find_core_dependencies)
  find_package(OpenCASCADE 8.0.2 EXACT CONFIG REQUIRED)
  message(STATUS "OCCT ${OpenCASCADE_VERSION} at ${OpenCASCADE_DIR}")

  find_package(ZLIB REQUIRED)
  find_path(RAPIDJSON_INCLUDE_DIR rapidjson/document.h REQUIRED)

  foreach(rad3d_var IN ITEMS OpenCASCADE_VERSION OpenCASCADE_INCLUDE_DIR OpenCASCADE_BINARY_DIR)
    if(DEFINED ${rad3d_var})
      set(${rad3d_var} "${${rad3d_var}}" PARENT_SCOPE)
    endif()
  endforeach()
endfunction()
