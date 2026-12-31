# paperboat_trash (paperboat::trash): the trash every Paperboat app writes, in C++, as the kit's trash-server.js has it for the
# servers in Node (tests/trash_test.cpp). It ships in paperboat-devel; it needs nothing else of paperboat but
# paperboat::files, which it brings, so another project builds it alone from this folder (Simplicial: from the paperboat commit it takes src/pbr from). nlohmann_json is in its API.
cmake_minimum_required(VERSION 3.25)
project(paperboat_trash LANGUAGES CXX)
include(GNUInstallDirs)

set(_trash_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

if(NOT TARGET nlohmann_json::nlohmann_json)  # paperboat's, or the project's that builds it, else the same pinned release
  include(FetchContent)
  include("${_trash_root}/cmake/pins.cmake")
  paperboat_url(json_url JSON)
  FetchContent_Declare(nlohmann_json
    URL ${json_url}
    URL_HASH SHA256=${PAPERBOAT_JSON_SHA256}
    FIND_PACKAGE_ARGS 3.11)
  FetchContent_MakeAvailable(nlohmann_json)
endif()

# Its header, copied to the build so a project that builds it sees it and no other of paperboat's.
configure_file("${_trash_root}/include/paperboat/trash/trash.hpp" "${CMAKE_CURRENT_BINARY_DIR}/include/paperboat/trash/trash.hpp" COPYONLY)

if(NOT DEFINED PAPERBOAT_LIB_TYPE)
  set(PAPERBOAT_LIB_TYPE STATIC)
endif()
add_library(paperboat_trash ${PAPERBOAT_LIB_TYPE} remove.cpp trash.cpp)
if(NOT TARGET paperboat::trash)  # a build that also finds Simplicial's SDK has that one's
  add_library(paperboat::trash ALIAS paperboat_trash)
endif()
set_target_properties(paperboat_trash PROPERTIES EXPORT_NAME trash)
target_compile_features(paperboat_trash PUBLIC cxx_std_20)
target_include_directories(paperboat_trash PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_link_libraries(paperboat_trash PUBLIC $<BUILD_INTERFACE:nlohmann_json::nlohmann_json>)
if(NOT WIN32)  # Delete and Restore move beneath the folder (src/files)
  if(NOT TARGET paperboat_files)
    add_subdirectory("${_trash_root}/src/files" "${CMAKE_CURRENT_BINARY_DIR}/files")
  endif()
  target_link_libraries(paperboat_trash PRIVATE paperboat_files)
endif()
if(TARGET paperboat_warnings)
  target_link_libraries(paperboat_trash PRIVATE $<BUILD_INTERFACE:paperboat_warnings>)
endif()
