#!/bin/sh
# DoveDeX "Left USB-C mode" agent, 2026-11-08.
# Runs in the dock host namespace from RAM (/tmp/dove-left-mode), started by
# backend.sh left-mode. It never writes NAND, firmware, GPIO or USB routing.
#  1. stops DoveDeX and DeX Legacy UI (exact paths only),
#  2. pauses the RTL8153 network bridge (the adapter moves to the phone) while
#     keeping the existing keep-awake helper's idle-sleep lease,
#  3. releases the DoveOS USB stick with the 2026-10-21 release sequence,
#  4. waits for the phone to take the left USB-C hub (stick disappears),
#  5. waits until the stick is back with its identity and the hub is internal,
#  6. remounts the verified stick and restarts the desktop and services.
# If no phone takes the hub within the attach window, DoveOS returns.
set -u
PATH=/usr/bin:/bin:/usr/sbin:/sbin;export PATH
# The launcher's </dev/null was opened inside the desktop root; holding it
# kept /tmp/doveos-v2-root/dev busy (live trial 2). Re-open from the host
# root and drop any other inherited descriptors.
exec </dev/null 3>&- 4>&- 5>&- 6>&- 7>&- 8>&- 9>&-
D=/tmp/dove-left-mode
LOG=$D/agent.log
ATTACH_WAIT=${1:-300}
case "$ATTACH_WAIT" in ''|*[!0-9]*) exit 2;;esac
UUID=FC63-B7BC
MODEL=SanDisk3.2Gen1
ROOT=/media/usb0/DoveOS-v2
G=/usr/local/etc/drmosa-ethernet
umask 077
mkdir "$D/run.lock" 2>/dev/null || { echo LEFT_MODE_ALREADY_RUNNING;exit 3; }
echo $$ > "$D/run.lock/pid"
: > "$LOG"
log(){ echo "$(cut -d' ' -f1 /proc/uptime) $*" >> "$LOG"; }
state(){ printf '%s\n' "$1" > "$D/state.next";mv "$D/state.next" "$D/state";log "STATE $1"; }
usb_list(){ for d in /sys/bus/usb/devices/*;do test -r "$d/idVendor" && echo "${d##*/}=$(cat "$d/idVendor"):$(cat "$d/idProduct")";done | tr '\n' ' '; }
gpio_text(){ echo "g67=$(cat /sys/class/gpio/gpio67/value 2>/dev/null) g79=$(cat /sys/class/gpio/gpio79/value 2>/dev/null) g80=$(cat /sys/class/gpio/gpio80/value 2>/dev/null)"; }
# Exactly one SanDisk 3.2Gen1 partition with the DoveOS UUID.
find_stick(){
 found=
 for d in /sys/block/sd?;do
  test -r "$d/device/model" || continue
  test "$(tr -d ' ' < "$d/device/model")" = "$MODEL" || continue
  part=/dev/${d##*/}1
  if blkid "$part" 2>/dev/null | grep -q "UUID=\"$UUID\"";then
   test -z "$found" || { found=;return 1; }
   found=$part
  fi
 done
 test -n "$found"
}
hub_internal(){ test "$(cat /sys/class/gpio/gpio79/value 2>/dev/null)" = 1 && test "$(cat /sys/class/gpio/gpio80/value 2>/dev/null)" = 1; }

state preparing
log "BOOT $(cat /proc/sys/kernel/random/boot_id) ATTACH_WAIT=$ATTACH_WAIT"
log "USB $(usb_list)"
log "GPIO $(gpio_text)"
# Let the DoveDeX window show its message before it is closed.
sleep 3

# 1. DoveDeX and DeX Legacy UI, exact executable/argv[0] paths only.
is_ui(){
 exe=$(readlink "$1/exe" 2>/dev/null || :)
 first=$(tr '\000' '\n' < "$1/cmdline" 2>/dev/null | head -n 1)
 args=$(tr '\000' ' ' < "$1/cmdline" 2>/dev/null || :)
 for v in "$exe" "$first";do
  case "$v" in /tmp/dovedex-runtime-v1/dovedex-run|/tmp/dovedex-runtime-v1/adb-usb|/tmp/dovedex-runtime-v1/adb-wifi|/tmp/dovedex-runtime-v1/dovedex-viewer|/tmp/doveos-dovedex|/tmp/dex-legacy-ui/ui) return 0;;esac
 done
 case "$args" in '/bin/sh /media/usb0/DoveOS-v2/DeX-Legacy/launch.sh'*) return 0;;esac
 return 1
}
for round in 1 2;do
 for p in /proc/[0-9]*;do
  test "${p##*/}" != $$ || continue
  is_ui "$p" && { log "STOPPING_UI ${p##*/} $(tr '\000' ' ' < "$p/cmdline" 2>/dev/null | cut -c1-80)";kill -TERM "${p##*/}" 2>/dev/null || :; }
 done
 sleep 2
