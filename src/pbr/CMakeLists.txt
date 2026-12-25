# paperboat_pbr (paperboat::pbr): the Paperboat container, .pbr, and its results kind (docs/pbr/), held byte for byte
# to the conformance fixtures (tests/pbr_test.cpp). It ships in paperboat-devel; it needs nothing else of paperboat but
# paperboat::files, which it brings, so another project builds it alone from this folder (Simplicial: FetchContent at a
# paperboat commit with SOURCE_SUBDIR src/pbr). toml++ reads the manifest and the kinds registry; nlohmann_json the undo records; miniz deflates and
# inflates; the zip is its own.
cmake_minimum_required(VERSION 3.25)
project(paperboat_pbr LANGUAGES C CXX)
include(GNUInstallDirs)

set(_pbr_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

include(FetchContent)
include("${_pbr_root}/cmake/pins.cmake")
if(NOT TARGET tomlplusplus::tomlplusplus)  # paperboat's, or the project's that builds it, else the same pinned release
  paperboat_url(toml_url TOML)
  FetchContent_Declare(tomlplusplus
    URL ${toml_url}
    URL_HASH SHA256=${PAPERBOAT_TOML_SHA256}
    FIND_PACKAGE_ARGS 3.5)
  FetchContent_MakeAvailable(tomlplusplus)
endif()
if(NOT TARGET nlohmann_json::nlohmann_json)  # the same, for the undo records' JSON
  paperboat_url(json_url JSON)
  FetchContent_Declare(nlohmann_json
    URL ${json_url}
    URL_HASH SHA256=${PAPERBOAT_JSON_SHA256}
    FIND_PACKAGE_ARGS 3.11)
  FetchContent_MakeAvailable(nlohmann_json)
endif()
if(NOT TARGET paperboat_files)  # its files are opened beneath their folder (src/files)
  add_subdirectory("${_pbr_root}/src/files" "${CMAKE_CURRENT_BINARY_DIR}/files")
endif()
# miniz (MIT): its single-file release, compiled into the library; only its deflate and inflate are used.
paperboat_url(miniz_url MINIZ)
FetchContent_Declare(paperboat_miniz
  URL ${miniz_url}
  URL_HASH SHA256=${PAPERBOAT_MINIZ_SHA256}
  DOWNLOAD_EXTRACT_TIMESTAMP ON
  SOURCE_SUBDIR "cmake/do-not-build")
FetchContent_MakeAvailable(paperboat_miniz)
set(_pbr_miniz_options MINIZ_NO_ARCHIVE_APIS MINIZ_NO_STDIO MINIZ_NO_TIME MINIZ_NO_ZLIB_COMPATIBLE_NAMES)
add_library(paperboat_pbr_miniz OBJECT "${paperboat_miniz_SOURCE_DIR}/miniz.c")
target_compile_definitions(paperboat_pbr_miniz PRIVATE ${_pbr_miniz_options})
set_target_properties(paperboat_pbr_miniz PROPERTIES POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)

# The kinds registry (docs/pbr/kinds/<kind>.toml), embedded: the library reads its kinds from it, and works alone.
file(GLOB PAPERBOAT_PBR_KIND_TOMLS CONFIGURE_DEPENDS "${_pbr_root}/docs/pbr/kinds/*.toml")
set(PBR_KIND_FILES "")
foreach(kind_file IN LISTS PAPERBOAT_PBR_KIND_TOMLS)
  get_filename_component(kind_name "${kind_file}" NAME_WE)
  file(READ "${kind_file}" kind_text)
  string(APPEND PBR_KIND_FILES "    {\"${kind_name}\", R\"pbkind(${kind_text})pbkind\"},\n")
endforeach()
configure_file(kinds.cpp.in "${CMAKE_CURRENT_BINARY_DIR}/kinds_registry.cpp" @ONLY)

# Its headers, include/paperboat/pbr/, copied to the build so a project that builds it sees them and no other of
# paperboat's.
foreach(header pbr.hpp results.hpp convert.hpp client.hpp relay.hpp service_writer.hpp)
  configure_file("${_pbr_root}/include/paperboat/pbr/${header}" "${CMAKE_CURRENT_BINARY_DIR}/include/paperboat/pbr/${header}"
    COPYONLY)
endforeach()

if(NOT DEFINED PAPERBOAT_LIB_TYPE)
  set(PAPERBOAT_LIB_TYPE STATIC)
endif()
add_library(paperboat_pbr ${PAPERBOAT_LIB_TYPE}
  client.cpp
  container.cpp
  convert.cpp
  dsres.cpp
  edit.cpp
  kinds.cpp
  manifest.cpp
  numbers.cpp
  ops.cpp
  relay.cpp
  results.cpp
  secrets.cpp
  service_writer.cpp
  sha256.cpp
  text.cpp
  value.cpp
  writer.cpp
  zip.cpp
  "${CMAKE_CURRENT_BINARY_DIR}/kinds_registry.cpp"
  $<TARGET_OBJECTS:paperboat_pbr_miniz>)
if(NOT TARGET paperboat::pbr)  # a build that also finds Simplicial's SDK of before the move has that one's
  add_library(paperboat::pbr ALIAS paperboat_pbr)
endif()
set_target_properties(paperboat_pbr PROPERTIES EXPORT_NAME pbr)
target_compile_features(paperboat_pbr PUBLIC cxx_std_20)
target_include_directories(paperboat_pbr PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_include_directories(paperboat_pbr PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(paperboat_pbr SYSTEM PRIVATE "${paperboat_miniz_SOURCE_DIR}")
target_compile_definitions(paperboat_pbr PRIVATE ${_pbr_miniz_options})
target_link_libraries(paperboat_pbr PUBLIC paperboat_files PRIVATE $<BUILD_INTERFACE:tomlplusplus::tomlplusplus>
  $<BUILD_INTERFACE:nlohmann_json::nlohmann_json>)
if(TARGET paperboat_warnings)
  target_link_libraries(paperboat_pbr PRIVATE $<BUILD_INTERFACE:paperboat_warnings>)
endif()
