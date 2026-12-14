#!/usr/bin/env bash
set -Eeuo pipefail

SOURCE_URL="${SOURCE_URL:-https://github.com/78/xiaozhi-esp32.git}"
SOURCE_TAG="${SOURCE_TAG:-v2.6.0}"
SOURCE_DIR="${SOURCE_DIR:-/workspace/xiaozhi-esp32}"
OUTPUT_DIR="${OUTPUT_DIR:-/out}"
BOARD="${BOARD:-movecall/moji-esp32s3}"
LANGUAGE="${LANGUAGE:-vi-VN}"
WAKE_WORD="${WAKE_WORD:-wn9_alexa}"

case "$BOARD" in
  "movecall/moji-esp32s3")
    OVERLAY_PROFILE="moji"
    DEFAULT_BUILD_NAME="movecall-moji-esp32s3"
    FIRMWARE_PREFIX="moji-smart-display"
    DISPLAY_PROFILE="Movecall Moji circular LCD"
    ;;
  "quandong/esp32-s3-spi-2.8")
    OVERLAY_PROFILE="quandong-28"
    DEFAULT_BUILD_NAME="quandong-s3-dev"
    FIRMWARE_PREFIX="quandong-s3-smart-display"
    DISPLAY_PROFILE="Quandong / LCDWiki 2.8-inch ILI9341 SPI, landscape 320x240"
    ;;
  "nologo/xingzhi-cube-0.96oled-wifi")
    OVERLAY_PROFILE="xingzhi-096"
    DEFAULT_BUILD_NAME="nologo-xingzhi-cube-0.96oled-wifi"
    FIRMWARE_PREFIX="xingzhi-cube-smart-display"
    DISPLAY_PROFILE="Xingzhi Cube 0.96-inch OLED"
    ;;
  *)
    printf 'ERROR: Unsupported board profile: %s\n' "$BOARD" >&2
    exit 1
    ;;
esac

BUILD_NAME="${BUILD_NAME:-$DEFAULT_BUILD_NAME}"

mkdir -p "$OUTPUT_DIR" "$(dirname "$SOURCE_DIR")"
exec > >(tee "$OUTPUT_DIR/build.log") 2>&1
say() { printf '\n[%s] %s\n' "$(date -u +%FT%TZ)" "$*"; }
fail() { say "ERROR: $*"; exit 1; }

say "XiaoZhi Smart Display build started"
say "Source: $SOURCE_URL @ $SOURCE_TAG"
say "Board: $BOARD / $BUILD_NAME"
say "Display profile: $DISPLAY_PROFILE"
say "Language: $LANGUAGE"
say "Wake Word: $WAKE_WORD (Alexa)"

if [[ "$WAKE_WORD" != "wn9_alexa" ]]; then
  say "WARNING: This package defaults to Alexa. WAKE_WORD was overridden to $WAKE_WORD."
fi

if [[ ! -d "$SOURCE_DIR/.git" ]]; then
  if [[ -n "$(ls -A "$SOURCE_DIR" 2>/dev/null || true)" ]]; then
    fail "SOURCE_DIR exists and is not a Git repository: $SOURCE_DIR. Use an empty ./source directory."
  fi
  say "Cloning upstream repository and submodules"
  git clone --depth 1 --branch "$SOURCE_TAG" --recurse-submodules "$SOURCE_URL" "$SOURCE_DIR"
else
  say "Refreshing mounted source checkout"
  git -C "$SOURCE_DIR" fetch --tags --force origin
  git -C "$SOURCE_DIR" checkout --force --detach "$SOURCE_TAG"
  git -C "$SOURCE_DIR" submodule update --init --recursive
  git -C "$SOURCE_DIR" clean -fd
fi

ACTUAL_TAG="$(git -C "$SOURCE_DIR" describe --tags --exact-match 2>/dev/null || true)"
[[ "$ACTUAL_TAG" == "$SOURCE_TAG" ]] || fail "Expected tag $SOURCE_TAG but found '${ACTUAL_TAG:-no exact tag}'"

say "Applying Smart Display overlay: $OVERLAY_PROFILE"

case "$OVERLAY_PROFILE" in
  moji|quandong-28)
    python3 /opt/moji/apply_moji_smart_display.py "$SOURCE_DIR" --board "$BOARD"
    ;;
  xingzhi-096)
    python3 /opt/moji/apply_xingzhi_smart_display.py "$SOURCE_DIR"
    ;;
