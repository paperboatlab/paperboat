#!/bin/sh
# usage: install-bare.sh <folder with the packages> : as root in a fresh container, as bare as its image comes. The cli
# package alone, without what it only recommends: every program paperboat runs must come with it, and it must then read
# its index (git, ssh-keygen and CA certificates). package.yml's install-bare job, after rpm-x64 and deb-x64.
set -eu
[ $# -eq 1 ] || { sed -n 2p "$0" >&2; exit 2; }
# The package lists, fetched before anything is installed, in three tries: a mirror's index may name a file its CDN
# doesn't serve (30 December 2026: openSUSE's 403 for one, and zypper left the whole repository out). download.opensuse.org
# lets a cache keep its index 217 s and use it 63 s more, so the pauses are 60 and 240 s: the third try is past both.
refresh() {
  for pause in 60 240 ''; do
    "$@" && return 0
    [ -n "$pause" ] || break
    echo "::warning::the package lists could not all be fetched; trying again in $pause s"
    sleep "$pause"
  done
  echo "::error::the package lists could not all be fetched in 3 tries: it is the distribution's mirror, not the package"
  exit 1
}
if command -v apt-get >/dev/null; then
  refresh apt-get update -q -o APT::Update::Error-Mode=any  # without it a list that failed still ends well
  DEBIAN_FRONTEND=noninteractive apt-get install -y -q --no-install-recommends "$1"/paperboat-cli_*.deb
elif command -v zypper >/dev/null; then
  refresh zypper -n --no-gpg-checks refresh
  zypper -n --no-gpg-checks install --no-recommends "$1"/paperboat-cli-*.rpm
else
  dnf=$(command -v dnf || command -v microdnf)
  refresh "$dnf" -y makecache
  "$dnf" -y install --setopt=install_weak_deps=False "$1"/paperboat-cli-*.rpm
fi
for program in git curl ssh-keygen tar; do
  command -v "$program" >/dev/null || { echo "::error::no $program after installing paperboat-cli"; exit 1; }
done
# it says why it skips an index and still ends well: its words are what tells
paperboat index update 2>&1 | tee "${TMPDIR:-/tmp}/index"
grep -q 'paperboatlab fetched' "${TMPDIR:-/tmp}/index" || { echo "::error::paperboat could not read its index"; exit 1; }
