add_executable(paperboat_tests
  process_test.cpp
  manifest_test.cpp
  manager_test.cpp
  sandbox_test.cpp
  version_test.cpp
  package_test.cpp
  fetch_test.cpp
  index_test.cpp
  module_cache_test.cpp
  exec_relay_test.cpp
  runtime_client_test.cpp)
target_link_libraries(paperboat_tests PRIVATE paperboat::runtime Catch2::Catch2WithMain paperboat_warnings)
target_include_directories(paperboat_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
# a child the process tests start: a program built here, not /bin/sleep, whose environment macOS 27 hides (#541)
add_executable(paperboat_test_sleeper sleeper.cpp)
target_link_libraries(paperboat_test_sleeper PRIVATE paperboat_warnings)
add_dependencies(paperboat_tests paperboat_test_sleeper)
target_compile_definitions(paperboat_tests PRIVATE PAPERBOAT_SOURCE_RUNTIMES="${PROJECT_SOURCE_DIR}/runtimes" PAPERBOAT_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
  PAPERBOAT_TEST_SLEEPER="$<TARGET_FILE:paperboat_test_sleeper>")

# Files opened beneath a folder (src/files), in folders of its own.
add_executable(paperboat_files_tests files_test.cpp drop_test.cpp)
target_link_libraries(paperboat_files_tests PRIVATE paperboat_files Catch2::Catch2WithMain paperboat_warnings)

# Whose a connection within this computer is (src/local), with connections of its own.
add_executable(paperboat_local_tests local_test.cpp)
target_link_libraries(paperboat_local_tests PRIVATE paperboat_local Catch2::Catch2WithMain paperboat_warnings)

# The running share of a folder (src/shares), with a stand-in share on a socket of its own.
add_executable(paperboat_shares_tests shares_test.cpp)
target_include_directories(paperboat_shares_tests PRIVATE ${PROJECT_SOURCE_DIR}/include)  # sha256.hpp, for a socket's name
target_link_libraries(paperboat_shares_tests PRIVATE paperboat_shares paperboat_httplib nlohmann_json::nlohmann_json
  Catch2::Catch2WithMain paperboat_warnings)

# What runs (src/daemon/holds.cpp, src/session): a paperboatd of each case's own, and stand-ins that hold their entries.
add_executable(paperboat_test_holder holder.cpp)
target_link_libraries(paperboat_test_holder PRIVATE paperboat::session paperboat_warnings)
add_executable(paperboat_holds_tests holds_test.cpp)
target_link_libraries(paperboat_holds_tests PRIVATE paperboat::session paperboat::runtime Catch2::Catch2WithMain paperboat_warnings)
target_compile_definitions(paperboat_holds_tests PRIVATE PAPERBOAT_BIN_DIR="$<TARGET_FILE_DIR:paperboatd>"
  PAPERBOAT_TEST_HOLDER="$<TARGET_FILE:paperboat_test_holder>")
add_dependencies(paperboat_holds_tests paperboat_test_holder paperboatd paperboat)

# The .pbr container and its results kind (src/pbr) against the conformance fixtures, docs/pbr/conformance: every
# read/ case reads to its values, every write/ case writes its bytes; and the kinds registry, docs/pbr/kinds.
add_executable(paperboat_pbr_tests pbr_test.cpp pbr_relay_test.cpp)
target_link_libraries(paperboat_pbr_tests PRIVATE paperboat_pbr nlohmann_json::nlohmann_json Catch2::Catch2WithMain paperboat_warnings)
# miniz's header, to compare what the zip writer packs with what a level gives (its code is in paperboat_pbr)
FetchContent_GetProperties(paperboat_miniz SOURCE_DIR paperboat_miniz_dir)
target_include_directories(paperboat_pbr_tests SYSTEM PRIVATE "${paperboat_miniz_dir}")
target_compile_definitions(paperboat_pbr_tests PRIVATE MINIZ_NO_ARCHIVE_APIS MINIZ_NO_STDIO MINIZ_NO_TIME MINIZ_NO_ZLIB_COMPATIBLE_NAMES)
target_compile_definitions(paperboat_pbr_tests PRIVATE PBR_FIXTURES="${PROJECT_SOURCE_DIR}/docs/pbr/conformance"
  PBR_KINDS="${PROJECT_SOURCE_DIR}/docs/pbr/kinds" PBR_REGRESSIONS="${PROJECT_SOURCE_DIR}/tests/fuzz/regressions"
  PBR_IMPORT="${PROJECT_SOURCE_DIR}/tests/pbr-import")

# The trash every app writes (src/trash), on folders of its own; remove.hpp is the library's own.
add_executable(paperboat_trash_tests trash_test.cpp)
target_link_libraries(paperboat_trash_tests PRIVATE paperboat_trash paperboat_files Catch2::Catch2WithMain paperboat_warnings)
target_include_directories(paperboat_trash_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/trash)

# The pbr service (src/pbrd) against the API cases, docs/pbr/conformance/api, in this process and over the socket of a
# paperboat-pbr of its own; every read fixture through it as the library reads it alone; paperboatd starting it; the CLI.
# "[large]" (a 300 MB file streamed with flat memory) and "[measure]" (a one-hour run's times, of a Release build) are
# hidden: ci.yml runs each on its own.
add_executable(paperboat_pbr_service_tests pbr_service_test.cpp pbr_lease_test.cpp pbr_writer_test.cpp)
target_link_libraries(paperboat_pbr_service_tests PRIVATE paperboat_pbr_service paperboat_httplib paperboat::runtime
  tomlplusplus::tomlplusplus Catch2::Catch2WithMain paperboat_warnings)
target_compile_definitions(paperboat_pbr_service_tests PRIVATE PBR_FIXTURES="${PROJECT_SOURCE_DIR}/docs/pbr/conformance"
  PBR_KINDS="${PROJECT_SOURCE_DIR}/docs/pbr/kinds" PAPERBOAT_BIN_DIR="$<TARGET_FILE_DIR:paperboat>"
  PBR_IMPORT="${PROJECT_SOURCE_DIR}/tests/pbr-import")
add_dependencies(paperboat_pbr_service_tests paperboat paperboatd paperboat-pbr)

# Against a real engine: tagged [podman], skipped (and reported) when podman is missing.
add_executable(paperboat_container_tests container_test.cpp runtime_test.cpp sandbox_guard.cpp)
target_link_libraries(paperboat_container_tests PRIVATE paperboat::runtime Catch2::Catch2WithMain paperboat_warnings)
target_compile_definitions(paperboat_container_tests PRIVATE
  PAPERBOAT_BIN_DIR="$<TARGET_FILE_DIR:paperboatd>"
  PAPERBOAT_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
  PAPERBOAT_RUNTIMES_DIR="${PROJECT_SOURCE_DIR}/runtimes")
add_dependencies(paperboat_container_tests paperboatd paperboat)

include(Catch)
catch_discover_tests(paperboat_tests)
catch_discover_tests(paperboat_files_tests)
catch_discover_tests(paperboat_local_tests)
catch_discover_tests(paperboat_shares_tests)
catch_discover_tests(paperboat_pbr_tests)
catch_discover_tests(paperboat_trash_tests)
catch_discover_tests(paperboat_holds_tests)
catch_discover_tests(paperboat_pbr_service_tests)
catch_discover_tests(paperboat_container_tests PROPERTIES LABELS container)

# The CLI's binary against its registry (no daemon).
add_executable(paperboat_cli_tests cli_test.cpp update_test.cpp channel_test.cpp module_builds_test.cpp ${PROJECT_SOURCE_DIR}/src/cli/update.cpp ${PROJECT_SOURCE_DIR}/src/cli/channel.cpp ${PROJECT_SOURCE_DIR}/src/cli/module_builds.cpp ${PROJECT_BINARY_DIR}/messages.cpp)
target_link_libraries(paperboat_cli_tests PRIVATE paperboat::runtime paperboat_trash tomlplusplus::tomlplusplus Catch2::Catch2WithMain paperboat_warnings)
target_include_directories(paperboat_cli_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/cli)
target_compile_definitions(paperboat_cli_tests PRIVATE PAPERBOAT_BIN_DIR="$<TARGET_FILE_DIR:paperboat>" PAPERBOAT_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_dependencies(paperboat_cli_tests paperboat paperboat_runtimes)
# preloaded into paperboat by a test: a folder's fsync fails, as no disk of a test machine does on request
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_library(paperboat_test_no_folder_sync MODULE no_folder_sync.cpp)
  target_link_libraries(paperboat_test_no_folder_sync PRIVATE paperboat_warnings ${CMAKE_DL_LIBS})
  add_dependencies(paperboat_cli_tests paperboat_test_no_folder_sync)
  target_compile_definitions(paperboat_cli_tests PRIVATE PAPERBOAT_TEST_NO_FOLDER_SYNC="$<TARGET_FILE:paperboat_test_no_folder_sync>")
endif()
catch_discover_tests(paperboat_cli_tests)

# The precompile cache through Wasmtime: only with PAPERBOAT_WASMTIME (scripts/wasmtime.sh)
if(TARGET paperboat_module_host)
  add_executable(paperboat_module_host_tests module_host_test.cpp)
  target_link_libraries(paperboat_module_host_tests PRIVATE paperboat::module_host Catch2::Catch2WithMain paperboat_warnings)
  catch_discover_tests(paperboat_module_host_tests)
endif()

# paperboat-station (pb#301) as Simplicial runs it: the test station's module and hungry's, built from the pinned SDK
# (scripts/station_host_sdk.sh), the page-data station with From series blocks, and the test station as two released
# Simplicials built it (station ABI 2, and ABI 3 before pb_page_data), given as PAPERBOAT_TEST_*_MODULE
if(TARGET paperboat-station)
  set(PAPERBOAT_TEST_STATION_MODULE "" CACHE FILEPATH "Simplicial's test station (engine/tests/module-station) as station.wasm")
  set(PAPERBOAT_TEST_STATION_DESCRIPTOR "" CACHE FILEPATH "Simplicial's test station's descriptor.toml")
  set(PAPERBOAT_TEST_ABI2_MODULE "" CACHE FILEPATH "Released ABI 2 module for page compatibility tests")
  set(PAPERBOAT_TEST_ABI2_DESCRIPTOR "" CACHE FILEPATH "Released ABI 2 module descriptor")
  set(PAPERBOAT_TEST_HUNGRY_MODULE "" CACHE FILEPATH "tests/station-host/hungry as station.wasm")
  set(PAPERBOAT_TEST_NAN_MODULE "" CACHE FILEPATH "tests/station-host/nan as station.wasm")
  set(PAPERBOAT_TEST_FILES_MODULE "" CACHE FILEPATH "tests/station-host/files as station.wasm")
  set(PAPERBOAT_TEST_PAGE_DATA_MODULE "" CACHE FILEPATH "tests/station-host/page-data as station.wasm")
  set(PAPERBOAT_TEST_BOARD "" CACHE PATH "A board's package: Simplicial's made-up one (engine/tests/boards/rover)")
  set(PAPERBOAT_TEST_ABI3_MODULE "" CACHE FILEPATH "Released ABI 3 module without page data exports")
  set(PAPERBOAT_TEST_ABI3_DESCRIPTOR "" CACHE FILEPATH "Released ABI 3 module descriptor")
  if(PAPERBOAT_TEST_STATION_MODULE AND PAPERBOAT_TEST_HUNGRY_MODULE AND PAPERBOAT_TEST_NAN_MODULE AND PAPERBOAT_TEST_FILES_MODULE
     AND PAPERBOAT_TEST_PAGE_DATA_MODULE AND PAPERBOAT_TEST_ABI2_MODULE AND PAPERBOAT_TEST_ABI3_MODULE AND PAPERBOAT_TEST_BOARD)
    # the host as a process, and its page in this process (what reaches the Records sink)
    add_executable(paperboat_station_host_tests station_host_test.cpp ${PROJECT_SOURCE_DIR}/src/station/module_page.cpp)
    # Keep the SDK's PBR headers ahead of Paperboat's newer PBR headers. The SDK links its pinned PBR library.
    target_include_directories(paperboat_station_host_tests BEFORE PRIVATE
      "${PAPERBOAT_SIMPLICIAL_PBR_INCLUDE_DIR}" ${PROJECT_SOURCE_DIR}/src/station)
    target_link_libraries(paperboat_station_host_tests PRIVATE paperboat::runtime paperboat::module_host paperboat::core paperboat::codegen ixwebsocket::ixwebsocket
                          nlohmann_json::nlohmann_json Catch2::Catch2WithMain paperboat_warnings)
    target_compile_definitions(paperboat_station_host_tests PRIVATE
      PAPERBOAT_STATION_BIN="$<TARGET_FILE:paperboat-station>"
      PAPERBOAT_TEST_BOARD="${PAPERBOAT_TEST_BOARD}"
      PAPERBOAT_TEST_STATION_MODULE="${PAPERBOAT_TEST_STATION_MODULE}"
      PAPERBOAT_TEST_STATION_DESCRIPTOR="${PAPERBOAT_TEST_STATION_DESCRIPTOR}"
      PAPERBOAT_TEST_ABI2_MODULE="${PAPERBOAT_TEST_ABI2_MODULE}"
      PAPERBOAT_TEST_ABI2_DESCRIPTOR="${PAPERBOAT_TEST_ABI2_DESCRIPTOR}"
      PAPERBOAT_TEST_HUNGRY_MODULE="${PAPERBOAT_TEST_HUNGRY_MODULE}"
      PAPERBOAT_TEST_HUNGRY_DESCRIPTOR="${PROJECT_SOURCE_DIR}/tests/station-host/hungry/descriptor.toml"
      PAPERBOAT_TEST_NAN_MODULE="${PAPERBOAT_TEST_NAN_MODULE}"
      PAPERBOAT_TEST_NAN_DESCRIPTOR="${PROJECT_SOURCE_DIR}/tests/station-host/nan/descriptor.toml"
      PAPERBOAT_TEST_FILES_MODULE="${PAPERBOAT_TEST_FILES_MODULE}"
      PAPERBOAT_TEST_FILES_DESCRIPTOR="${PROJECT_SOURCE_DIR}/tests/station-host/files/descriptor.toml"
      PAPERBOAT_TEST_PAGE_DATA_MODULE="${PAPERBOAT_TEST_PAGE_DATA_MODULE}"
      PAPERBOAT_TEST_PAGE_DATA_DESCRIPTOR="${PROJECT_SOURCE_DIR}/tests/station-host/page-data/descriptor.toml"
      PAPERBOAT_TEST_ABI3_MODULE="${PAPERBOAT_TEST_ABI3_MODULE}"
      PAPERBOAT_TEST_ABI3_DESCRIPTOR="${PAPERBOAT_TEST_ABI3_DESCRIPTOR}")
    add_dependencies(paperboat_station_host_tests paperboat-station)
    catch_discover_tests(paperboat_station_host_tests PROPERTIES LABELS station-host)
  endif()
endif()

# The programs without sandbox_guard.cpp give a run made directly folders of its own.
foreach(program paperboat_tests paperboat_files_tests paperboat_local_tests paperboat_shares_tests paperboat_pbr_tests
    paperboat_trash_tests paperboat_pbr_service_tests paperboat_cli_tests paperboat_module_host_tests
    paperboat_station_host_tests)
  if(TARGET ${program})
    target_sources(${program} PRIVATE own_folders.cpp)
  endif()
endforeach()
