cmake_minimum_required(VERSION 3.25)
project(paperboat VERSION 0.21.1 LANGUAGES CXX)
set(PAPERBOAT_PRERELEASE "dev" CACHE STRING "After the -: dev on main; a tag sets it (beta.1 for v0.2.0-beta.1, empty for v0.2.0)")
set(PAPERBOAT_VERSION "${PROJECT_VERSION}")
if(PAPERBOAT_PRERELEASE)
  string(APPEND PAPERBOAT_VERSION "-${PAPERBOAT_PRERELEASE}")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
include(GNUInstallDirs)

option(PAPERBOAT_BUILD_TESTS "Build the Catch2 tests" ${PROJECT_IS_TOP_LEVEL})

# paperboat-station (pb#301) builds against Simplicial's native SDK, static (PAPERBOAT_SIMPLICIAL_SDK, its install
# prefix), with Wasmtime's C API (PAPERBOAT_WASMTIME). The SDK's prefix comes first, so this build takes its nlohmann_json.
set(PAPERBOAT_SIMPLICIAL_SDK "" CACHE PATH "Simplicial's SDK, native and static (its install prefix): builds paperboat-station")
if(PAPERBOAT_SIMPLICIAL_SDK)
  list(PREPEND CMAKE_PREFIX_PATH ${PAPERBOAT_SIMPLICIAL_SDK})
endif()

include(FetchContent)
include(cmake/pins.cmake)  # what it downloads, and from where (CI: a cache)
# The system's first (json-devel, nlohmann-json3-dev, brew's nlohmann-json); else the release, from three URLs:
# ExternalProject tries each in turn, so a failed download (GitHub's asset store answering 618, pb#218) is tried again.
# They differ (?try=N), as it skips a URL that failed once; DOWNLOAD_NAME keeps the file's .tar.xz
paperboat_url(json_url JSON)
if(json_url STREQUAL PAPERBOAT_JSON_URL)
  set(json_url ${json_url}?try=1 ${json_url}?try=2 ${json_url}?try=3)
endif()
FetchContent_Declare(nlohmann_json SYSTEM
  URL ${json_url}
  DOWNLOAD_NAME json.tar.xz
  URL_HASH SHA256=${PAPERBOAT_JSON_SHA256}
  FIND_PACKAGE_ARGS 3.11)
paperboat_url(toml_url TOML)
FetchContent_Declare(tomlplusplus
  URL ${toml_url}
  URL_HASH SHA256=${PAPERBOAT_TOML_SHA256}
  FIND_PACKAGE_ARGS 3.5)
FetchContent_MakeAvailable(nlohmann_json tomlplusplus)

add_library(paperboat_warnings INTERFACE)
if(MSVC)
  target_compile_options(paperboat_warnings INTERFACE /W4 /permissive-)
else()
  # an else that could belong to either if is an error (pb#328): the build has no warnings
  # and so is a number that changes sign on the way: Clang's -Wconversion says it and GCC's leaves it out in C++, so a
  # line passed the check on Linux and stopped the Mac's build. Headers from outside are SYSTEM ones, which say nothing
  target_compile_options(paperboat_warnings INTERFACE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror=dangling-else
                         -Werror=sign-conversion)
endif()
# CI's macOS build (pb#553): a warning is an error, in paperboat's own code only (not Catch2's, toml++'s)
option(PAPERBOAT_WERROR "Treat warnings in paperboat's own code as errors" OFF)
if(PAPERBOAT_WERROR AND NOT MSVC)
  target_compile_options(paperboat_warnings INTERFACE -Werror)
endif()
# Apple's ld says a static library named twice is ignored the second time: CMake repeats one on purpose (link order)
if(APPLE)
  target_link_options(paperboat_warnings INTERFACE LINKER:-no_warn_duplicate_libraries)
endif()

# The runtime manager: manifests, catalog, policy, backends, leases, the control protocol's client.
if(WIN32)
  set(PAPERBOAT_PROCESS_SOURCE src/lib/process_win.cpp)
else()
  set(PAPERBOAT_PROCESS_SOURCE src/lib/process.cpp)
