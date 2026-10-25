#!/bin/sh
# Convert any audio file (voice memo .m4a, .mp3, .aiff, .wav) to the clock's
# clip format: mono, 8-bit unsigned PCM, 16 kHz WAV. Uses macOS afconvert.
#
#   tools/convert-clip.sh ~/Downloads/"Good Morning.m4a" data/good-morning.wav
#
# Then upload every clip in data/ with: pio run -t uploadfs
set -e
if [ $# -ne 2 ]; then
  echo "usage: $0 <input audio> <output .wav>" >&2
  exit 1
fi
afconvert -f WAVE -d UI8@16000 -c 1 "$1" "$2"
bytes=$(wc -c < "$2" | tr -d ' ')
echo "$2: $bytes bytes, about $((bytes / 16000)) s. Clip space is about 1,400,000 bytes total."
