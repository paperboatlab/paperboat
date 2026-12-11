// A child for the process tests that the kernel shows like any program of yours: on macOS 27 it hides the environment
// of a platform binary (/bin/sleep), so ProcessRunner::started_with can't see a tag on one there (#541).
// usage: paperboat_test_sleeper [<seconds>] (default 60)
#include <chrono>
#include <cstdlib>
#include <thread>

int main(int argc, char** argv) { std::this_thread::sleep_for(std::chrono::seconds(argc > 1 ? std::atoi(argv[1]) : 60)); }