endif()
add_library(paperboat_runtime STATIC
  src/lib/manifest.cpp
  src/lib/catalog.cpp
  src/lib/policy.cpp
  src/lib/paths.cpp
  src/lib/backend_oci.cpp
  src/lib/exec_relay.cpp
  src/lib/backend_native.cpp
  src/lib/sandbox.cpp
  src/lib/lease_socket.cpp
  src/lib/manager.cpp
  src/lib/control.cpp
  src/lib/runtime_client.cpp
  src/lib/version.cpp
  src/lib/package.cpp
  src/lib/fetch.cpp
  src/lib/network.cpp
  src/lib/index.cpp
  src/lib/sha256.cpp
  src/pbr/sha256.cpp  # the Sha256 that sha256.cpp uses: compiled in, so there is nothing more to link
  src/lib/module_cache.cpp
  ${PAPERBOAT_PROCESS_SOURCE})
add_library(paperboat::runtime ALIAS paperboat_runtime)
set_target_properties(paperboat_runtime PROPERTIES EXPORT_NAME runtime)
if(APPLE)  # Apple's libc++ keeps std::jthread and std::stop_token (process.hpp) behind this flag
  target_compile_options(paperboat_runtime PUBLIC -fexperimental-library)
  target_link_options(paperboat_runtime PUBLIC -fexperimental-library)
