# paperboat_pbr (paperboat::pbr): the Paperboat container, .pbr, and its results kind (docs/pbr/), held byte for byte
# to the conformance fixtures (tests/pbr_test.cpp). It ships in paperboat-devel; it needs nothing else of paperboat, so
# another project builds it alone from this folder (Simplicial: FetchContent at a paperboat commit with SOURCE_SUBDIR
# src/pbr). toml++ reads the manifest and the kinds registry; nlohmann_json the undo records; miniz deflates and
# inflates; the zip is its own.
cmake_minimum_required(VERSION 3.25)
project(paperboat_pbr LANGUAGES C CXX)
include(GNUInstallDirs)

set(_pbr_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

include(FetchContent)
if(NOT TARGET tomlplusplus::tomlplusplus)  # paperboat's, or the project's that builds it, else the same pinned release
  FetchContent_Declare(tomlplusplus
    URL https://github.com/marzer/tomlplusplus/archive/refs/tags/v3.5.1.tar.gz
    URL_HASH SHA256=4821c769370a6489b6a37814f16f3769eee0f2e733a5c129d5d99e2515a95c2b
    FIND_PACKAGE_ARGS 3.5)
  FetchContent_MakeAvailable(tomlplusplus)
endif()
if(NOT TARGET nlohmann_json::nlohmann_json)  # the same, for the undo records' JSON
  FetchContent_Declare(nlohmann_json
    URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
    URL_HASH SHA256=42f6e95cad6ec532fd372391373363b62a14af6d771056dbfc86160e6dfff7aa
    FIND_PACKAGE_ARGS 3.11)
  FetchContent_MakeAvailable(nlohmann_json)
endif()
# miniz (MIT): its single-file release, compiled into the library; only its deflate and inflate are used.
FetchContent_Declare(paperboat_miniz
  URL https://github.com/richgel999/miniz/releases/download/3.1.1/miniz-3.1.1.zip
  URL_HASH SHA256=cb28402bb2af93bdc331b60d16807e89727d1712a2d0a7ba0cac79a3e406fe40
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
foreach(header pbr.hpp results.hpp)
  configure_file("${_pbr_root}/include/paperboat/pbr/${header}" "${CMAKE_CURRENT_BINARY_DIR}/include/paperboat/pbr/${header}"
    COPYONLY)
endforeach()

if(NOT DEFINED PAPERBOAT_LIB_TYPE)
  set(PAPERBOAT_LIB_TYPE STATIC)
endif()
add_library(paperboat_pbr ${PAPERBOAT_LIB_TYPE}
  container.cpp
  edit.cpp
  kinds.cpp
  manifest.cpp
  numbers.cpp
  ops.cpp
  results.cpp
  secrets.cpp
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
target_link_libraries(paperboat_pbr PRIVATE $<BUILD_INTERFACE:tomlplusplus::tomlplusplus>
  $<BUILD_INTERFACE:nlohmann_json::nlohmann_json>)
if(TARGET paperboat_warnings)
  target_link_libraries(paperboat_pbr PRIVATE $<BUILD_INTERFACE:paperboat_warnings>)
endif()
