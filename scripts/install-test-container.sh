#!/usr/bin/env bash
# usage: scripts/install-test-container.sh <image> [<tag>] : scripts/install-test.sh in a fresh <image> (fedora:40,
# ubuntu:24.04, debian:13, …) with docker in CI, else podman under scripts/sandbox.sh. The image gets what a
# desktop already has (curl, the package lists) and says yes to its package manager; the rest is the guide's. Runtimes run natively: rootless podman needs user
# namespaces a container has only with --privileged, so podman is not covered here.
set -euo pipefail
[ $# -ge 1 ] || { sed -n 2p "$0" >&2; exit 2; }
image=$1 tag=${2:-}
engine=docker  # the runner's; elsewhere podman, and only a sandbox's (never your own containers)
[ -n "${GITHUB_ACTIONS:-}" ] || { engine=podman; "$(dirname "$0")/sandbox.sh" --check; }
root=$(cd "$(dirname "$0")/.." && pwd)
summary=(); [ -z "${GITHUB_STEP_SUMMARY:-}" ] || summary=(-v "$GITHUB_STEP_SUMMARY:/summary" -e GITHUB_STEP_SUMMARY=/summary)
exec $engine run --rm --security-opt label=disable -v "$root:/src:ro" -e GH_TOKEN -e GITHUB_REPOSITORY -e INSTALL_TEST_FROM -e DEBIAN_FRONTEND=noninteractive \
  -e PAPERBOAT_BACKENDS=native "${summary[@]}" "$image" bash -c '
  if command -v dnf >/dev/null; then echo assumeyes=True >> /etc/dnf/dnf.conf
  else printf "APT::Get::Assume-Yes \"true\";\nAcquire::Retries \"5\";\n" > /etc/apt/apt.conf.d/90yes && apt-get update -q && apt-get install -q curl ca-certificates; fi
  exec /src/scripts/install-test.sh "$@"' - $tag
