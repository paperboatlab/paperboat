# paperboat_files (paperboat::files): files opened beneath a folder and never through a link, for what works in a folder others
# write in too (tests/files_test.cpp). paperboat_pbr opens its files with it. It ships in paperboat-devel; it needs nothing
# else at all, so another project builds it alone from this folder (Articula: at a paperboat commit), or gets it with src/pbr
# (Simplicial).
cmake_minimum_required(VERSION 3.25)
project(paperboat_files LANGUAGES CXX)
include(GNUInstallDirs)

# Its headers, copied to the build so a project that builds it sees them and no other of paperboat's.
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/../../include/paperboat/files/files.hpp"
  "${CMAKE_CURRENT_BINARY_DIR}/include/paperboat/files/files.hpp" COPYONLY)
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/../../include/paperboat/files/drop.hpp"
  "${CMAKE_CURRENT_BINARY_DIR}/include/paperboat/files/drop.hpp" COPYONLY)

if(NOT DEFINED PAPERBOAT_LIB_TYPE)
  set(PAPERBOAT_LIB_TYPE STATIC)
endif()
add_library(paperboat_files ${PAPERBOAT_LIB_TYPE} files.cpp drop.cpp)
if(NOT TARGET paperboat::files)  # a build that also finds Simplicial's SDK has that one's
  add_library(paperboat::files ALIAS paperboat_files)
endif()
set_target_properties(paperboat_files PROPERTIES EXPORT_NAME files)
target_compile_features(paperboat_files PUBLIC cxx_std_20)
target_include_directories(paperboat_files PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
if(TARGET paperboat_warnings)
  target_link_libraries(paperboat_files PRIVATE $<BUILD_INTERFACE:paperboat_warnings>)
endif()
