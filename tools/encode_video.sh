#!/usr/bin/env bash
# Converts a source clip into an 800x480 30fps H.264 clip for the Pi's hardware decoder.
# Usage: tools/encode_video.sh <input> <output.mp4>
set -euo pipefail
in="$1"; out="$2"
# fps=30 resamples by timestamp, so a 60fps stream holding ~30 unique frames keeps its speed.
# Baseline-friendly settings (no B-frames, yuv420p) keep the bcm2835 decoder happy; -g 30 makes looping seek cheap.
ffmpeg -v error -i "$in" -an \
  -vf "fps=30,scale=800:480:force_original_aspect_ratio=increase:flags=lanczos,crop=800:480" \
  -c:v libx264 -preset slow -crf 18 -profile:v high -level 4.0 -bf 0 -g 30 -pix_fmt yuv420p \
  -movflags +faststart -y "$out"
echo "$(ffprobe -v error -count_frames -show_entries stream=nb_read_frames -of csv=p=0 "$out") frames -> $out"
