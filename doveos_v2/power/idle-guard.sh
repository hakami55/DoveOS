#!/bin/sh
# Keep the existing native-idle preference effective without an Ethernet adapter.
# Uses the installed, audited GPIO67 lease helper; no flash or reset commands.
set -u
PATH=/usr/bin:/bin:/usr/sbin:/sbin;export PATH
cd /tmp || exit 2
P=/media/usb0/DoveOS-v2/IdleGuard
R=/tmp/doveos-native-idle
G=/usr/local/etc/drmosa-ethernet
owned(){
 pid=$(cat "$R/service.pid" 2>/dev/null || :)
 case "$pid" in ''|*[!0-9]*)return 1;;esac
 kill -0 "$pid" 2>/dev/null || return 1
 tr '\000' ' ' < "/proc/$pid/cmdline" 2>/dev/null | grep -qF "$R/service.sh run"
}
case ${1:-start} in
 stop)
  if owned;then
   touch "$R/stop"
   for n in 1 2 3 4 5;do kill -0 "$pid" 2>/dev/null || break;sleep 1;done
  fi
  exit 0;;
 start)
  owned && exit 0
  test "$(sha256sum /usr/local/bin/IMS_Modules/wfd_dfb | cut -d ' ' -f1)" = cb3b26154ce5f07113c614a2d7f03c59ac113333340f96966c31f9e7cdb295c2 || exit 3
  test "$(sha256sum "$G/keepawake" | cut -d ' ' -f1)" = c180915d6f34390ea1a359c63f3324023b7c1e72a38d29965541120a8f65c6a3 || exit 3
  (cd "$P" && sha256sum -c SHA256SUMS >/dev/null) || exit 3
  mkdir -p "$R"
  mkdir "$R/launch.lock" 2>/dev/null || exit 0
  trap 'rmdir "$R/launch.lock" 2>/dev/null || :' EXIT
  cp "$P/idle-guard.sh" "$R/service.sh.next" || exit 3
  cp "$G/keepawake" "$R/keepawake.next" || exit 3
  chmod 700 "$R/keepawake.next"
  mv "$R/service.sh.next" "$R/service.sh"
  mv "$R/keepawake.next" "$R/keepawake"
  rm -f "$R/stop"
  nohup /bin/sh "$R/service.sh" run > "$R/service.log" 2>&1 </dev/null &
  echo NATIVE_IDLE_GUARD_STARTED
  exit 0;;
 run) ;;
 *)exit 2;;
esac
desktop=$(cat /tmp/doveos-v2.pid 2>/dev/null || :)
case "$desktop" in ''|*[!0-9]*)exit 3;;esac
tr '\000' ' ' < "/proc/$desktop/cmdline" 2>/dev/null | grep -qF '/tmp/doveos-v2-start.sh supervise' || exit 3
echo $$ > "$R/service.pid"
child=;yielded=0;previous=
publish(){
 test "$previous" != "$1" || return 0
 printf '%s\n' "$1" > "$R/status.next";mv "$R/status.next" "$R/status"
 echo "$1";previous=$1
}
stop_child(){
 test -n "$child" || return 0
 if test "$(readlink /proc/$child/exe 2>/dev/null || :)" = "$R/keepawake";then kill -TERM "$child" 2>/dev/null || :;fi
 wait "$child" 2>/dev/null || :;child=
}
finish(){
 trap - EXIT INT TERM HUP
 stop_child
 publish 'Native idle protection stopped; owned lease restored.'
 rm -f "$R/service.pid"
}
trap finish EXIT
trap 'exit 0' INT TERM HUP
while test ! -e "$R/stop" && kill -0 "$desktop" 2>/dev/null;do
 test "$(awk '{print $3}' /proc/$desktop/stat 2>/dev/null)" != Z || break
 if test "$(cat "$G/keepawake-enabled" 2>/dev/null)" != 1;then
  stop_child;yielded=0;publish 'Native idle protection disabled in Settings.'
 else
  if test -n "$child";then
   state=$(awk '{print $3}' /proc/$child/stat 2>/dev/null || :)
   if ! kill -0 "$child" 2>/dev/null || test "$state" = Z;then
    wait "$child";result=$?;child=
    case "$result" in 4|6) :;;*)yielded=1;;esac
   fi
  fi
  if test "$yielded" = 1;then
   publish 'Native idle protection yielded to a stock controller transition.'
  elif test -n "$child";then
   publish 'Native idle protection active for DoveOS, including Wi-Fi.'
  elif test "$(cat /sys/class/gpio/gpio67/value 2>/dev/null)" = 0;then
   "$R/keepawake" "$R/lease.status" /tmp/drmosa-keepawake.lock > "$R/lease.log" 2>&1 & child=$!
   echo "$child" > "$R/lease.pid"
  else
   publish 'Native connection already active; no extra lease acquired.'
  fi
 fi
 sleep 1
done
