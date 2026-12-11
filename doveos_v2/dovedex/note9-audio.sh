#!/bin/sh
# Host-side owned AAC -> PCM -> existing dock speaker helper. No phone app.
set -eu
umask 077
B=${DOVEDEX_BASE:-/media/usb0/DoveOS-v2/dovedex}
C=/tmp/dovedex-usb-runtime-v1
D=/tmp/dovedex-usb-bridge
R=/tmp/dovedex-runtime-v1
M=/tmp/doveos-v2-root
P=/media/usb0/DoveOS-v2/DovePlayer
L=/tmp/doveplayer-runtime
S="$D/owned-session/audio"
. "$B/note9-usb-ownership.sh"
receiver= speaker=
cleanup(){
 set +e;trap - EXIT;trap '' INT TERM HUP PIPE
 exec 3>&-
 if [ -n "$receiver" ];then bridge_signal_child "$receiver" "$C/note9-native-audio";wait "$receiver";fi
 if [ -n "$speaker" ];then bridge_signal_child "$speaker" "$R/dovedex-pcm";wait "$speaker";fi
 rm -f "$S/pcm.fifo" "$S/speaker.ready";rmdir "$S" 2>/dev/null || :
 echo ANDROID_DEVICE_NATIVE_AUDIO_SESSION_CLEANED
}
trap cleanup EXIT
trap 'exit 143' INT TERM HUP
test -d "$D/owned-session";mkdir "$S"
pcm_hash=$(sha256sum "$R/dovedex-pcm")
[ "${pcm_hash%% *}" = 83172b154bedff322a6a088701eee0a66d56fa6e829b6e03738329337a400e1d ] || { echo 'Speaker helper differs; native sound stopped.';exit 4; }
setup=$(sha256sum "$P/setup.sh")
[ "${setup%% *}" = 2759b8878b7aaba593c7d06781d5d8cfc7ab1580437e5a659aa520643aadd9fd ] || { echo 'DovePlayer runtime setup differs; native sound stopped.';exit 4; }
/bin/sh "$P/setup.sh"
(cd "$L/lib";sha256sum -c "$C/audio-libs.sha256") >/dev/null
mkfifo "$S/pcm.fifo"
# A temporary read/write owner allows the decoder to bind before Samsung's
# consent. Start the speaker only when audio arrives, avoiding its15s idle timer.
exec 3<> "$S/pcm.fifo"
"$M/lib/ld-linux-armhf.so.3" --library-path "$L/lib:$M/usr/lib/arm-linux-gnueabihf:$M/lib/arm-linux-gnueabihf" "$C/note9-native-audio" --speaker-sync > "$S/pcm.fifo" 2> "$B/diagnostics/note9-native-audio.log" 3>&- &
receiver=$!
until=$(($(date +%s)+100))
while kill -0 "$receiver" 2>/dev/null && [ "$(date +%s)" -lt "$until" ];do
 if grep -q '^ANDROID_DEVICE_NATIVE_AUDIO_DECODING ' "$B/diagnostics/note9-native-audio.log";then break;fi
 sleep 1
done
grep -q '^ANDROID_DEVICE_NATIVE_AUDIO_DECODING ' "$B/diagnostics/note9-native-audio.log" || { echo 'No Samsung AAC audio arrived; video continues.';exit 4; }
"$R/dovedex-run" 1800 "$R/dovedex-pcm" "$S/pcm.fifo" > "$B/diagnostics/note9-native-speaker.log" 2>&1 3>&- </dev/null &
speaker=$!
n=0
while kill -0 "$speaker" 2>/dev/null && [ "$n" -lt 5 ];do
 if grep -q '^DOVEDEX_PCM_READY ' "$B/diagnostics/note9-native-speaker.log";then break;fi
 sleep 1;n=$((n+1))
done
grep -q '^DOVEDEX_PCM_READY ' "$B/diagnostics/note9-native-speaker.log" || { echo 'Dock speaker did not become ready; video continues.';exit 4; }
: > "$S/speaker.ready"
exec 3>&-
echo 'ANDROID_DEVICE_NATIVE_AUDIO_PLAYING source=Samsung_USB_AAC output=dock_speakers'
result=0;wait "$receiver" || result=$?;receiver=
exit "$result"