done

# 2. Network bridge pause, keep-awake lease kept by a session-owned helper.
net_paused=0;ka=
if test -r /tmp/doveos-rtl8153/service.pid;then
 sp=$(cat /tmp/doveos-rtl8153/service.pid)
 case "$sp" in ''|*[!0-9]*) sp=;;esac
 if test -n "$sp" && tr '\000' ' ' < "/proc/$sp/cmdline" 2>/dev/null | grep -qF '/tmp/doveos-rtl8153/service.sh';then
  touch /tmp/doveos-rtl8153/stop
  for n in $(seq 1 12);do kill -0 "$sp" 2>/dev/null || break;sleep 1;done
  # The service waits for its keep-awake child with TERM, which that child
  # has blocked (inherited signal mask, seen 2026-11-08). Only that exact
  # child is force-stopped; its GPIO67 lease simply stays held (dock awake).
  if kill -0 "$sp" 2>/dev/null;then
   for c in /proc/[0-9]*;do
    test "$(awk '{print $4}' "$c/stat" 2>/dev/null)" = "$sp" || continue
    test "$(readlink "$c/exe" 2>/dev/null)" = "$G/keepawake" || continue
    log "KEEPAWAKE_TERM_BLOCKED_FORCE_STOP ${c##*/} $(grep ShdPnd "$c/status" 2>/dev/null)"
    kill -KILL "${c##*/}" 2>/dev/null || :
   done
   for n in $(seq 1 10);do kill -0 "$sp" 2>/dev/null || break;sleep 1;done
  fi
  if kill -0 "$sp" 2>/dev/null;then log NETWORK_BRIDGE_STOP_TIMEOUT;else net_paused=1;log "NETWORK_BRIDGE_PAUSED $(gpio_text)";fi
 fi
fi
start_keepawake(){
 test "$(cat "$G/keepawake-enabled" 2>/dev/null)" = 1 || { log KEEPAWAKE_DISABLED_IN_SETTINGS;return 0; }
 test "$(cat /sys/class/gpio/gpio67/value 2>/dev/null)" = 0 || { log "KEEPAWAKE_NOT_NEEDED $(gpio_text)";return 0; }
 test "$(sha256sum /usr/local/bin/IMS_Modules/wfd_dfb | cut -d ' ' -f1)" = cb3b26154ce5f07113c614a2d7f03c59ac113333340f96966c31f9e7cdb295c2 || { log KEEPAWAKE_PROFILE_MISMATCH;return 0; }
 (cd "$G" && sha256sum -c SHA256SUMS >/dev/null 2>&1) || { log KEEPAWAKE_FILES_UNVERIFIED;return 0; }
 "$G/keepawake" "$D/keepawake.status" /tmp/drmosa-keepawake.lock > "$D/keepawake.log" 2>&1 &
 ka=$!
 log "KEEPAWAKE_STARTED $ka"
}
stop_keepawake(){
 test -n "$ka" || return 0
 if test "$(readlink "/proc/$ka/exe" 2>/dev/null)" = "$G/keepawake";then
  kill -TERM "$ka" 2>/dev/null || :
  for n in 1 2 3 4 5;do kill -0 "$ka" 2>/dev/null || break;sleep 1;done
 fi
 wait "$ka" 2>/dev/null || :
 log "KEEPAWAKE_STOPPED $(gpio_text)";ka=
}
test "$net_paused" = 0 || { sleep 1;start_keepawake; }

