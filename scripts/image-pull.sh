#!/usr/bin/env bash
# usage: scripts/image-pull.sh <docker|podman> [<pull option>...] <image> : the image of a container that CI is about to
# start, pulled first. A registry that doesn't answer at the first try would else fail the job (30 December 2026:
# registry.opensuse.org timed out), so there are three, with a pause before each further one.
set -euo pipefail
engine=$1
shift
pause=${IMAGE_PULL_PAUSE:-15}  # seconds before the second try, twice that before the third; image-pull-test.sh sets 0
for try in 1 2 3; do
  "$engine" pull -q "$@" > /dev/null && exit 0
  echo "::warning::$engine pull $* failed (try $try of 3)"
  [ "$try" = 3 ] || sleep $((try * pause))
done
echo "image-pull.sh: could not pull $* in 3 tries" >&2
exit 1
