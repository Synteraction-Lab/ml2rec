#!/bin/sh
# Drives the recorder sample on the headset over adb.
#
#   tools/device/sample.sh start [PRESET] [LABEL]   start a recording; PRESET is a preset or a config asset's
#                                                   name (default: the one chosen on the panel)
#   tools/device/sample.sh stop                     stop it and keep it
#   tools/device/sample.sh discard                  stop it and delete it, or delete the last one
#   tools/device/sample.sh pull [DIR]               copy every recording to DIR (default artifacts/sample)
#   tools/device/sample.sh log                      follow what the sample says
#
# Each command is an intent with -e ml2rec_cmd: it launches the app, or reaches it while it runs.
set -e
cd "$(dirname "$0")/../.."
PKG=${PKG:-io.github.frostyalien.ml2rec.recorder}
ACTIVITY=$PKG/com.unity3d.player.UnityPlayerActivity
COMMAND=$1
[ $# -gt 0 ] && shift
case $COMMAND in
  start)
    EXTRAS="-e ml2rec_cmd start"
    [ -n "$1" ] && EXTRAS="$EXTRAS -e preset $1"
    [ -n "$2" ] && EXTRAS="$EXTRAS -e label $2"
    adb shell am start -n "$ACTIVITY" $EXTRAS
    ;;
  stop | discard)
    adb shell am start -n "$ACTIVITY" -e ml2rec_cmd "$COMMAND"
    ;;
  pull)
    DIR=${1:-artifacts/sample}
    mkdir -p "$DIR"
    adb pull "/sdcard/Android/data/$PKG/files/recordings/." "$DIR"
    ;;
  log)
    adb logcat -s Unity | grep --line-buffered "ml2rec sample"
    ;;
  *)
    sed -n 2,11p "$0"
    exit 1
    ;;
esac