# 3. Storage release: the 2026-10-21 sequence, returning instead of exiting.
release_storage(){
 cd /tmp
 mountline=$(awk '$2=="/media/usb0" {print $1}' /proc/mounts)
 case "$mountline" in /dev/sd[a-z]1) ;; *) log WRONG_USB_MOUNT;return 20;;esac
 disk=${mountline%1};disk=${disk##*/}
 blkid "$mountline" | grep -q "UUID=\"$UUID\"" || { log WRONG_USB_UUID;return 21; }
 test "$(tr -d ' ' < /sys/block/$disk/device/model)" = "$MODEL" || { log WRONG_USB_MODEL;return 22; }
 test ! -d /tmp/doveplayer/playing || { log PLAYER_ACTIVE_NOT_SAFE;return 10; }
 test ! -e /tmp/doveos-direct-display || { log DISPLAY_LEASE_ACTIVE_NOT_SAFE;return 11; }
 for p in /proc/[0-9]*;do
  exe=$(readlink "$p/exe" 2>/dev/null || :)
  case "$exe" in /tmp/doveplayer/doveplayer-ui) kill -TERM "${p##*/}" 2>/dev/null || :;;esac
 done
 sleep 1
 touch /tmp/doveos-shutting-down
 if test -x /tmp/doveos-timekeeper;then /tmp/doveos-timekeeper --save || :;fi
 sh "$ROOT/start-desktop.sh" stop
 for n in $(seq 1 25);do test ! -f /tmp/doveos-v2.pid && break;sleep 1;done
 test ! -f /tmp/doveos-v2.pid || { log DESKTOP_BUSY_NOT_SAFE;return 2; }
 if pidof jwm Xvfb Xephyr-dove >/dev/null;then log DESKTOP_PROCESS_REMAINS_NOT_SAFE;return 3;fi
 sh "$ROOT/Memory/swap-runtime.sh" stop || :
 for p in /proc/[0-9]*;do
  root=$(readlink "$p/root" 2>/dev/null || :)
  cmd=$(tr '\000' ' ' < "$p/cmdline" 2>/dev/null || :)
  case "$root" in /tmp/doveos-optional-root|/tmp/doveos-light-root) kill -TERM "${p##*/}" 2>/dev/null || :;;esac
  case "$cmd" in
   '/tmp/doveos-timekeeper --daemon '*|'/bin/sh /tmp/drmosa-usb-menu-runtime/wifi.sh monitor '*)
    kill -TERM "${p##*/}" 2>/dev/null || :
    for child in /proc/[0-9]*;do
     if test "$(cat "$child/comm" 2>/dev/null)" = sleep && test "$(awk '{print $4}' "$child/stat" 2>/dev/null)" = "${p##*/}";then kill -TERM "${child##*/}" 2>/dev/null || :;fi
    done
    :;;
  esac
 done
 for p in /proc/[0-9]*;do
  exe=$(readlink "$p/exe" 2>/dev/null || :)
  cmd=$(tr '\000' ' ' < "$p/cmdline" 2>/dev/null || :)
  case "$exe" in /tmp/doveos-v2-root/lib/arm-linux-gnueabihf/ld-2.31.so)
   case "$cmd" in *' /tmp/doveos-power-manager '*) log "STOPPING_POWER_MANAGER ${p##*/}";kill -TERM "${p##*/}" 2>/dev/null || :;;esac;;
  esac
 done
 sleep 2
 # Desktop is stopped: anything still running inside its root is a leftover
 # app (first live trial was blocked by one). Ask each to stop and log it.
 chroot_procs(){ for p in /proc/[0-9]*;do r=$(readlink "$p/root" 2>/dev/null || :);case "$r" in /tmp/doveos-v2-root|/tmp/doveos-v2-root/*) echo "${p##*/}";;esac;done; }
 for p in $(chroot_procs);do log "LEFTOVER_DESKTOP_PROCESS $p $(tr '\000' ' ' < /proc/$p/cmdline 2>/dev/null | cut -c1-90)";kill -TERM "$p" 2>/dev/null || :;done
 for n in $(seq 1 8);do test -z "$(chroot_procs)" && break;sleep 1;done
 for path in $(awk '$2 ~ /^\/tmp\/doveos-(v2|optional|light)-root(\/|$)/ {p[++n]=$2} END {for(i=n;i>0;i--)print p[i]}' /proc/mounts);do
  umount "$path" || {
   log "BUSY_MOUNT=$path NOT_SAFE"
   for p in /proc/[0-9]*;do
    r=$(readlink "$p/root" 2>/dev/null || :);c=$(readlink "$p/cwd" 2>/dev/null || :)
    hit=$(ls -l "$p/fd" 2>/dev/null | grep -c -- "-> $path" || :)
    case "$r$c" in *"$path"*) hit=1;;esac
    test "${hit:-0}" = 0 || log "BUSY_HOLDER ${p##*/} root=$r cwd=$c $(tr '\000' ' ' < $p/cmdline 2>/dev/null | cut -c1-90)"
   done
   return 4
  }
 done
 for path in /tmp/doveos-static-runtime /tmp/doveos-gpu-assets /tmp/doveos-memory-assets /tmp/doveos-mpv-trial /tmp/doveplayer-runtime /tmp/doveos-mplayer-trial /tmp/doveos-youtube-probe /tmp/doveos-airplay-runtime;do
  if awk -v p="$path" '$2==p{found=1}END{exit !found}' /proc/mounts;then umount "$path" || { log "BUSY_MOUNT=$path NOT_SAFE";return 5; };fi
 done
 for loop in $(losetup -a | awk '/\/media\/usb0\/DoveOS-v2\// {sub(/:$/,"",$1);print $1}');do
  losetup -d "$loop" || { log "BUSY_LOOP=$loop NOT_SAFE";return 6; }
 done
 if grep -q '^/media/usb0/' /proc/swaps;then log SWAP_ACTIVE_NOT_SAFE;return 7;fi
 sync
 released=0
 for attempt in $(seq 1 35);do
  if umount /media/usb0;then released=1;break;fi
  sleep 1
 done
 test "$released" = 1 || { log USB_BUSY_NOT_SAFE;return 8; }
 if awk -v s="$mountline" '$1==s{found=1}END{exit !found}' /proc/mounts;then log USB_BIND_REMAINS_NOT_SAFE;return 9;fi
 sync
 log SANDISK_USB_UNMOUNTED_SAFE_TO_REMOVE
 return 0
}

