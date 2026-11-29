#!/bin/sh
# Runs one device probe or recording on the headset and pulls its results.
#
#   tools/device/run.sh NAME [key value ...] [--kill-after SECONDS]
#
# NAME labels the output folder. key/value pairs become intent extras for the probe app, for
# example: tools/device/run.sh s7 mode record rgb camera2 streams cv,mr duration 600
# --kill-after force-stops the app after that many seconds (the kill test).
# Results land in artifacts/device/<UTC>_<NAME>/ with logcat and 1 Hz device metrics.
set -e
cd "$(dirname "$0")/../.."
PKG=io.github.frostyalien.ml2rec.sample
NAME=$1
shift
EXTRAS=""
KILL_AFTER=""
while [ $# -gt 0 ]; do
  if [ "$1" = "--kill-after" ]; then KILL_AFTER=$2; shift 2; continue; fi
  EXTRAS="$EXTRAS -e $1 $2"
  shift 2
done
OUT="artifacts/device/$(date -u +%Y%m%dT%H%M%SZ)_$NAME"
mkdir -p "$OUT"
ACTIVITY=$(adb shell cmd package resolve-activity --brief "$PKG" | tail -1 | tr -d '\r')
DEVICE_DIR="/sdcard/Android/data/$PKG/files/runs"
BEFORE=$(adb shell ls "$DEVICE_DIR" 2>/dev/null | tr -d '\r' | sort | tail -1)

adb shell am force-stop "$PKG"
adb logcat -c
adb shell am start -n "$ACTIVITY" $EXTRAS > /dev/null
echo "started $ACTIVITY $EXTRAS"
python3 tools/device/metrics.py "$PKG" "$OUT/metrics.csv" &
METRICS=$!
adb logcat -v threadtime > "$OUT/logcat.txt" &
LOGCAT=$!
trap 'kill $METRICS $LOGCAT 2>/dev/null || true' EXIT

START=$(date +%s)
RUN=""
while true; do
  sleep 5
  LATEST=$(adb shell ls "$DEVICE_DIR" 2>/dev/null | tr -d '\r' | sort | tail -1)
  if [ -n "$LATEST" ] && [ "$LATEST" != "$BEFORE" ]; then RUN=$LATEST; fi
  if [ -n "$KILL_AFTER" ] && [ $(( $(date +%s) - START )) -ge "$KILL_AFTER" ]; then
    adb shell am force-stop "$PKG"
    echo "force-stopped after $KILL_AFTER s"
    sleep 2
    break
  fi
  if [ -n "$RUN" ] && adb shell ls "$DEVICE_DIR/$RUN/done.json" > /dev/null 2>&1; then break; fi
  if ! adb shell pidof "$PKG" > /dev/null 2>&1 && [ $(( $(date +%s) - START )) -gt 20 ]; then
    echo "the app is no longer running"
    break
  fi
done
if [ -n "$RUN" ]; then
  adb pull "$DEVICE_DIR/$RUN" "$OUT/device" > /dev/null
  echo "pulled $RUN -> $OUT/device"
fi
echo "$OUT"
