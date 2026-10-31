#!/usr/bin/env bash
# Converts a source clip into raw 480x320 little-endian RGB565 frames at 24fps for the Pi.
# Usage: tools/encode_video.sh <input> <output.rgb565>
set -euo pipefail
in="$1"; out="$2"
# The source holds ~30 unique frames/s inside a 60fps stream; fps=24 resamples by timestamp so speed is preserved.
ffmpeg -v error -i "$in" \
  -vf "fps=24,scale=480:320:force_original_aspect_ratio=increase:flags=lanczos,crop=480:320" \
  -sws_dither bayer -pix_fmt rgb565le -f rawvideo -y "$out"
echo "$(( $(stat -c %s "$out") / 307200 )) frames -> $out"
