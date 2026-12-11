#!/bin/sh
set -u
. "$(dirname -- "$0")/common.sh"
Q=/tmp/doveplayer
M=/tmp/doveos-v2-root
R=/tmp/doveplayer-runtime
B=/media/usb0/DoveOS-v2/DovePlayer
case "${1:-}" in
 prepare)
  test ! -e /tmp/doveos-direct-display && test ! -e "$Q/retained" || exit 2
  test ! -e "$Q/playing" && test ! -e "$Q/broker-child.pid" || exit 2
  test ! -e /tmp/dex-legacy-native/live-running || exit 2
  test -z "$(pidof doveplayer-broker doveplayer-core doveplayer-audio broker-direct playback vlc mpv 2>/dev/null)" || exit 2
  test ! -e "$Q/audio.sock" || exit 2
  headroom=$(awk '/^MemFree:/{f=$2}/^Cached:/{c=$2}/^Shmem:/{s=$2}/^SReclaimable:/{r=$2}END{print f+c-s+r}' /proc/meminfo)
  test "$headroom" -ge 65536 || exit 2
  test -f "$M/usr/bin/env" || exit 2
  (cd "$STAGE" && sha256sum -c playback.sha256) || exit 2
  sh "$B/setup.sh" || exit 2
  mkdir -p "$Q" /tmp/dovedex-direct-playback
  mkdir "$Q/playing" || exit 2
  : > "$STAGE/playback-owned"
  # This path is private to this prototype; no legacy session is running.
  rm -f /tmp/dovedex-direct-playback/session.stop
  echo PLAYBACK_PREPARED >> "$STAGE/events.log"
  ;;
 start)
  test -f "$STAGE/playback-owned" || exit 2
  "$M/lib/ld-linux-armhf.so.3" --library-path "$M/usr/lib/arm-linux-gnueabihf:$M/lib/arm-linux-gnueabihf:/usr/lib:/lib" "$STAGE/broker-direct" > "$STAGE/broker.log" 2>&1 &
  save_pid "$!" broker || exit 2
  n=0;while [ ! -S "$Q/video.sock" ] && [ "$n" -lt 5 ];do n=$((n+1));sleep 1;done
  test -S "$Q/video.sock" || exit 2
  seconds=60;audio=
  if [ "${DOVEDEX_SESSION:-0}" = 1 ];then
   # Same verified DovePlayer audio service and output routing as DeX (legacy).
   (cd "$B" && sha256sum -c binaries.sha256) > /dev/null || exit 2
   cp "$B/doveplayer-audio" "$Q/doveplayer-audio" && chmod 755 "$Q/doveplayer-audio" || exit 2
   /bin/sh /media/usb0/DoveOS-v2/audio-route.sh host "$Q/doveplayer-audio" > "$STAGE/audio.log" 2>&1 &
   save_pid "$!" audio || exit 2
   n=0;while [ ! -S "$Q/audio.sock" ] && [ "$n" -lt 5 ];do n=$((n+1));sleep 1;done
   test -S "$Q/audio.sock" || exit 2
   echo AUDIO_SERVICE_READY >> "$STAGE/events.log"
   seconds=0;audio=audio
  fi
  "$M/lib/ld-linux-armhf.so.3" --library-path "$R/lib:$M/usr/lib/arm-linux-gnueabihf:$M/lib/arm-linux-gnueabihf" "$STAGE/playback" "$seconds" "$STAGE" $audio > "$STAGE/player.log" 2>&1 &
  save_pid "$!" player || exit 2
  n=0;while ! netstat -uln | grep -q '127.0.0.1:18410 ' && [ "$n" -lt 5 ];do n=$((n+1));sleep 1;done
  netstat -uln | grep -q '127.0.0.1:18410 ' || exit 2
  echo PLAYBACK_LISTENING >> "$STAGE/events.log"
  ;;
 stop)
  test -f "$STAGE/playback-owned" || exit 0
  signal_saved player TERM
  n=0
  while [ -r "$STAGE/player.identity" ] && [ "$n" -lt 5 ];do
   read p tick < "$STAGE/player.identity"
   [ "$(awk '{print $22}' /proc/"$p"/stat 2>/dev/null)" = "$tick" ] || break
   n=$((n+1));sleep 1
  done
  # The demux client owns no VOUT buffers. The broker and its child must NEVER
  # be killed to force hardware retirement; leave ownership intact on failure.
  signal_saved player KILL
  n=0;while [ -e "$Q/broker-child.pid" ] && [ "$n" -lt 15 ];do n=$((n+1));sleep 1;done
  if [ -e "$Q/broker-child.pid" ] || [ -e /tmp/doveos-direct-display ] ||
     grep -q 'TEARDOWN_RETAINED\|RETAINED_UNRETIRED' "$STAGE/broker.log" 2>/dev/null;then
   echo PLAYBACK_HARDWARE_RETAINED >> "$STAGE/events.log";exit 1
  fi
  # Vendor OMX logs may end with an ANSI reset without a newline, directly
  # before our completion token. Require its exact ending and clean child exit,
  # in addition to the absent hardware ownership markers checked above.
  if grep -q 'SHARED_SESSION_REAPED' "$STAGE/broker.log" 2>/dev/null;then
   grep -q 'DOVEPLAYER_TEARDOWN_COMPLETE$' "$STAGE/broker.log" &&
   grep -q '^SHARED_SESSION_REAPED status=0$' "$STAGE/broker.log" || {
    echo PLAYBACK_TEARDOWN_UNVERIFIED >> "$STAGE/events.log";exit 1;
   }
  fi
  signal_saved broker TERM
  rm -f "$Q/video.sock"
  if [ -r "$STAGE/audio.identity" ];then
   signal_saved audio TERM
   n=0
   while [ "$n" -lt 5 ];do
    read p tick < "$STAGE/audio.identity"
    [ "$(awk '{print $22}' /proc/"$p"/stat 2>/dev/null)" = "$tick" ] || break
    n=$((n+1));sleep 1
   done
   signal_saved audio KILL
   rm -f "$Q/audio.sock" "$Q/doveplayer-audio"
  fi
  rmdir "$Q/playing" || exit 1
  echo PLAYBACK_STOPPED >> "$STAGE/events.log"
  ;;
 *)exit 2;;
esac
