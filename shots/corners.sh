#!/usr/bin/env bash
# corners.sh <radius> <picture.webp>...   makes what lies outside a window's rounded border clear, in place.
# <radius> is the border's radius in pixels of the page (a dialog of the apps: 14); the pictures are at scale 2.
# Only for a picture that is cut exactly at the window's border. Doing it twice changes nothing.
set -euo pipefail
r=$(($1 * 2 + 2)); shift   # two pixels more, or a thin dark line stays along the curve
for f in "$@"; do
  s=$(magick identify -format '%w %h' "$f"); w=${s% *} h=${s#* }
  nice magick "$f" \( -size "${w}x${h}" xc:black -fill white -draw "roundrectangle 0,0 $((w - 1)),$((h - 1)) $r,$r" \) \
    -alpha off -compose CopyOpacity -composite -define webp:lossless=true "$f.new.webp"
  mv "$f.new.webp" "$f"
done
