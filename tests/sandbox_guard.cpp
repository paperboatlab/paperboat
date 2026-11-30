// The container tests start paperboatd and podman: never the user's own. Run directly or by ctest, they refuse to
// start unless scripts/sandbox.sh --check passes (scripts/container-test.sh puts them in a sandbox of their own).
#include <catch2/reporters/catch_reporter_event_listener.hpp>
#include <catch2/reporters/catch_reporter_registrars.hpp>

#include <cstdio>
#include <cstdlib>

namespace {
struct SandboxGuard : Catch::EventListenerBase {
  using EventListenerBase::EventListenerBase;
  void testRunStarting(Catch::TestRunInfo const&) override {  // not on --list-tests: ctest's discovery runs anywhere
    if (std::system("'" PAPERBOAT_SOURCE_DIR "/scripts/sandbox.sh' --check") == 0) return;
    std::fputs("paperboat_container_tests: not in a sandbox: run scripts/container-test.sh\n", stderr);
    std::exit(2);
  }
};
}  // namespace

CATCH_REGISTER_LISTENER(SandboxGuard)
