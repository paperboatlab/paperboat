#!/bin/sh
# fetch.sh <dir> [<repo>=<version> ...]: the release files the journeys install, into <dir>: paperboat's rpms (cli,
# devel, launcher) and each app's Linux x86_64 tarball (archives.ts: never a Mac's beside it). The newest release of
# each (betas included) unless a version is given:
#   ./fetch.sh .run/dist julix=0.1.0-beta.13 paperboat=0.2.0-beta.12
set -eu
dir=$1; shift
mkdir -p "$dir"
# GitHub answers 504 for minutes at a time: each ask of it is tried again after growing pauses, and then fails the fetch
# (paperboat-examples#60). FETCH_PAUSES: archives.test.ts shortens them
ask() {
  for pause in ${FETCH_PAUSES:-5 15 45 90}; do
    gh "$@" && return
    echo "fetch.sh: gh $1 $2 failed: trying again in $pause s" >&2
    sleep "$pause"
  done
  gh "$@"
}
for repo in paperboat simplicial julix malachite articula; do
  v=$(for a in "$@"; do case $a in ("$repo="*) echo "${a#*=}" ;; esac; done)
  tag=${v:+v$v}
  # break createdAt ties by publishedAt so a stable release published after a same-commit nightly wins
  [ -n "$tag" ] || tag=$(ask release list -R "paperboatlab/$repo" -L 30 --json tagName,isDraft,createdAt,publishedAt \
    -q '[.[] | select(.isDraft | not)] | sort_by(.createdAt, .publishedAt) | last | .tagName')
  case $repo in paperboat) old='paperboat-*.x86_64.rpm' ;; *) old="$repo-*.tar.gz" ;; esac
  rm -f "$dir"/$old
  pat=$old
  # an app's release has an archive per machine (pb#415): <app>-<version>.tar.gz or its -linux-x86_64 name is the one
  # the journeys install, never <app>-<version>-darwin-arm64.tar.gz (a second release of the app to setup.ts), nor
  # <app>-<version>-app.tar.gz, the app's package for the package index (Malachite's, from 0.16.0)
  if [ "$repo" != paperboat ]; then
    names=$(ask release view "$tag" -R "paperboatlab/$repo" --json assets -q '.assets[].name')  # no pipe: a failure ends here
    pat=$(printf '%s\n' "$names" | awk -v r="$repo" '
      $0 ~ "^" r "-[0-9][^/]*\\.tar\\.gz$" && (/-linux-x86_64\.tar\.gz$/ || !/-(linux|darwin|windows)-[a-z0-9_]+\.tar\.gz$/) && !/-app\.tar\.gz$/')
    [ "$(printf '%s\n' "$pat" | grep -c .)" = 1 ] || { echo "fetch.sh: $repo $tag has no single Linux archive: $pat" >&2; exit 1; }
  fi
  ask release download "$tag" -R "paperboatlab/$repo" -p "$pat" -D "$dir" --clobber  # a try cut short left some
  echo "$repo $tag"
done
