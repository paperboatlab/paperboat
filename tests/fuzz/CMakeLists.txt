# The .pbr readers fuzzed (docs/pbr/api.md 6): the zip, the manifest and the CSV dialect, libFuzzer with ASan and UBSan.
# A project of its own over src/pbr, which builds alone; ci.yml's pbr-fuzz job runs each target for a time budget,
# seeded with the conformance fixtures.
#
#   CC=clang CXX=clang++ cmake -S tests/fuzz -B build-fuzz -G Ninja && cmake --build build-fuzz
#   build-fuzz/fuzz_zip -max_total_time=60 corpus/zip
cmake_minimum_required(VERSION 3.25)
project(paperboat_pbr_fuzz LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(sanitizers -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer)
add_compile_options(-fsanitize=fuzzer-no-link ${sanitizers})
add_link_options(${sanitizers})
add_subdirectory(../../src/pbr pbr)
foreach(target zip manifest csv)
  add_executable(fuzz_${target} fuzz_${target}.cpp)
  target_link_libraries(fuzz_${target} PRIVATE paperboat_pbr)
  target_include_directories(fuzz_${target} PRIVATE ../../src/pbr)
  target_link_options(fuzz_${target} PRIVATE -fsanitize=fuzzer)
endforeach()
