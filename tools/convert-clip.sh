#!/bin/sh
# Convert any audio file (voice memo .m4a, .mp3, .aiff, .wav) to the clock's
# clip format: mono, 8-bit unsigned PCM, 16 kHz WAV. macOS afconvert makes a
# 16-bit copy first; level-clip.py then lifts and evens out the voice before
# the drop to 8 bits (without it, phone recordings come out gritty).
#
#   tools/convert-clip.sh ~/Downloads/"Good Morning.m4a" data/good-morning.wav [level]
#
# level (0 to 1) bakes a volume into the clip; see level-clip.py. Use it with
# the clock's volume at 100%.
#
# Then upload every clip in data/ with: pio run -e e32r40t-ota -t uploadfs
set -e
if [ $# -lt 2 ] || [ $# -gt 3 ]; then
  echo "usage: $0 <input audio> <output .wav> [level 0-1]" >&2
  exit 1
fi
tmp=$(mktemp -t clip).wav
trap 'rm -f "$tmp"' EXIT
afconvert -f WAVE -d LEI16@16000 -c 1 "$1" "$tmp"
python3 -I "$(dirname "$0")/level-clip.py" "$tmp" "$2" ${3:+"$3"}
bytes=$(wc -c < "$2" | tr -d ' ')
echo "$2: $bytes bytes, about $((bytes / 16000)) s. Clip space is about 1,400,000 bytes total."
