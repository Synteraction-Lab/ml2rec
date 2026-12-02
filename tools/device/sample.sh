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
# Each command is a broadcast with -es ml2rec_cmd, which reaches the running app without pausing it: a
# pause is a gap in the recording. start launches the app first if it is not running.
set -e
cd "$(dirname "$0")/../.."
PKG=${PKG:-io.github.frostyalien.ml2rec.recorder}
ACTIVITY=$PKG/com.unity3d.player.UnityPlayerActivity
ACTION=io.github.frostyalien.ml2rec.COMMAND
send() { adb shell am broadcast -a "$ACTION" -p "$PKG" "$@"; }
COMMAND=$1
[ $# -gt 0 ] && shift
case $COMMAND in
  start)
    if ! adb shell pidof "$PKG" > /dev/null; then
      adb shell am start -n "$ACTIVITY"
      sleep 5  # the sample listens once its scene has loaded
    fi
    EXTRAS="--es ml2rec_cmd start"
    [ -n "$1" ] && EXTRAS="$EXTRAS --es preset $1"
    [ -n "$2" ] && EXTRAS="$EXTRAS --es label $2"
    send $EXTRAS
    ;;
  stop | discard)
    send --es ml2rec_cmd "$COMMAND"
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
    sed -n 2,12p "$0"
    exit 1
    ;;
esac
