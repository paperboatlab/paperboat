# cpp-httplib (MIT), header-only and pinned like toml++, as the target paperboat_httplib: HTTP/1.1 for the pbr service, the
# CLI's client of it and paperboat::shares. Include pins.cmake and FetchContent first.
if(NOT TARGET paperboat_httplib)
  paperboat_url(httplib_url HTTPLIB)
  FetchContent_Declare(paperboat_httplib
    URL ${httplib_url}
    URL_HASH SHA256=${PAPERBOAT_HTTPLIB_SHA256}
    DOWNLOAD_EXTRACT_TIMESTAMP ON
    SOURCE_SUBDIR "cmake/do-not-build")
  FetchContent_MakeAvailable(paperboat_httplib)
  find_package(Threads REQUIRED)
  add_library(paperboat_httplib INTERFACE)
  target_include_directories(paperboat_httplib SYSTEM INTERFACE "${paperboat_httplib_SOURCE_DIR}")
  target_link_libraries(paperboat_httplib INTERFACE Threads::Threads)
  # cpp-httplib's client sends with no flags, and only its server ignores SIGPIPE: a server that goes between a client's
  # connect and its write would end the program with no word. So such a write is an error like any other. (A Mac's
  # sockets take SO_NOSIGPIPE instead: src/lib/posix.hpp.)
  target_compile_definitions(paperboat_httplib INTERFACE "$<$<PLATFORM_ID:Linux>:CPPHTTPLIB_SEND_FLAGS=MSG_NOSIGNAL>")
endif()