# 6. Restore: verified identity only; same mount options as DoveOS boot.
restore_all(){
 state restoring
 stop_keepawake
 mounted=0
 for n in $(seq 1 30);do
  if awk '$2=="/media/usb0"{f=1}END{exit !f}' /proc/mounts;then
   cur=$(awk '$2=="/media/usb0"{print $1}' /proc/mounts)
   if find_stick && test "$cur" = "$found";then mounted=1;break;fi
   log "UNEXPECTED_MOUNT $cur";break
  fi
  if find_stick;then
   if mount -t vfat -o rw,dirsync,nodev,noexec,fmask=0022,dmask=0022 "$found" /media/usb0;then mounted=1;log "MOUNTED $found";break;fi
  fi
  sleep 1
 done
 if test "$mounted" != 1 || test ! -r "$ROOT/start-desktop.sh";then
  state restore-failed
  log "RESTORE_FAILED: DoveOS stick not mounted. Reconnect the stick or restart the dock."
  return 1
 fi
 rm -f /tmp/doveos-shutting-down
 sh "$ROOT/start-desktop.sh" start >> "$LOG" 2>&1 || log DESKTOP_START_RETURNED_ERROR
 monitor=$(cat /tmp/doveos-wifi/monitor.pid 2>/dev/null || :)
 alive=0
 case "$monitor" in ''|*[!0-9]*) :;; *)
  if test -r "/proc/$monitor/cmdline" && tr '\000' ' ' < "/proc/$monitor/cmdline" | grep -qF '/tmp/drmosa-usb-menu-runtime/wifi.sh monitor';then alive=1;fi;;
 esac
 if test "$alive" = 0 && test -r /tmp/drmosa-usb-menu-runtime/wifi.sh;then
  nohup /bin/sh /tmp/drmosa-usb-menu-runtime/wifi.sh monitor </dev/null >"$D/wifi-monitor.log" 2>&1 &
  log WIFI_MONITOR_RESTARTED
 fi
 if test "$net_paused" = 1;then
  sh "$ROOT/EthernetRTL8153/start.sh" start >> "$LOG" 2>&1 || log NETWORK_BRIDGE_START_ERROR
 fi
 state done
 out="$ROOT/dovedex/diagnostics"
 mkdir -p "$out" 2>/dev/null && cp "$LOG" "$out/left-mode-last.log" 2>/dev/null || :
 return 0
}

state releasing
if ! release_storage;then
 log RELEASE_FAILED_RETURNING_TO_DOVEOS
 restore_all;rm -rf "$D/run.lock";exit 4
fi
log "USB $(usb_list)"

# 4. Wait for the phone to take the hub (DoveOS stick disappears).
state ready-connect-phone
attached=0;prev_usb=;prev_gpio=
start=$(cut -d. -f1 /proc/uptime)
while test $(( $(cut -d. -f1 /proc/uptime) - start )) -lt "$ATTACH_WAIT";do
 u=$(usb_list);g=$(gpio_text)
 test "$u" = "$prev_usb" || { log "USB $u";prev_usb=$u; }
 test "$g" = "$prev_gpio" || { log "GPIO $g";prev_gpio=$g; }
 test ! -e "$D/cancel" || { log CANCELLED;break; }
 if ! find_stick;then attached=1;break;fi
 sleep 1
done

if test "$attached" = 1;then
 # 5. Phone session: wait until the stick and the internal hub are back.
 state phone-connected
 stable=0
 while :;do
  u=$(usb_list);g=$(gpio_text)
  test "$u" = "$prev_usb" || { log "USB $u";prev_usb=$u; }
  test "$g" = "$prev_gpio" || { log "GPIO $g";prev_gpio=$g; }
  if find_stick && hub_internal;then stable=$((stable+1));else stable=0;fi
  test "$stable" -lt 5 || break
  sleep 1
 done
 log PHONE_DISCONNECTED_STICK_BACK
else
 log NO_PHONE_ATTACHED_RETURNING
fi
restore_all
rm -rf "$D/run.lock"
exit 0