esac
[[ -f "${IDF_PATH:-/opt/esp/idf}/export.sh" ]] || fail "ESP-IDF export.sh not found in container image"
# shellcheck disable=SC1090
source "${IDF_PATH:-/opt/esp/idf}/export.sh"
cd "$SOURCE_DIR"
say "ESP-IDF version"
idf.py --version

say "Checking board and resolving managed ESP-SR component"
python3 scripts/build.py --list-boards | tee "$OUTPUT_DIR/boards.txt"
grep -Fq "$BOARD" "$OUTPUT_DIR/boards.txt" || fail "Board $BOARD not listed by this tag"
# build.py reads WakeNet model definitions from managed_components. Resolve them
# before listing/validating the requested model on a clean checkout.
idf.py set-target esp32s3
idf.py reconfigure
python3 scripts/build.py --list-wake-words | tee "$OUTPUT_DIR/wake-words.txt"
grep -Fq "$WAKE_WORD" "$OUTPUT_DIR/wake-words.txt" || fail "Wake Word model $WAKE_WORD is not present in this ESP-SR component"

say "Building Smart Display for $BOARD"
rm -rf "$OUTPUT_DIR/firmware"
mkdir -p "$OUTPUT_DIR/firmware"
python3 scripts/build.py \
  "$BOARD" \
  --name "$BUILD_NAME" \
  --language "$LANGUAGE" \
  --wake-word "$WAKE_WORD" \
  --zip

say "Collecting artifacts"
find releases -maxdepth 1 -type f -name '*.zip' \
  -print -exec cp -f {} "$OUTPUT_DIR/firmware/" \; 2>/dev/null || true
if [[ -f build/merged-binary.bin ]]; then
  cp -f build/merged-binary.bin "$OUTPUT_DIR/firmware/${FIRMWARE_PREFIX}-merged.bin"
fi
if [[ -f sdkconfig ]]; then cp -f sdkconfig "$OUTPUT_DIR/firmware/sdkconfig"; fi
if [[ -d build ]]; then
  find build -maxdepth 2 -type f \( -name '*.bin' -o -name '*.elf' -o -name '*.map' \) \
    -exec cp -f {} "$OUTPUT_DIR/firmware/" \; 2>/dev/null || true
fi

git diff --binary > "$OUTPUT_DIR/moji-smart-display-source.patch"
git rev-parse HEAD > "$OUTPUT_DIR/source-commit.txt"
printf '%s\n' "$SOURCE_TAG" > "$OUTPUT_DIR/source-tag.txt"
printf '%s\n' "$WAKE_WORD" > "$OUTPUT_DIR/wake-word.txt"
printf '%s\n' "$LANGUAGE" > "$OUTPUT_DIR/language.txt"
cat > "$OUTPUT_DIR/firmware-details.txt" <<DETAILS
Project: XiaoZhi Smart Display overlay
Upstream: 78/xiaozhi-esp32 @ $SOURCE_TAG
Board: $BOARD
Display: $DISPLAY_PROFILE
Build name: $BUILD_NAME
Language: $LANGUAGE
Wake Word: $WAKE_WORD
Display pages: Analog, Digital, Lunar, Weather, Emotion; Assistant uses native XiaoZhi conversation UI.
MCP tools: self.display.set_page, self.display.next_page, self.display.set_auto_rotate, self.display.set_weather, self.display.set_emotion, self.weather.set_city, self.weather.refresh, self.music.play_song, self.music.stop, self.radio.play, self.radio.stop, self.radio.list_stations, self.wellness.set_break, self.wellness.breathing, self.wellness.set_daily, self.reminder.manage, self.pomodoro.control
Wellness audio: seven original OGG/Opus chimes generated and embedded at build time
Wellness voice: optional Vietnamese OGG/Opus female voice clips when supplied in patch/sounds/vi-VN
Audio queue: defer reminder playback during voice conversations and media playback
DETAILS

if ! find "$OUTPUT_DIR/firmware" -maxdepth 1 -type f \( -name '*.bin' -o -name '*.zip' \) | grep -q .; then
  fail "Build returned without a firmware .bin/.zip. Inspect build.log."
fi
( cd "$OUTPUT_DIR" && find firmware -maxdepth 1 -type f -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS.txt )
say "BUILD COMPLETED. Artifacts are in $OUTPUT_DIR/firmware"
