#!/bin/sh
# fetch.sh <dir> [<repo>=<version> ...]: the release files the journeys install, into <dir>: paperboat's rpms (cli,
# devel, launcher) and each app's tarball. The newest release of each (betas included) unless a version is given:
#   ./fetch.sh .run/dist julix=0.1.0-beta.13 paperboat=0.2.0-beta.12
set -eu
dir=$1; shift
mkdir -p "$dir"
for repo in paperboat simplicial julix malachite articula; do
  v=$(for a in "$@"; do case $a in "$repo="*) echo "${a#*=}" ;; esac; done)
  tag=${v:+v$v}
  [ -n "$tag" ] || tag=$(gh release list -R "paperboatlab/$repo" -L 30 --json tagName,isDraft,createdAt \
    -q '[.[] | select(.isDraft | not)] | sort_by(.createdAt) | last | .tagName')
  case $repo in paperboat) pat='paperboat-*.x86_64.rpm' ;; *) pat="$repo-*.tar.gz" ;; esac
  rm -f "$dir"/$pat
  gh release download "$tag" -R "paperboatlab/$repo" -p "$pat" -D "$dir"
  echo "$repo $tag"
done
