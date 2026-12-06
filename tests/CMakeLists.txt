add_executable(paperboat_tests
  process_test.cpp
  manifest_test.cpp
  manager_test.cpp
  sandbox_test.cpp
  version_test.cpp
  package_test.cpp
  fetch_test.cpp
  index_test.cpp
  module_cache_test.cpp)
target_link_libraries(paperboat_tests PRIVATE paperboat::runtime Catch2::Catch2WithMain paperboat_warnings)
target_include_directories(paperboat_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(paperboat_tests PRIVATE PAPERBOAT_SOURCE_RUNTIMES="${PROJECT_SOURCE_DIR}/runtimes" PAPERBOAT_SOURCE_DIR="${PROJECT_SOURCE_DIR}")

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
catch_discover_tests(paperboat_container_tests PROPERTIES LABELS container)

# The CLI's binary against its registry (no daemon).
add_executable(paperboat_cli_tests cli_test.cpp update_test.cpp ${PROJECT_SOURCE_DIR}/src/cli/update.cpp)
target_link_libraries(paperboat_cli_tests PRIVATE paperboat::runtime tomlplusplus::tomlplusplus Catch2::Catch2WithMain paperboat_warnings)
target_include_directories(paperboat_cli_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/cli)
target_compile_definitions(paperboat_cli_tests PRIVATE PAPERBOAT_BIN_DIR="$<TARGET_FILE_DIR:paperboat>" PAPERBOAT_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_dependencies(paperboat_cli_tests paperboat paperboat_runtimes)
catch_discover_tests(paperboat_cli_tests)

# The precompile cache through Wasmtime: only with PAPERBOAT_WASMTIME (scripts/wasmtime.sh)
if(TARGET paperboat_module_host)
  add_executable(paperboat_module_host_tests module_host_test.cpp)
  target_link_libraries(paperboat_module_host_tests PRIVATE paperboat::module_host Catch2::Catch2WithMain paperboat_warnings)
  catch_discover_tests(paperboat_module_host_tests)
endif()
