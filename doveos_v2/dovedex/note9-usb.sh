#!/bin/sh
# Runs on the HP host, owns only this native bootstrap and its scrcpy child.
set -eu
umask 077
B=${DOVEDEX_BASE:-/media/usb0/DoveOS-v2/dovedex}
R=/tmp/dovedex-runtime-v1
C=/tmp/dovedex-usb-runtime-v1
D=/tmp/dovedex-usb-bridge
M=/tmp/doveos-v2-root
serial=${1:-};shift
case "$serial" in ''|*[!A-Za-z0-9_-]*)exit 2;;esac
[ "${#serial}" -le 64 ] || exit 2
[ "${1:-}:${2:-}" = stream:usb ] || exit 2
fail(){ echo "$*";exit 4; }
[ ! -e "$R/session-lock" ] && [ ! -e /tmp/dex-legacy-native/live-running ] && [ ! -e /tmp/doveos-direct-display ] || fail 'Close the existing desktop stream first.'
(cd "$B";sha256sum -c note9-usb.sha256 >/dev/null) || fail 'Samsung USB bridge verification failed.'
mkdir -p "$D"
mkdir "$D/owned-session" 2>/dev/null || fail 'A Samsung USB session is already active or awaiting cleanup.'
echo $$ > "$D/owned-session/owner"
native= stream= native_audio= cleanup_failed=0 boot= original_dms= verified_phone=0
adb_text(){
 text_raw=$(/usr/sbin/chroot "$M" /usr/bin/env HOME=/root/.config/dovedex/adb-home LD_LIBRARY_PATH="$R/lib/android:$R/lib:/usr/lib/arm-linux-gnueabihf:/lib/arm-linux-gnueabihf" ADB_LIBUSB=1 "$R/dovedex-run" 8 "$R/adb-usb" -P 5040 -s "$serial" shell "$@") || return $?
 printf '%s\n' "$text_raw" | tr -d '\r'
}
# The caller already owns a running, guarded USB ADB service. Do not use an
# ADB client if it vanished: that could autostart an unguarded fork daemon.
adb_server_alive(){
 apid=$(cat "$R/server-usb.pid" 2>/dev/null || :)
 case "$apid" in ''|*[!0-9]*)return 1;;esac
 acmd=$(tr '\000' ' ' < "/proc/$apid/cmdline" 2>/dev/null || :)
 case "$acmd" in *"$R/dovedex-run 3600 $R/adb-usb -P 5040 nodaemon server"*)return 0;;*)return 1;;esac
}
cleanup(){
 set +e
 trap - EXIT;trap '' INT TERM HUP PIPE
 # Scrcpy/input/decoder must release first; then retire its owning DeX.
 if [ -n "$stream" ];then
  bridge_signal_child "$stream" "$B/backend.sh stream usb" || cleanup_failed=1
  n=0;while kill -0 "$stream" 2>/dev/null && [ "$n" -lt 45 ];do sleep 1;n=$((n+1));done
  if kill -0 "$stream" 2>/dev/null;then cleanup_failed=1;echo 'Samsung capture cleanup is still pending.';else wait "$stream" 2>/dev/null || :;fi
 fi
 if [ -n "$native_audio" ];then
  bridge_signal_child "$native_audio" "$B/note9-audio.sh" || cleanup_failed=1
  n=0;while kill -0 "$native_audio" 2>/dev/null && [ "$n" -lt 8 ];do sleep 1;n=$((n+1));done
  if kill -0 "$native_audio" 2>/dev/null;then cleanup_failed=1;echo 'Samsung audio cleanup is still pending.';else wait "$native_audio" 2>/dev/null || :;fi
 fi
 if [ -n "$native" ];then
  bridge_signal_child "$native" "$C/usb-bridge-armhf" || cleanup_failed=1
  n=0;while kill -0 "$native" 2>/dev/null && [ "$n" -lt 15 ];do sleep 1;n=$((n+1));done
  if kill -0 "$native" 2>/dev/null;then cleanup_failed=1;echo 'Samsung USB cleanup is still pending.';else wait "$native" 2>/dev/null || :;fi
 fi
 if [ "$verified_phone" = 1 ];then
  # Disconnect is allowed; a failed read is not evidence that state changed.
  if adb_server_alive;then
   after_boot=$(adb_text cat /proc/sys/kernel/random/boot_id 2>/dev/null || :)
   after_dms=$(adb_text getprop persist.log.tag.DMS 2>/dev/null || :)
   if [ "$after_boot" = "$boot" ] && [ "$after_dms" = "$original_dms" ];then
    echo 'ANDROID_DEVICE_USB_PHONE_BOOT_AND_DMS_UNCHANGED'
   else echo 'Phone state recheck unavailable or different; see Samsung USB diagnostics.';fi
  fi
 fi
 if [ "$cleanup_failed" = 0 ];then
  rm -f "$D/owned-session/owner";rmdir "$D/owned-session"
  echo 'ANDROID_DEVICE_USB_OWNED_PROCESSES_STOPPED'
 else echo 'Session ownership retained until pending cleanup is resolved.';fi
}
# Source only the already verified helper; make cleanup available before any
# extraction, interface claim or phone-side session is attempted.
. "$B/note9-usb-ownership.sh"
trap cleanup EXIT
trap 'exit 143' INT TERM HUP
adb_server_alive || fail 'The USB debugging service ended. Click Check, then open again.'
[ "$(adb_text getprop ro.product.model)" = SM-N960F ] || fail 'Unsupported Samsung USB bridge model.'
[ "$(adb_text getprop ro.build.fingerprint)" = 'samsung/crownltexx/crownlte:10/QP1A.190711.020/N960FXXU9FVG2:user/release-keys' ] || fail 'Unsupported Samsung USB bridge firmware.'
[ "$(adb_text getprop ro.serialno)" = "$serial" ] || fail 'Phone USB and debugging identities differ.'
boot=$(adb_text cat /proc/sys/kernel/random/boot_id)
case "$boot" in ????????-????-????-????-????????????);;*)fail 'Phone boot identity unavailable.';;esac
original_dms=$(adb_text getprop persist.log.tag.DMS);verified_phone=1
. "$B/note9-usb-state.sh"
state=$(adb_text 'timeout 5 dumpsys desktopmode')
if printf '%s\n' "$state" | bridge_display_id >/dev/null;then fail 'An existing Samsung desktop became active. Open again to use it.';fi
printf '%s\n' "$state" | grep '^ *mDesktopDisplayId=-1 *$' >/dev/null || fail 'Samsung display state is uncertain.'
adb_text 'timeout 5 dumpsys window policy' | grep '^ *mInputRestricted=false *$' >/dev/null || fail 'Unlock the phone, then open USB again.'
mkdir -p "$C"
gunzip -c "$B/note9-usb-runtime.tar.gz" | tar -xf - -C "$C"
(cd "$C";sha256sum -c contents.sha256 >/dev/null) || fail 'Samsung USB runtime verification failed.'
chmod 700 "$C/usb-bridge-armhf"
"$M/lib/ld-linux-armhf.so.3" --library-path "$C/lib:$M/usr/lib/arm-linux-gnueabihf:$M/lib/arm-linux-gnueabihf" "$C/usb-bridge-armhf" --list --serial "$serial" || fail 'No unique matching Samsung USB connection.'
native_audio_arg=
case "${8:-0}" in 0|1);;*)fail 'Invalid sound option.';;esac
if [ "${8:-0}" = 1 ];then
 /bin/sh "$B/note9-audio.sh" > "$B/diagnostics/note9-native-audio-session.log" 2>&1 </dev/null &
 native_audio=$!
 # First use also verifies and mounts the read-only audio runtime. Give that
 # initialization its own bounded window before starting the native session.
 n=0;while [ ! -S "$D/audio.sock" ] && kill -0 "$native_audio" 2>/dev/null && [ "$n" -lt 30 ];do sleep 1;n=$((n+1));done
 if [ -S "$D/audio.sock" ] && kill -0 "$native_audio" 2>/dev/null;then native_audio_arg=--audio;echo "ANDROID_DEVICE_NATIVE_AUDIO_READY wait_seconds=$n"
 else echo 'Samsung audio receiver unavailable; video continues. See native audio diagnostics.';fi
