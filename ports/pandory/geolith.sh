#!/bin/sh
# Geolith (Neo Geo) for Pandory DX. Lives in <card>/roms_pandory/scripts/; the program is in <card>/pandory/geolith/.
BIN_NAME="geolith"
GAME_DIR=""
for DIR in \
    "/media/usb0/pandory/geolith" \
    "/media/sdcard/pandory/geolith" \
    "/mnt/sdcard/pandory/geolith" \
    "/media/mmcblk1p1/pandory/geolith"
do
    if [ -x "${DIR}/${BIN_NAME}" ]; then GAME_DIR="$DIR"; break; fi
done
if [ -z "$GAME_DIR" ]; then echo "ERROR: Could not find ${BIN_NAME}" >&2; exit 1; fi
cd "$GAME_DIR" || exit 1
for GOV in /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor; do
    echo performance > "$GOV" 2>/dev/null
done
# No log normally. While a file called "debug" is in the game folder, geolith.log is written there, with frame timing.
LOG=/dev/null; PROFILE=0
if [ -e "${GAME_DIR}/debug" ]; then LOG="${GAME_DIR}/geolith.log"; PROFILE=1; fi
echo "governor: $(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor 2>/dev/null)" > "$LOG"
echo "stack limit: $(ulimit -s), $(grep -E 'MemAvailable|MemFree' /proc/meminfo 2>/dev/null | head -1)" >> "$LOG"
# Sound: the stock sound setup, then the stock card; SDL's "default" can be busy.
[ -x /usr/bin/av_config_hp.sh ] && /usr/bin/av_config_hp.sh --set-playback internal >/dev/null 2>&1
amixer cset name='Playback Path' 'HP' >/dev/null 2>&1
AUDIODEV=internal; export AUDIODEV
HOLD=""
for P in $(fuser /dev/snd/pcmC*p 2>/dev/null); do
    case "$P" in *[!0-9]*) continue;; esac
    HOLD="$HOLD $P($(cat "/proc/$P/comm" 2>/dev/null))"
done
echo "audio: /tmp/alsa_device.cfg = $(cat /tmp/alsa_device.cfg 2>/dev/null), AUDIODEV=$AUDIODEV, card held by:${HOLD:- nobody}" >> "$LOG"
# The cabinet's knob sets the volume; the program plays at its normal level.
echo "volume: mixer at $(amixer cget name='Master Playback Volume' 2>/dev/null | sed -n 's/.*: values=//p')" >> "$LOG"
# Your games go in <card>/roms_pandory/geolith, neogeo.zip in <card>/roms_pandory/bios
mkdir -p "${GAME_DIR}/../../roms_pandory/geolith" "${GAME_DIR}/../../roms_pandory/bios" 2>/dev/null
set -- ./"$BIN_NAME" "$@"
# GEOLITH_FRAMESKIP=0 draws every frame.
# GEOLITH_SCALE=integer, fit or stretch overrides the menu's picture size.
HOME="$GAME_DIR" \
GEOLITH_PROFILE=$PROFILE \
    "$@" >> "$LOG" 2>&1
EXIT_CODE=$?
echo "${BIN_NAME} exit code: $EXIT_CODE (128 + n: killed by signal n)" >> "$LOG"
unset BIN_NAME GAME_DIR DIR GOV LOG PROFILE HOLD P
exit "$EXIT_CODE"
