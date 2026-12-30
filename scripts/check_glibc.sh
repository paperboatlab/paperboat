#!/usr/bin/env bash
# usage: scripts/check_glibc.sh <package.rpm|package.deb>... : no program or library in the packages needs a glibc newer
# than 2.38, the one docs/reference/requirements.md promises; names each file, symbol and version that does. What is
# built on a newer system can ask for more without saying so: 0.20.0's paperboat-station, from Fedora 43, wanted
# GLIBC_2.42's cfsetispeed and cfsetospeed and didn't start on Ubuntu 24.04. package.yml's rpm-x64 and deb-x64.
# Needs objdump, and rpm2cpio and cpio for an rpm, dpkg-deb for a deb.
set -euo pipefail
[ $# -gt 0 ] || { sed -n 2p "$0" >&2; exit 2; }
max=2.38
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
checked=0 failed=0
for package; do
  root=$(mktemp -d "$tmp/XXXXXX")
  case $package in
    *.rpm) rpm2cpio "$package" | (cd "$root" && cpio -idm --quiet) ;;
    *.deb) dpkg-deb -x "$package" "$root" ;;
    *) echo "check_glibc.sh: $package is neither an rpm nor a deb" >&2; exit 2 ;;
  esac
  find "$root" -type f -print0 > "$tmp/files"
  while IFS= read -r -d '' file; do
    [ "$(head -c 4 "$file" | tr -d '\0')" = $'\x7fELF' ] || continue
    checked=$((checked + 1))
    # the versions it asks its libraries for: glibc refuses to start it over any one of them that it doesn't have
    versions=$(objdump -p "$file" | awk '/^Version References:/ { on = 1 } on && NF == 4 && $4 ~ /^GLIBC_/ { print $4 }')
    for version in $versions; do
      # DT_RELR is glibc 2.36's; any other name without a number is refused, as 2.42 brought some of those too
      [ "$version" = GLIBC_ABI_DT_RELR ] && continue
      number=${version#GLIBC_}
      [[ $number =~ ^[0-9.]+$ ]] && [ "$(printf '%s\n%s\n' "$number" "$max" | sort -V | tail -n 1)" = "$max" ] && continue
      symbols=$(objdump -T "$file" | awk -v v="$version" 'NF > 1 { n = $(NF - 1); gsub(/[()]/, "", n) } n == v { print $NF }')
      for symbol in $symbols; do
        echo "::error::${package##*/}: ${file#"$root"}: $symbol needs $version, newer than glibc $max" >&2
      done
      [ -n "$symbols" ] || echo "::error::${package##*/}: ${file#"$root"} needs $version, newer than glibc $max" >&2
      failed=1
    done
  done < "$tmp/files"
done
[ "$checked" -gt 0 ] || { echo "check_glibc.sh: no program or library in $*" >&2; exit 2; }
[ "$failed" = 0 ] || exit 1
echo "$checked programs and libraries need no glibc newer than $max"
