# paperboat_shares (paperboat::shares): the running `paperboat share` of a folder, found by its socket, a request passed
# on to it, its event stream and its WebSocket (tests/shares_test.cpp): what paperboat-collab's share.ts does for the Node apps, for a C++ server. It
# ships in paperboat-devel; it needs nothing else of paperboat, so another project builds it alone from this folder, at a
# paperboat commit. cpp-httplib and nlohmann_json it downloads, unless the project has them.
cmake_minimum_required(VERSION 3.25)
project(paperboat_shares LANGUAGES CXX)
include(GNUInstallDirs)

set(_shares_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

include(FetchContent)
include("${_shares_root}/cmake/pins.cmake")
if(NOT TARGET nlohmann_json::nlohmann_json)  # paperboat's, or the project's that builds it, else the same pinned release
  paperboat_url(json_url JSON)
  FetchContent_Declare(nlohmann_json
    URL ${json_url}
    URL_HASH SHA256=${PAPERBOAT_JSON_SHA256}
    FIND_PACKAGE_ARGS 3.11)
  FetchContent_MakeAvailable(nlohmann_json)
endif()
include("${_shares_root}/cmake/httplib.cmake")
find_package(Threads REQUIRED)

# Its header, copied to the build so a project that builds it sees it and no other of paperboat's.
configure_file("${_shares_root}/include/paperboat/shares/shares.hpp"
  "${CMAKE_CURRENT_BINARY_DIR}/include/paperboat/shares/shares.hpp" COPYONLY)

if(NOT DEFINED PAPERBOAT_LIB_TYPE)
  set(PAPERBOAT_LIB_TYPE STATIC)
endif()
add_library(paperboat_shares ${PAPERBOAT_LIB_TYPE} shares.cpp "${_shares_root}/src/lib/sha256.cpp"
  "${_shares_root}/src/pbr/sha256.cpp")
if(NOT TARGET paperboat::shares)
  add_library(paperboat::shares ALIAS paperboat_shares)
endif()
set_target_properties(paperboat_shares PROPERTIES EXPORT_NAME shares)
target_compile_features(paperboat_shares PUBLIC cxx_std_20)
target_include_directories(paperboat_shares PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_include_directories(paperboat_shares PRIVATE "${_shares_root}/include")
target_link_libraries(paperboat_shares PRIVATE $<BUILD_INTERFACE:paperboat_httplib>
  $<BUILD_INTERFACE:nlohmann_json::nlohmann_json> Threads::Threads)
if(TARGET paperboat_warnings)
  target_link_libraries(paperboat_shares PRIVATE $<BUILD_INTERFACE:paperboat_warnings>)
endif()
