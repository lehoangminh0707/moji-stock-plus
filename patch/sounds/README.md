# Moji Wellness Audio

The overlay generates seven original, soft notification chimes during the Docker
build and embeds them as mono 48 kHz OGG/Opus assets:

- `moji_wellness_break.ogg`: paired warm chime for rest breaks
- `moji_wellness_water.ogg`: light, droplet-like cue for hydration
- `moji_wellness_eyes.ogg`: slow, soft double bell for eye relaxation
- `moji_wellness_move.ogg`: three-note cue for standing/movement
- `moji_wellness_breathing.ogg`: low, calm cue for breathing
- `moji_wellness_focus.ogg`: short cue for focus sessions
- `moji_wellness_pomodoro.ogg`: three-note completion cue

The generator is `patch/generate_moji_chimes.py`; it uses the Python standard
library and ffmpeg. The Docker builder installs ffmpeg and invokes the generator
from the overlay patcher before ESP-IDF configures CMake, so CMake's audio asset
file glob sees the generated files.

## Vietnamese voice clips

The firmware has an optional voice stage after each chime. It is enabled
automatically per clip when its OGG file exists in `patch/sounds/vi-VN/`.
The intended voice is a warm, gentle female Vietnamese voice. See
`patch/sounds/vi-VN/voice_lines.md` for the exact scripts and voice direction.

After generating/downloading the separate MP3 clips, run:

```bash
./patch/import_moji_voice_assets.sh /path/to/generated-mp3-files
```

Then rebuild. The importer converts supplied MP3 files to mono 48 kHz OGG/Opus.
Missing clips are left disabled; their corresponding reminder still plays its
dedicated chime and is not lost. No male/robotic placeholder voice is substituted.

## Playback policy

Reminder audio is serialized through the existing Application/AudioService path.
It waits while XiaoZhi is listening/speaking, upgrading, or Moji Media is playing;
then plays the reminder chime and its voice clip (when present). The reminder
queue is deduplicated by reminder kind/source ID to avoid repeated playback of
the same pending event. General breathing-phase cues use the same serialized
queue, so they cannot overlap a reminder.
