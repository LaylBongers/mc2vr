# The asset packager alone, for the build host (docs/build.md "Asset packager"): the top-level win32
# configure configures this natively into <build>/host and builds it, to pack mc2vr.wad. Through
# src/assets' parent-project interface (the library only), plus src/packager: never the library's
# standalone extras (unit tests, the optional GTK4 editor), so the wad build depends on nothing else.
cmake_minimum_required(VERSION 3.25)
project(mc2vr_host_packager LANGUAGES C CXX)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
get_filename_component(_repo ${CMAKE_CURRENT_SOURCE_DIR}/../.. ABSOLUTE)
add_subdirectory(${_repo}/src/assets ${CMAKE_BINARY_DIR}/assets)
add_subdirectory(${_repo}/src/packager ${CMAKE_BINARY_DIR}/packager)
