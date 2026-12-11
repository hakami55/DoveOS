#!/bin/sh
# Native Samsung DeX session. Default diagnostic trial: 120 seconds;
# DEX_LEGACY_SECONDS=0 runs until Exit DeX / Stop / disconnect.
set -eu
D=/tmp/dex-legacy-native
B=/media/usb0/DoveOS-v2/DovePlayer
Q=/tmp/doveplayer
M=/tmp/doveos-v2-root
R=/tmp/doveplayer-runtime
seconds=${DEX_LEGACY_SECONDS:-120}
demux=${DEX_LEGACY_DEMUX:-parser}
if [ -r "$D/demux-mode" ];then demux=$(cat "$D/demux-mode");fi
case "$demux" in parser|pes);;*)echo 'Invalid DeX demux mode.';exit 2;;esac
export DEX_LEGACY_DEMUX="$demux"
# RAM-only trial switch: "low-delay" asks the stock decoder for decode-order
# output. Only the analysed decoder build is accepted; anything else keeps the
# normal display-order path. The broker re-checks the loaded code itself.
decoder=display-order
if [ -r "$D/decoder-mode" ];then decoder=$(cat "$D/decoder-mode");fi
case "$decoder" in display-order|low-delay);;*)echo 'Invalid DeX decoder mode.';exit 2;;esac
DEX_LEGACY_LOW_DELAY=0
if [ "$decoder" = low-delay ];then
 omx_sum=$(sha256sum /usr/lib/libOMX.realtek.video.dec.so 2>/dev/null || :)
 if [ "${omx_sum%% *}" = 54e0a510ef05c57865ce3dd51cdb94f3824ce7719301b8419a1ec866e1331fe7 ];then DEX_LEGACY_LOW_DELAY=1
 else echo 'DEX_LEGACY_LOW_DELAY_DECLINED decoder build differs';fi
fi
export DEX_LEGACY_LOW_DELAY
case "$seconds" in ''|*[!0-9]*)exit 2;;esac
[ "$seconds" -le 600 ] || exit 2
mkdir -p "$Q"
mkdir "$D/live-running" 2>/dev/null || { echo 'DeX legacy trial already running.';exit 2; }
broker= audio= app= transport= input= owned=0
cleanup(){
 trap - EXIT INT TERM
 if [ "$owned" != 1 ];then rmdir "$D/live-running" 2>/dev/null || :;return;fi
 : > "$D/session.stop"
 # Release input and cursor while the display broker still owns the overlay.
 [ -z "$input" ] || { kill -TERM "$input" 2>/dev/null || :;wait "$input" 2>/dev/null || :; }
 [ -z "$app" ] || { kill -TERM "$app" 2>/dev/null || :;wait "$app" 2>/dev/null || :; }
 # The session stop flag requests RTSP teardown before closing USB channels.
 if [ -n "$transport" ];then
  for n in 1 2 3 4 5;do kill -0 "$transport" 2>/dev/null || break;sleep 1;done
  kill -TERM "$transport" 2>/dev/null || :;wait "$transport" 2>/dev/null || :
 fi
 for n in $(seq 1 15);do test ! -e "$Q/broker-child.pid" && break;sleep 1;done
 if [ -e "$Q/broker-child.pid" ];then
  echo 'DEX_LEGACY_BROKER_RETAINED_OWNED_BUFFERS';: > "$Q/retained"
 else
  [ -z "$broker" ] || { kill -TERM "$broker" 2>/dev/null || :;wait "$broker" 2>/dev/null || :; }
  rm -f "$Q/video.sock"
 fi
 [ -z "$audio" ] || { kill -TERM "$audio" 2>/dev/null || :;wait "$audio" 2>/dev/null || :; }
 rm -f "$Q/audio.sock" "$Q/core.pid"
 rmdir "$D/live-running" 2>/dev/null || :
 rmdir "$Q/playing" 2>/dev/null || :
}
trap cleanup EXIT
trap 'exit 143' INT TERM
trim_logs(){
 for file in "$D/transport-live.log" "$D/player-live.log" "$D/broker-live.log" "$D/audio-live.log" "$D/input-live.log";do
  [ -f "$file" ] || continue
  if [ "$(wc -c < "$file")" -gt 524288 ];then tail -c 262144 "$file" > "$file.previous";: > "$file";fi
 done
}
test -f "$M/usr/bin/env"
test ! -e /tmp/doveos-direct-display
test ! -e "$Q/retained"
test ! -e "$Q/playing"
test ! -e "$D/input.sock"
rm -f "$D/hevc-probe.request"
test -z "$(pidof vlc vlc-private mpv doveplayer-core doveplayer-broker doveplayer-audio || :)"
if [ -f "$D/receiver-probe.pid" ];then
 old=$(cat "$D/receiver-probe.pid");case "$old" in ''|*[!0-9]*)exit 2;;esac
 if kill -0 "$old" 2>/dev/null;then echo 'Stop the capture probe first.';exit 2;fi