endif()
target_include_directories(paperboat_runtime PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include> $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_link_libraries(paperboat_runtime
  PUBLIC $<BUILD_INTERFACE:nlohmann_json::nlohmann_json>  # installed: paperboatConfig.cmake adds it
  PRIVATE $<BUILD_INTERFACE:tomlplusplus::tomlplusplus> $<BUILD_INTERFACE:paperboat_warnings>)

# The precompile cache's compile and load through Wasmtime (pb#300): a station host links paperboat::module_host.
# Only when PAPERBOAT_WASMTIME names Wasmtime's C API (scripts/wasmtime.sh prints it); the CLI and daemon don't use it.
set(PAPERBOAT_WASMTIME "" CACHE PATH "Wasmtime's C API (scripts/wasmtime.sh): builds paperboat::module_host")
if(PAPERBOAT_WASMTIME)
  find_package(Threads REQUIRED)
  add_library(paperboat_module_host STATIC src/lib/module_cache_wasmtime.cpp)
  add_library(paperboat::module_host ALIAS paperboat_module_host)
  target_include_directories(paperboat_module_host SYSTEM PUBLIC ${PAPERBOAT_WASMTIME}/include)
  target_link_libraries(paperboat_module_host PUBLIC paperboat::runtime ${PAPERBOAT_WASMTIME}/lib/${CMAKE_STATIC_LIBRARY_PREFIX}wasmtime${CMAKE_STATIC_LIBRARY_SUFFIX}
    Threads::Threads ${CMAKE_DL_LIBS} PRIVATE paperboat_warnings)
  if(UNIX AND NOT APPLE)
    target_link_libraries(paperboat_module_host PUBLIC m)
  endif()
endif()

# The station host (pb#301): a station's Station page and headless runs, every number from its module (station ABI 2)
if(PAPERBOAT_SIMPLICIAL_SDK)
  if(NOT PAPERBOAT_WASMTIME)
    message(FATAL_ERROR "paperboat-station needs PAPERBOAT_WASMTIME (scripts/wasmtime.sh) as well as PAPERBOAT_SIMPLICIAL_SDK")
  endif()
  set(PAPERBOAT_NO_INSTALLED_TOOLKITS ON)  # this machine's toolkits never go into the host
  find_package(Paperboat 0.2 CONFIG REQUIRED)
  get_target_property(PAPERBOAT_SDK_PBR_IMPORTED paperboat::pbr IMPORTED)
  if(NOT PAPERBOAT_SDK_PBR_IMPORTED)
    message(FATAL_ERROR "paperboat-station requires the SDK's prebuilt paperboat::pbr target")
  endif()
  # toml++ is header-only and every 3.x is toml::v3, so two releases in one binary run one's parser on the other's
  # data. The SDK is built with this build's (scripts/station_host_sdk.sh records which).
  set(PAPERBOAT_SDK_TOML "")
  if(EXISTS "${PAPERBOAT_SIMPLICIAL_SDK}/tomlplusplus.sha256")
    file(STRINGS "${PAPERBOAT_SIMPLICIAL_SDK}/tomlplusplus.sha256" PAPERBOAT_SDK_TOML LIMIT_COUNT 1)
  endif()
  if(NOT PAPERBOAT_SDK_TOML STREQUAL PAPERBOAT_TOML_SHA256)
    message(FATAL_ERROR "paperboat-station requires an SDK built with this build's toml++: scripts/station_host_sdk.sh")
  endif()
  # The host reads .pbr files with the SDK's library, so with its headers: an imported target's include path is a
  # system one, which Paperboat's newer include/paperboat/pbr would otherwise come before.
  set(PAPERBOAT_SIMPLICIAL_PBR_INCLUDE_DIR "${CMAKE_CURRENT_BINARY_DIR}/station-sdk-pbr-headers")
  foreach(header pbr/pbr.hpp pbr/results.hpp files/files.hpp)
    set(_sdk_header "${PAPERBOAT_SIMPLICIAL_SDK}/${CMAKE_INSTALL_INCLUDEDIR}/paperboat/${header}")
    if(EXISTS "${_sdk_header}" OR NOT header STREQUAL "files/files.hpp")  # an SDK of before paperboat::files has none
      configure_file("${_sdk_header}" "${PAPERBOAT_SIMPLICIAL_PBR_INCLUDE_DIR}/paperboat/${header}" COPYONLY)
    endif()
  endforeach()
  add_executable(paperboat-station src/station/main.cpp src/station/module_page.cpp)
  target_link_libraries(paperboat-station PRIVATE paperboat::module_host paperboat::core paperboat::board_run paperboat_warnings)
  target_include_directories(paperboat-station BEFORE PRIVATE "${PAPERBOAT_SIMPLICIAL_PBR_INCLUDE_DIR}")
  install(TARGETS paperboat-station RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT cli)
  # What it links in, with their licences beside it: Wasmtime (Apache-2.0 WITH LLVM-exception), and Simplicial's SDK
  # (GPL-3.0-only) with its own (SUNDIALS, Boost.Math, pocketfft, IXWebSocket; scripts/station_host_sdk.sh)
  # share/licenses, not share/doc: container images install no docs (Fedora's dnf tsflags=nodocs, Ubuntu's dpkg
  # path-exclude), and rpm flags every file under share/doc as one
  set(PAPERBOAT_STATION_DOCDIR ${CMAKE_INSTALL_DATADIR}/licenses/paperboat-station)
  install(FILES ${PAPERBOAT_WASMTIME}/LICENSE DESTINATION ${PAPERBOAT_STATION_DOCDIR}/wasmtime COMPONENT cli)
  install(DIRECTORY ${PAPERBOAT_SIMPLICIAL_SDK}/${CMAKE_INSTALL_DATADIR}/doc/paperboat/ DESTINATION ${PAPERBOAT_STATION_DOCDIR}/simplicial
          COMPONENT cli)
endif()

# Files opened beneath a folder and never through a link (src/files; paperboat::files in paperboat-devel), for the library
# below and for the apps whose server is C++.
add_subdirectory(src/files)
# Whose a connection within this computer is (src/local; paperboat::local in paperboat-devel), for the same servers.
add_subdirectory(src/local)
# The .pbr container and its results kind (src/pbr, include/paperboat/pbr; paperboat::pbr in paperboat-devel), its
# kinds from the registry in docs/pbr/kinds. After the station host's find_package: Simplicial's SDK of before the move
# carries a paperboat::pbr of its own, which paperboat-station keeps.
add_subdirectory(src/pbr)
# The trash every app writes, for the apps whose server is C++ (src/trash; paperboat::trash in paperboat-devel).
add_subdirectory(src/trash)
# The running share of a hub, for those servers to pass a page's live requests on to (src/shares; paperboat::shares in
# paperboat-devel).
add_subdirectory(src/shares)
# The entry a server or station holds in paperboatd's list of what runs (src/session; paperboat::session)
add_subdirectory(src/session)
# nlohmann_json puts its release in the name of its namespace, so a library built with one doesn't link into a program that
# has another, though paperboat-devel takes 3.11 or newer (built with 3.11.3, linked on Fedora 45 with 3.12.0). The
# libraries with its json in their headers leave the release out of the name, and their targets tell who links them to.
foreach(target paperboat_runtime paperboat_session paperboat_trash)
  target_compile_definitions(${target} PUBLIC NLOHMANN_JSON_NAMESPACE_NO_VERSION=1)
endforeach()

# The pbr service (src/pbrd, docs/pbr/api.md): its routes as a library, which `paperboat pbr …` also calls when no
# service runs, and paperboat-pbr, the helper paperboatd starts that serves them on pbr.sock. HTTP/1.1 is cpp-httplib's:
# the service's server and the CLI's client of it.
include(cmake/httplib.cmake)
add_library(paperboat_pbr_service STATIC src/pbrd/changes.cpp src/pbrd/columns.cpp src/pbrd/compare.cpp src/pbrd/exports.cpp
  src/pbrd/find.cpp src/pbrd/reach.cpp src/pbrd/retention.cpp
  src/pbrd/service.cpp src/pbrd/thin.cpp src/pbrd/watch.cpp src/pbrd/writes.cpp)
target_include_directories(paperboat_pbr_service PUBLIC src/pbrd)
target_link_libraries(paperboat_pbr_service PUBLIC paperboat_pbr nlohmann_json::nlohmann_json PRIVATE paperboat::runtime tomlplusplus::tomlplusplus
  paperboat_warnings)
add_executable(paperboat-pbr src/pbrd/main.cpp)
target_compile_definitions(paperboat-pbr PRIVATE PAPERBOAT_VERSION="${PAPERBOAT_VERSION}")
target_link_libraries(paperboat-pbr PRIVATE paperboat_pbr_service paperboat::runtime paperboat_httplib paperboat_warnings)

# The platform's message catalogue (src/cli/messages.toml, said.hpp), embedded as the command registry is below: the
# CLI's refusals and paperboatd's, said by id.
file(READ src/cli/messages.toml PAPERBOAT_MESSAGES)
configure_file(src/cli/messages.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/messages.cpp @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS src/cli/messages.toml)
add_executable(paperboatd src/daemon/main.cpp src/daemon/holds.cpp ${CMAKE_CURRENT_BINARY_DIR}/messages.cpp)
target_include_directories(paperboatd PRIVATE src/cli)
target_compile_definitions(paperboatd PRIVATE PAPERBOAT_VERSION="${PAPERBOAT_VERSION}")
target_link_libraries(paperboatd PRIVATE paperboat::runtime tomlplusplus::tomlplusplus paperboat_warnings)
add_dependencies(paperboatd paperboat-pbr)  # its helper, beside it

# The command registry (src/cli/commands.toml) is embedded: the CLI's dispatch, usage and help read it.
file(READ src/cli/commands.toml PAPERBOAT_COMMANDS)
configure_file(src/cli/commands.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/commands.cpp @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS src/cli/commands.toml)
add_executable(paperboat src/cli/main.cpp src/cli/pbr.cpp src/cli/hub.cpp src/cli/hub_io.cpp src/cli/hub_history.cpp src/cli/update.cpp src/cli/channel.cpp src/cli/share.cpp src/cli/share_ask.cpp src/cli/module_builds.cpp src/cli/console.cpp src/cli/secrets.cpp ${CMAKE_CURRENT_BINARY_DIR}/commands.cpp ${CMAKE_CURRENT_BINARY_DIR}/messages.cpp ${CMAKE_CURRENT_BINARY_DIR}/commit.cpp)
# the commit it is built from, read at every build: on the dev channel, `update --check` names main's newest commit when
# it is another
find_package(Git QUIET)
add_custom_target(paperboat_commit
  COMMAND ${CMAKE_COMMAND} -DGIT=${GIT_EXECUTABLE} -DSRC=${CMAKE_CURRENT_SOURCE_DIR} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/commit.cpp
    -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/commit.cmake
  BYPRODUCTS ${CMAKE_CURRENT_BINARY_DIR}/commit.cpp VERBATIM)
add_dependencies(paperboat paperboat_commit)
target_compile_definitions(paperboat PRIVATE PAPERBOAT_VERSION="${PAPERBOAT_VERSION}")
target_link_libraries(paperboat PRIVATE paperboat::runtime paperboat::session paperboat_pbr_service paperboat_httplib tomlplusplus::tomlplusplus paperboat_warnings)
if(APPLE)  # a file's name with its accents composed (hub.cpp)
  target_link_libraries(paperboat PRIVATE "-framework CoreFoundation")
endif()

# A build tree finds the shipped manifests beside its binaries (catalog_dirs: <exe>/runtimes).
add_custom_target(paperboat_runtimes ALL
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/runtimes ${CMAKE_CURRENT_BINARY_DIR}/runtimes
  COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/apps.toml ${CMAKE_CURRENT_SOURCE_DIR}/kinds.toml ${CMAKE_CURRENT_SOURCE_DIR}/indexes.toml ${CMAKE_CURRENT_BINARY_DIR}/)

# ── install: two components, two packages (cli Requires devel; the Launcher's package Requires cli) ──
install(TARGETS paperboat paperboatd paperboat-pbr RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT cli)
install(DIRECTORY runtimes/ DESTINATION ${CMAKE_INSTALL_DATADIR}/paperboat/runtimes COMPONENT cli)
install(FILES apps.toml kinds.toml indexes.toml DESTINATION ${CMAKE_INSTALL_DATADIR}/paperboat COMPONENT cli)
# The terminal UI, when built (npm ci && npm run build -w @paperboat/cli): `paperboat` on a terminal runs it.
install(FILES apps/cli/dist/main.js DESTINATION ${CMAKE_INSTALL_DATADIR}/paperboat/cli COMPONENT cli OPTIONAL)
install(DIRECTORY apps/share/dist/ DESTINATION ${CMAKE_INSTALL_DATADIR}/paperboat/share COMPONENT cli OPTIONAL)
if(UNIX AND NOT APPLE)  # the service `paperboat share` switches on: a unit of each user's systemd (not lib64: systemd's own folder)
  configure_file(cmake/paperboat-share.service.in ${CMAKE_CURRENT_BINARY_DIR}/paperboat-share.service @ONLY)
  install(FILES ${CMAKE_CURRENT_BINARY_DIR}/paperboat-share.service DESTINATION lib/systemd/user COMPONENT cli)
  # who sits at the computer may use an Arduino board, without a group (cli-posttrans.sh applies it)
  install(FILES cmake/70-paperboat-boards.rules DESTINATION lib/udev/rules.d COMPONENT cli)
endif()

include(CMakePackageConfigHelpers)
set(PAPERBOAT_CMAKE_DIR ${CMAKE_INSTALL_LIBDIR}/cmake/paperboat)
install(TARGETS paperboat_runtime paperboat_files paperboat_local paperboat_pbr paperboat_session paperboat_shares paperboat_trash EXPORT paperboatTargets ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT devel)
install(DIRECTORY docs/pbr/kinds/ DESTINATION ${CMAKE_INSTALL_DATADIR}/paperboat/pbr/kinds COMPONENT devel FILES_MATCHING PATTERN "*.toml")
install(DIRECTORY include/paperboat DESTINATION ${CMAKE_INSTALL_INCLUDEDIR} COMPONENT devel)
install(EXPORT paperboatTargets NAMESPACE paperboat:: DESTINATION ${PAPERBOAT_CMAKE_DIR} COMPONENT devel)
configure_package_config_file(cmake/paperboatConfig.cmake.in ${CMAKE_CURRENT_BINARY_DIR}/paperboatConfig.cmake
  INSTALL_DESTINATION ${PAPERBOAT_CMAKE_DIR} PATH_VARS CMAKE_INSTALL_INCLUDEDIR)
write_basic_package_version_file(${CMAKE_CURRENT_BINARY_DIR}/paperboatConfigVersion.cmake COMPATIBILITY SameMinorVersion)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/paperboatConfig.cmake ${CMAKE_CURRENT_BINARY_DIR}/paperboatConfigVersion.cmake
  DESTINATION ${PAPERBOAT_CMAKE_DIR} COMPONENT devel)
