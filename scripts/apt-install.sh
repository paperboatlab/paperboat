#!/usr/bin/env bash
# usage: scripts/apt-install.sh <apt-get install args>... : apt-get update, then apt-get install -y of them, for CI.
# A mirror that stops answering can hold apt-get for good, past apt's own timeouts (23 December 2026: 30 minutes in
# `apt-get update`, until the job's limit, pb#856), so each try has a limit of its own, and there are three.
set -euo pipefail
limit=${APT_INSTALL_LIMIT:-240}  # seconds one try may take; apt-install-test.sh shortens it
hold=${APT_INSTALL_HOLD:-120}    # seconds what a failed try left running may keep dpkg's lock before it is ended
mark=APT_INSTALL_BY=$$           # in the environment of all that a try starts
sudo=sudo
[ "$(id -u)" != 0 ] || sudo=
for try in 1 2 3; do
  # timeout ends apt-get and what it started (its process group): under sudo, so that it may
  if $sudo timeout --kill-after=10 "$limit" env "$mark" bash -ec '
      opts="-o Acquire::Retries=3 -o Acquire::http::Timeout=30 -o Acquire::https::Timeout=30 -o DPkg::Lock::Timeout=60"
      apt-get $opts update
      apt-get $opts install -y "$@"' apt-install "$@"; then
    exit 0
  fi
  echo "::warning::apt-get failed, or took over $limit s (try $try of 3)"
  # A try ended in the middle of installing leaves dpkg half done, and no later apt-get runs until it is finished. The
  # dpkg apt started has a process group of its own, which the limit doesn't reach: it can run on with the lock (package
  # run 52923239454). It is waited for, and ended if it holds on: first asked, then killed.
  signal=TERM end_at=$((SECONDS + hold))
  until said=$($sudo timeout --kill-after=10 "$limit" dpkg --configure -a 2>&1); do
    grep -q 'locked by another process' <<<"$said" || break
    if [ "$SECONDS" -ge "$end_at" ]; then
      left=$($sudo grep -lsxz "$mark" /proc/[0-9]*/environ | cut -d/ -f3) || true
      [ -n "$left" ] || break  # not the try's: the next one waits for it as apt-get does
      echo "::warning::ending what the try left running, which holds dpkg's lock"
      $sudo kill -$signal $left 2>/dev/null || true
      signal=KILL end_at=$((SECONDS + 10))
    fi
    sleep 2
  done
  [ -z "$said" ] || printf '%s\n' "$said"
done
echo "apt-install.sh: could not install $* in 3 tries" >&2
exit 1
