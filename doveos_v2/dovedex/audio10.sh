#!/bin/sh
# Android10 playback capture. Phone approvals are always handled by the owner.
# Run as one owned backend child; video/input are independent of this helper.
set -eu
B=${DOVEDEX_BASE:-/media/usb0/DoveOS-v2/dovedex}
R=/tmp/dovedex-runtime-v1
adbname=$1;port=$2;serial=$3;delay=$4
case "$adbname:$port" in adb-usb:5040|adb-wifi:5039) ;;*) exit 2;;esac
case "$delay" in ''|*[!0-9]*) exit 2;;esac
[ "$delay" -le 250 ] || exit 2
adb_seconds=12
adb(){ HOME="$HOME/.config/dovedex/adb-home" ADB_LIBUSB=1 LD_LIBRARY_PATH="$R/lib/android:$R/lib:/usr/lib/arm-linux-gnueabihf:/lib/arm-linux-gnueabihf" "$R/dovedex-run" "$adb_seconds" "$R/$adbname" -P "$port" -s "$serial" "$@" </dev/null; }
apk_hash=4216b69b647aeec7cbe9ab7d991f406eb27ebc7f76e0d1fadd4c291d23eff03c
bridge_hash=31358833aeffeb6f6a0457697854a8732e847f1a6e40dae733ee4653bff1a45a
for entry in "$apk_hash audio10.apk" "$bridge_hash audio10-pcm";do
 hash=${entry%% *};name=${entry#* }
 actual=$(sha256sum "$B/$name")
 [ "${actual%% *}" = "$hash" ] || { echo 'Android10 audio payload verification failed; video continues.';exit 4; }
 cp "$B/$name" "$R/$name.next"
 actual=$(sha256sum "$R/$name.next");[ "${actual%% *}" = "$hash" ] || exit 4
 mv "$R/$name.next" "$R/$name"
done
chmod 700 "$R/audio10-pcm"
S="$R/audio10-$$"
umask 077;mkdir "$S"
receiver= speaker= forward= started=
cleanup(){
 trap - EXIT;trap '' INT TERM HUP PIPE
 [ -z "$receiver" ] || { kill -TERM "$receiver" 2>/dev/null || :;wait "$receiver" 2>/dev/null || :; }
 [ -z "$speaker" ] || { kill -TERM "$speaker" 2>/dev/null || :;wait "$speaker" 2>/dev/null || :; }
 # Release our local forward even when the phone roams or goes offline.
 # Bound remote cleanup below the backend's twenty-second audio grace period.
 adb_seconds=3
 if [ -n "$forward" ];then
  adb forward --remove tcp:27194 >/dev/null 2>&1 || :
  forward=
 fi
 # Stop only the matching helper this session launched; never stop another app.
 if [ -n "$started" ];then
  stopped=0
  adb shell am force-stop com.rom1v.sndcpy || stopped=$?
  echo AUDIO10_CAPTURE_STOP_RESULT="$stopped"
  projection=$(adb shell dumpsys media_projection) || projection=UNAVAILABLE
  if [ "$stopped" = 0 ] && printf '%s\n' "$projection" | grep -qF com.rom1v.sndcpy;then
   echo 'Audio capture is still active; retrying normal stop once.'
   adb shell am force-stop com.rom1v.sndcpy || :
  fi
  projection=$(adb shell dumpsys media_projection) || projection=UNAVAILABLE
  if [ "$projection" = UNAVAILABLE ] || printf '%s\n' "$projection" | grep -qF com.rom1v.sndcpy;then
   echo AUDIO10_CAPTURE_STOP_NOT_CONFIRMED
  else
   echo AUDIO10_CAPTURE_STOP_CONFIRMED
  fi
 fi
 [ -z "$forward" ] || adb forward --remove tcp:27194 >/dev/null 2>&1 || :
 rm -f "$S/pcm.fifo"
 rmdir "$S" 2>/dev/null || :
 echo AUDIO10_SESSION_CLEANED
}
trap cleanup EXIT
trap 'exit 143' INT TERM HUP
present=$(adb shell pm path com.rom1v.sndcpy | tr -d '\r')
if [ -n "$present" ];then
 path=${present#package:};actual=$(adb shell sha256sum "$path")
 [ "${actual%% *}" = "$apk_hash" ] || { echo 'An unmatched sndcpy app is installed. It was not replaced; video continues without sound.';exit 4; }
else
 # No -g, permission grant, appops, uninstall or replacement of another APK.
 adb install -t "$R/audio10.apk"
fi
approved=0
if adb shell dumpsys media_projection | grep -qF com.rom1v.sndcpy;then
 # An already approved helper can be waiting on accept(). Resume only a
 # verified unconnected listener, never an already consumed audio stream.
 sockets=$(adb shell cat /proc/net/unix) || sockets=
 printf '%s\n' "$sockets" | tr -d '\r' | awk '$4=="00010000" && $5=="0001" && $6=="01" && $NF=="@sndcpy" {found=1} END {exit !found}' || {
  echo 'Another sndcpy stream is active or unavailable. Stop it on the phone before reopening with sound.';exit 4;
 }
 approved=1
 echo 'Resuming the phone-approved audio helper waiting for DoveDeX.'
fi
if adb forward --list | grep -qE ' tcp:27194 |localabstract:sndcpy';then
 echo 'The Android10 sound port is occupied. Video continues without sound.';exit 4
fi
started=1
if [ "$approved" = 0 ];then
adb shell am start -n com.rom1v.sndcpy/.MainActivity
echo 'Android10 sound: allow the phone audio permission and Start now capture prompt. Set phone media volume to zero for dock-only sound.'
deadline=$(($(date +%s)+60))
while [ "$(date +%s)" -lt "$deadline" ];do
 if adb shell dumpsys media_projection | grep -qF com.rom1v.sndcpy;then approved=1;break;fi
 sleep 1
done
fi
[ "$approved" = 1 ] || { echo 'Audio capture was not approved within60 seconds. Video remains available; reopen with sound to retry.';exit 4; }
adb shell dumpsys package com.rom1v.sndcpy | grep -q 'android.permission.RECORD_AUDIO: granted=true' || { echo 'Playback-capture audio permission was not granted; video continues.';exit 4; }
adb forward tcp:27194 localabstract:sndcpy >/dev/null;forward=1
mkfifo "$S/pcm.fifo"
"$R/dovedex-run" 1800 chroot /proc/1/root "$R/dovedex-pcm" "$S/pcm.fifo" >"$B/diagnostics/audio10-speaker.log" 2>&1 </dev/null &
speaker=$!
"$R/dovedex-run" 1800 "$R/audio10-pcm" 1800 "$delay" >"$S/pcm.fifo" 2>"$B/diagnostics/audio10-pcm.log" &
receiver=$!
echo 'AUDIO10_PLAYING rate=48000 channels=2; only apps that permit playback capture.'
result=0;wait "$receiver" || result=$?;receiver=
exit "$result"