if(APPLE)  # no system nlohmann_json to depend on: the devel package carries its header, the download's or Homebrew's
  set(json_include ${nlohmann_json_SOURCE_DIR}/include)
  if(NOT nlohmann_json_SOURCE_DIR)
    get_target_property(json_include nlohmann_json::nlohmann_json INTERFACE_INCLUDE_DIRECTORIES)
    list(GET json_include 0 json_include)  # it can hold more than one folder
  endif()
  file(REAL_PATH "${json_include}/nlohmann" json_dir)  # Homebrew's include/nlohmann is a link into its Cellar
  install(DIRECTORY "${json_dir}" DESTINATION ${CMAKE_INSTALL_INCLUDEDIR} COMPONENT devel)
endif()

# ── packages: rpm and deb (x86_64) and a macOS .pkg (arm64); Windows is a pb issue ──
set(CPACK_PACKAGE_NAME paperboat)
set(CPACK_PACKAGE_VENDOR "Paperboat Lab")
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Paperboat: the paperboat CLI and the runtime daemon paperboatd")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/paperboatlab/paperboat")
configure_file(LICENSE ${CMAKE_CURRENT_BINARY_DIR}/LICENSE.txt COPYONLY)  # productbuild takes .txt/.rtf/.html only
set(CPACK_RESOURCE_FILE_LICENSE ${CMAKE_CURRENT_BINARY_DIR}/LICENSE.txt)
set(CPACK_COMPONENTS_ALL cli devel)
set(CPACK_COMPONENT_CLI_DISPLAY_NAME "Paperboat CLI")
set(CPACK_COMPONENT_CLI_DESCRIPTION "paperboat and paperboatd, the runtimes and the registries, and paperboat-station (Simplicial's station host)")
set(CPACK_COMPONENT_CLI_DEPENDS devel)
set(CPACK_COMPONENT_DEVEL_DISPLAY_NAME "Paperboat development files")
set(CPACK_COMPONENT_DEVEL_DESCRIPTION "Headers, libraries and CMake package for paperboat::runtime, paperboat::pbr, paperboat::files, paperboat::local, paperboat::session, paperboat::shares and paperboat::trash")
# rpm: paperboat-cli and paperboat-devel. The CLI requires no other package of ours: a server installs that one downloaded
# file (pb#445), and no repository has paperboat-devel to take it from. Nothing the CLI runs uses devel
set(CPACK_RPM_COMPONENT_INSTALL ON)
set(CPACK_RPM_FILE_NAME RPM-DEFAULT)
list(APPEND CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION ${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_LIBDIR}/cmake
  ${CMAKE_INSTALL_PREFIX}/lib/udev ${CMAKE_INSTALL_PREFIX}/lib/udev/rules.d)  # systemd's folders, not ours to own