fi
headroom=$(awk '/^MemFree:/{f=$2}/^Cached:/{c=$2}/^Shmem:/{s=$2}/^SReclaimable:/{r=$2}END{print f+c-s+r}' /proc/meminfo)
[ "$headroom" -ge 65536 ] || { echo 'Close other apps to free memory.';exit 2; }
sh "$B/setup.sh"
(cd "$B";sha256sum -c binaries.sha256) >/dev/null
mkdir "$Q/playing" || exit 2
owned=1
cp "$B/doveplayer-broker" "$B/doveplayer-audio" "$Q/"
chmod 755 "$Q/doveplayer-broker" "$Q/doveplayer-audio"
rm -f "$Q/video.sock" "$Q/audio.sock" "$Q/state" "$D/session.stop" "$D/session.error" "$D/video-edge.txt" "$D/video-edge.next" "$D/cursor.state" "$D/cursor.next"
for file in broker audio player transport input;do : > "$D/$file-live.log";done
"$M/lib/ld-linux-armhf.so.3" --library-path "$M/usr/lib/arm-linux-gnueabihf:$M/lib/arm-linux-gnueabihf:/usr/lib:/lib" "$Q/doveplayer-broker" >> "$D/broker-live.log" 2>&1 &
broker=$!
/bin/sh /media/usb0/DoveOS-v2/audio-route.sh host "$Q/doveplayer-audio" >> "$D/audio-live.log" 2>&1 &
audio=$!
for n in 1 2 3 4 5;do test -S "$Q/video.sock" && test -S "$Q/audio.sock" && break;sleep 1;done
test -S "$Q/video.sock";test -S "$Q/audio.sock"
player_libs="$R/lib:$M/usr/lib/arm-linux-gnueabihf:$M/lib/arm-linux-gnueabihf"
if [ "$demux" = pes ];then player_libs="$D:$player_libs";fi
"$M/lib/ld-linux-armhf.so.3" --library-path "$player_libs" "$D/player" "$seconds" >> "$D/player-live.log" 2>&1 &
app=$!
sleep 1
"$M/lib/ld-linux-armhf.so.3" --library-path "$D:$M/usr/lib/arm-linux-gnueabihf:$M/lib/arm-linux-gnueabihf:/usr/lib:/lib" "$D/transport" --stream --seconds "$seconds" >> "$D/transport-live.log" 2>&1 &
transport=$!
# Wait for the hardware broker to acquire the display. Phone consent can wait.
for n in $(seq 1 550);do
 if test -e /tmp/doveos-direct-display && grep -q '^Playing' "$Q/state" 2>/dev/null;then break;fi
 if ! kill -0 "$app" 2>/dev/null || ! kill -0 "$transport" 2>/dev/null;then
  if test -e "$D/session.stop" && test ! -e "$D/session.error";then echo 'DeX session ended on phone.';exit 0;fi
  echo 'Legacy startup failed; inspect logs.';exit 2
 fi
 [ $((n % 15)) -ne 0 ] || trim_logs
 sleep 1
done
test -e /tmp/doveos-direct-display
export HOME=/root DISPLAY=:7 GTK_PATH=/tmp/doveos-theme/gtk-modules GDK_PIXBUF_MODULE_FILE=/tmp/doveos-v2-pixbuf.cache
"$M/lib/ld-linux-armhf.so.3" --library-path "$M/usr/lib/arm-linux-gnueabihf:$M/lib/arm-linux-gnueabihf" "$D/input" >> "$D/input-live.log" 2>&1 &
input=$!
counter=0
while kill -0 "$app" 2>/dev/null;do counter=$((counter+1));[ $((counter % 15)) -ne 0 ] || trim_logs;sleep 1;done
result=0;wait "$app" || result=$?;app=
echo "DEX_LEGACY_PLAYER_EXIT=$result"
exit "$result"
