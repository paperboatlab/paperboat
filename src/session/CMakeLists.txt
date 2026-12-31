# paperboat_session (paperboat::session): the entry a C++ app server or station holds in paperboatd's list of what runs
# (tests/holds_test.cpp). It ships in paperboat-devel; it needs nothing else of paperboat, so another project builds it
# alone from this folder (Simplicial: from the paperboat commit it takes src/pbr from). nlohmann_json is in its API.
cmake_minimum_required(VERSION 3.25)
project(paperboat_session LANGUAGES CXX)
include(GNUInstallDirs)

set(_session_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

if(NOT TARGET nlohmann_json::nlohmann_json)  # paperboat's, or the project's that builds it, else the same pinned release
  include(FetchContent)
  include("${_session_root}/cmake/pins.cmake")
  paperboat_url(json_url JSON)
  FetchContent_Declare(nlohmann_json
    URL ${json_url}
    URL_HASH SHA256=${PAPERBOAT_JSON_SHA256}
    FIND_PACKAGE_ARGS 3.11)
  FetchContent_MakeAvailable(nlohmann_json)
endif()
find_package(Threads REQUIRED)

# Its header, copied to the build so a project that builds it sees it and no other of paperboat's.
configure_file("${_session_root}/include/paperboat/session/session.hpp"
  "${CMAKE_CURRENT_BINARY_DIR}/include/paperboat/session/session.hpp" COPYONLY)

if(NOT DEFINED PAPERBOAT_LIB_TYPE)
  set(PAPERBOAT_LIB_TYPE STATIC)
endif()
add_library(paperboat_session ${PAPERBOAT_LIB_TYPE} session.cpp)
if(NOT TARGET paperboat::session)
  add_library(paperboat::session ALIAS paperboat_session)
endif()
set_target_properties(paperboat_session PROPERTIES EXPORT_NAME session)
target_compile_features(paperboat_session PUBLIC cxx_std_20)
target_include_directories(paperboat_session PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_link_libraries(paperboat_session PUBLIC $<BUILD_INTERFACE:nlohmann_json::nlohmann_json> PRIVATE Threads::Threads)
if(TARGET paperboat_warnings)
  target_link_libraries(paperboat_session PRIVATE $<BUILD_INTERFACE:paperboat_warnings>)
endif()
