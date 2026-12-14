#!/usr/bin/env bash
set -Eeuo pipefail

INPUT_DIR="${1:-}"
if [[ -z "$INPUT_DIR" || ! -d "$INPUT_DIR" ]]; then
  echo "Usage: $0 <directory-containing-moji-voice-mp3-files>" >&2
  exit 2
fi
command -v ffmpeg >/dev/null || { echo "ffmpeg is required" >&2; exit 1; }

OUTPUT_DIR="$(cd "$(dirname "$0")" && pwd)/sounds/vi-VN"
mkdir -p "$OUTPUT_DIR"

names=(
  moji_voice_break
  moji_voice_water
  moji_voice_eyes
  moji_voice_move
  moji_voice_breathing
  moji_voice_focus
  moji_voice_custom
  moji_voice_pomodoro
)
for name in "${names[@]}"; do
  source="$INPUT_DIR/$name.mp3"
  [[ -f "$source" ]] || { echo "[skip] missing $source"; continue; }
  ffmpeg -hide_banner -loglevel error -y -i "$source" -vn \
    -ac 1 -ar 48000 -c:a libopus -b:a 40k -vbr on \
    -compression_level 10 -frame_duration 20 -application audio \
    "$OUTPUT_DIR/$name.ogg"
  echo "[voice] $OUTPUT_DIR/$name.ogg"
done
