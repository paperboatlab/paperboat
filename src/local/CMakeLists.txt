# paperboat_local (paperboat::local): whose a connection within this computer is, for a server that answers its own user's
# programs (tests/local_test.cpp). It ships in paperboat-devel; it needs nothing else at all, so another project builds it
# alone from this folder, at a paperboat commit.
cmake_minimum_required(VERSION 3.25)
project(paperboat_local LANGUAGES CXX)
include(GNUInstallDirs)

# Its header, copied to the build so a project that builds it sees it and no other of paperboat's.
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/../../include/paperboat/local/local.hpp"
  "${CMAKE_CURRENT_BINARY_DIR}/include/paperboat/local/local.hpp" COPYONLY)

if(NOT DEFINED PAPERBOAT_LIB_TYPE)
  set(PAPERBOAT_LIB_TYPE STATIC)
endif()
add_library(paperboat_local ${PAPERBOAT_LIB_TYPE} local.cpp)
if(NOT TARGET paperboat::local)  # a build that also finds Simplicial's SDK has that one's
  add_library(paperboat::local ALIAS paperboat_local)
endif()
set_target_properties(paperboat_local PROPERTIES EXPORT_NAME local)
target_compile_features(paperboat_local PUBLIC cxx_std_20)
target_include_directories(paperboat_local PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
if(TARGET paperboat_warnings)
  target_link_libraries(paperboat_local PRIVATE $<BUILD_INTERFACE:paperboat_warnings>)
endif()