set(CPACK_RPM_PACKAGE_LICENSE "GPL-3.0-only")
set(CPACK_RPM_PACKAGE_RELEASE 1)
if(PAPERBOAT_PRERELEASE)
  set(CPACK_RPM_PACKAGE_RELEASE "0.${PAPERBOAT_PRERELEASE}")
endif()
# What paperboat itself runs, which a system needn't have (a new Ubuntu or Debian desktop has no curl): git, the indexes
# and a package from a repository are fetched with it (QA of 0.7.0, P2: without it, every command said an index "can't be
# reached"); curl, every download; ssh-keygen, which checks an index's signature; tar, which unpacks. curl by its path,
# which curl-minimal has too. package.yml installs the packages on bare images (scripts/install-bare.sh).
set(CPACK_RPM_CLI_PACKAGE_REQUIRES "git-core, /usr/bin/curl, openssh-clients, tar")
# what a server needs to share a hub (pb#445): Node.js 22.18 or newer, which the share, the terminal UI, Julix and Malachite
# run on (app open names it when missing), Podman for the runtimes, Tailscale for the address, and passt, whose pasta keeps
# Paperboat's Tailscale apart from the rest of the server (Fedora's Podman requires it; not every Podman brings it). Wanted,
# not required: dnf and zypper bring what the distribution has and pass over what it hasn't.
# Recommends: through the spec itself, as CPackRPM before CMake 4 has no RECOMMENDS and drops CPACK_RPM_CLI_PACKAGE_RECOMMENDS
# (Fedora 43's CMake 3.31, QA of 0.6.0, NB1). The text goes in every component's spec: the macro writes the tag in the
# cli one only. Single quotes: CPack doesn't escape a double one in CPackConfig.cmake. package.yml checks the built rpm.
set(CPACK_RPM_SPEC_MORE_DEFINE "%{lua: if rpm.expand('%{name}') == 'paperboat-cli' then print('Recommends: nodejs, passt, podman, tailscale') end}")
set(CPACK_RPM_CLI_PRE_UNINSTALL_SCRIPT_FILE ${CMAKE_CURRENT_SOURCE_DIR}/cmake/rpm-cli-preun.sh)  # erasing it removes every user's apps
set(CPACK_RPM_CLI_POST_TRANS_SCRIPT_FILE ${CMAKE_CURRENT_SOURCE_DIR}/cmake/cli-posttrans.sh)  # an upgrade stops each user's idle paperboatd
set(CPACK_RPM_DEVEL_PACKAGE_REQUIRES "json-devel >= 3.11")
# deb: the same two, the same release (a beta's 0.2.0-0.beta.1 sorts before the final's 0.2.0-1)
set(CPACK_DEB_COMPONENT_INSTALL ON)
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_RELEASE ${CPACK_RPM_PACKAGE_RELEASE})
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "Paperboat Lab")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_CLI_PACKAGE_DEPENDS "git, curl, openssh-client, ca-certificates")  # as the rpm's; tar is Essential
# as the rpm's, as far as apt's own repositories go: they have no Tailscale (apt takes it where Tailscale's repository is
# added), and Debian 13's and Ubuntu's Node.js can't run an app's TypeScript. Not "podman | docker.io": where Podman needs
# a library upgraded, which apt won't do for a recommendation, apt 3 takes Docker's daemon instead (Ubuntu 26.04)
set(CPACK_DEBIAN_CLI_PACKAGE_RECOMMENDS "nodejs, passt, podman, tailscale")
set(CPACK_DEBIAN_DEVEL_PACKAGE_DEPENDS "nlohmann-json3-dev (>= 3.11)")
file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/deb-cli)  # dpkg wants the script named prerm
file(COPY_FILE ${CMAKE_CURRENT_SOURCE_DIR}/cmake/rpm-cli-preun.sh ${CMAKE_CURRENT_BINARY_DIR}/deb-cli/prerm)
file(COPY_FILE ${CMAKE_CURRENT_SOURCE_DIR}/cmake/cli-posttrans.sh ${CMAKE_CURRENT_BINARY_DIR}/deb-cli/postinst)  # rpm's %posttrans
file(CHMOD ${CMAKE_CURRENT_BINARY_DIR}/deb-cli/prerm ${CMAKE_CURRENT_BINARY_DIR}/deb-cli/postinst
  PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
set(CPACK_DEBIAN_CLI_PACKAGE_CONTROL_EXTRA ${CMAKE_CURRENT_BINARY_DIR}/deb-cli/prerm ${CMAKE_CURRENT_BINARY_DIR}/deb-cli/postinst)
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION ON)
# macOS: one .pkg with both components
set(CPACK_PRODUCTBUILD_IDENTIFIER "org.paperboatlab.paperboat")
if(APPLE)  # the Installer's title, Welcome and Read Me are ours, not CPack's (cmake/macos/)
  configure_file(cmake/macos/Welcome.txt ${CMAKE_CURRENT_BINARY_DIR}/Welcome.txt COPYONLY)
  configure_file(cmake/macos/ReadMe.txt ${CMAKE_CURRENT_BINARY_DIR}/ReadMe.txt COPYONLY)
  set(CPACK_RESOURCE_FILE_WELCOME ${CMAKE_CURRENT_BINARY_DIR}/Welcome.txt)
  set(CPACK_RESOURCE_FILE_README ${CMAKE_CURRENT_BINARY_DIR}/ReadMe.txt)
  list(PREPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake/macos)  # CPack.distribution.dist.in: the title
endif()
if(APPLE)  # productbuild's own default is not on PATH; rpm keeps CMAKE_INSTALL_PREFIX (/usr)
  set(CPACK_PACKAGING_INSTALL_PREFIX /usr/local)
  # the pre-release in its name and receipt (paperboat-0.2.0-beta.1-Darwin.pkg): rpm and deb carry theirs in the release
  set(CPACK_PACKAGE_VERSION ${PAPERBOAT_VERSION})
endif()
include(CPack)

if(PAPERBOAT_BUILD_TESTS)
  paperboat_url(catch2_url CATCH2)
  FetchContent_Declare(Catch2 SYSTEM
    URL ${catch2_url}
    URL_HASH SHA256=${PAPERBOAT_CATCH2_SHA256}
    FIND_PACKAGE_ARGS 3)
  FetchContent_MakeAvailable(Catch2)
  enable_testing()
  add_subdirectory(tests)
endif()