fi
echo 'Starting Samsung USB DeX without phone preparation or restart. Approve Start now on the unlocked phone.'
echo 'If Samsung does not start, select Samsung DeX under phone Settings > Connections > More connection settings > HDMI mode, then reconnect the phone USB cable.'
"$M/lib/ld-linux-armhf.so.3" --library-path "$C/lib:$M/usr/lib/arm-linux-gnueabihf:$M/lib/arm-linux-gnueabihf" "$C/usb-bridge-armhf" --serial "$serial" --parent "$$" --seconds 1800 $native_audio_arg > "$B/diagnostics/note9-usb.log" 2>&1 </dev/null &
native=$!
deadline=$(($(date +%s)+85));display=
while kill -0 "$native" 2>/dev/null && [ "$(date +%s)" -lt "$deadline" ];do
 adb_server_alive || break
 state=$(adb_text 'timeout 5 dumpsys desktopmode' 2>/dev/null || :)
 display=$(printf '%s\n' "$state" | bridge_display_id || :)
 if [ -n "$display" ] && grep -q '^DOVEDEX_USB_BRIDGE_READY ' "$B/diagnostics/note9-usb.log";then break;fi
 display=;sleep 1
done
[ -n "$display" ] && kill -0 "$native" 2>/dev/null || fail 'Samsung USB DeX did not become ready. Follow the HDMI setting/reconnect steps above; see diagnostics/note9-usb.log.'
[ "$(adb_text cat /proc/sys/kernel/random/boot_id)" = "$boot" ] || fail 'Phone restarted; open again after unlocking.'
printf '%s\n' "$state" > "$B/diagnostics/note9-usb-desktop.txt"
echo "ANDROID_DEVICE_USB_CURRENT_SAMSUNG_DESKTOP=$display"
export DOVEDEX_BASE="$B" DOVEDEX_USB_BRIDGE_CHILD=1
/usr/sbin/chroot "$M" /usr/bin/env HOME=/root DISPLAY="${DISPLAY:-:7}" GTK_PATH=/tmp/doveos-theme/gtk-modules GDK_PIXBUF_MODULE_FILE=/tmp/doveos-v2-pixbuf.cache LD_LIBRARY_PATH="$R/lib/android:$R/lib:/usr/lib/arm-linux-gnueabihf:/lib/arm-linux-gnueabihf" /bin/sh "$B/backend.sh" "$@" </dev/null &
stream=$!
while kill -0 "$stream" 2>/dev/null && kill -0 "$native" 2>/dev/null;do sleep 1;done
result=0
if ! kill -0 "$stream" 2>/dev/null;then wait "$stream" || result=$?;stream=;fi
exit "$result"
