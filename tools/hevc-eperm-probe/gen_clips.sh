#!/usr/bin/env bash
# Génère les deux clips HEVC Main 8 bits ~60 images du protocole A/B.
# Usage : ./gen_clips.sh [répertoire_de_sortie] [ffmpeg]
set -euo pipefail

OUT="${1:-./clips}"
FFMPEG="${2:-ffmpeg}"
mkdir -p "$OUT"

common=(
  -hide_banner -loglevel error -y
  -f lavfi -i 'testsrc2=size=1280x720:rate=25'
  -frames:v 60 -an
  -c:v libx265 -preset veryfast -crf 28
  -profile:v main -pix_fmt yuv420p -tag:v hvc1
)

"$FFMPEG" "${common[@]}" \
  -x265-params 'keyint=60:min-keyint=60:scenecut=0:bframes=0:log-level=error' \
  "$OUT/hevc-main60-nob.h265.mp4"

"$FFMPEG" "${common[@]}" \
  -x265-params 'keyint=60:min-keyint=60:scenecut=0:bframes=2:b-adapt=0:log-level=error' \
  "$OUT/hevc-main60-b.h265.mp4"

for f in "$OUT"/hevc-main60-*.mp4; do
  echo "== $f =="
  ffprobe -v error -select_streams v:0 \
    -show_entries stream=codec_name,profile,pix_fmt,width,height,nb_frames,has_b_frames \
    -of default=noprint_wrappers=1 "$f"
done
