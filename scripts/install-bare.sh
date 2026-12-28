#!/bin/sh
# usage: install-bare.sh <folder with the packages> : as root in a fresh container, as bare as its image comes. The cli
# package alone, without what it only recommends: every program paperboat runs must come with it, and it must then read
# its index (git, ssh-keygen and CA certificates). package.yml's install-bare job, after rpm-x64 and deb-x64.
set -eu
[ $# -eq 1 ] || { sed -n 2p "$0" >&2; exit 2; }
if command -v apt-get >/dev/null; then
  apt-get update -q
  DEBIAN_FRONTEND=noninteractive apt-get install -y -q --no-install-recommends "$1"/paperboat-cli_*.deb
elif command -v zypper >/dev/null; then
  zypper -n --no-gpg-checks install --no-recommends "$1"/paperboat-cli-*.rpm
else
  dnf=$(command -v dnf || command -v microdnf)
  "$dnf" -y install --setopt=install_weak_deps=False "$1"/paperboat-cli-*.rpm
fi
for program in git curl ssh-keygen tar; do
  command -v "$program" >/dev/null || { echo "::error::no $program after installing paperboat-cli"; exit 1; }
done
# it says why it skips an index and still ends well: its words are what tells
paperboat index update 2>&1 | tee /tmp/index
grep -q 'paperboatlab fetched' /tmp/index || { echo "::error::paperboat could not read its index"; exit 1; }
