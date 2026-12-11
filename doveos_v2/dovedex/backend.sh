#!/bin/sh
# Runs inside the current desktop chroot. All executable files live in RAM.
set -eu
B=${DOVEDEX_BASE:-/media/usb0/DoveOS-v2/dovedex}
R=/tmp/dovedex-runtime-v1
action=${1:-check};mode=${2:-usb};address=${3:-}
case "$mode" in usb) adbname=adb-usb;port=5040;; wifi) adbname=adb-wifi;port=5039;; *) exit 2;;esac
if [ "$action" = find-hotspot ];then
 # Dock joined the phone's hotspot: the phone is this dock's Wi-Fi gateway.
 # Read it from the kernel route table, then run the normal Wi-Fi check on
 # gateway:5555 (proves it is the authorized phone, not a home router).
 [ "$mode" = wifi ] || exit 2
 gw=$(awk '$1=="wlan0" && $2=="00000000" && $8=="00000000" {print $3; exit}' /proc/net/route 2>/dev/null || :)
 case "$gw" in [0-9A-F][0-9A-F][0-9A-F][0-9A-F][0-9A-F][0-9A-F][0-9A-F][0-9A-F]) ;; *) echo 'HOTSPOT_NO_GATEWAY';exit 3;;esac
 gw=$(printf '%d.%d.%d.%d' "0x$(printf %s "$gw" | cut -c7-8)" "0x$(printf %s "$gw" | cut -c5-6)" "0x$(printf %s "$gw" | cut -c3-4)" "0x$(printf %s "$gw" | cut -c1-2)")
 echo "DOVEDEX_HOTSPOT_ENDPOINT=$gw:5555"
 address=$gw:5555;action=check
fi
if [ "$action" = left-mode ];then
 # Left USB-C mode (2026-11-08): a verified host-side RAM agent stops DoveDeX
 # and the desktop, releases the DoveOS stick for a phone on the left USB-C,
 # and restores DoveOS when the phone is unplugged (or after 5 minutes
 # without a phone). No phone, NAND, firmware or routing change.
 agent_hash=4020e7638ba6e1481e5d0abf31fce672f7eec56438ea2f5541e40505d31e9fe8
 H=/proc/1/root;A=$H/tmp/dove-left-mode
 actual=$(sha256sum "$B/left-mode-agent.sh");[ "${actual%% *}" = "$agent_hash" ] || { echo 'Left USB-C helper verification failed.';exit 2; }
 [ -d "$H/tmp" ] && [ -x "$H/usr/bin/setsid" ] || { echo 'Dock host access is unavailable.';exit 4; }
 [ ! -e "$R/session-lock" ] || { echo 'Close the active DeX stream first (Ctrl+Alt+Shift+Q).';exit 4; }
 [ ! -e "$H/tmp/dex-legacy-native/live-running" ] && [ ! -e "$H/tmp/doveos-direct-display" ] || { echo 'Close DeX Legacy or the direct display first.';exit 4; }
 [ ! -d "$H/tmp/doveplayer/playing" ] || { echo 'Stop video playback first.';exit 4; }
 [ ! -d "$A/run.lock" ] || { echo 'Left USB-C mode is already running.';exit 4; }
 mkdir -p "$A";chmod 700 "$A"
 cp "$B/left-mode-agent.sh" "$A/agent.sh.next"
 actual=$(sha256sum "$A/agent.sh.next");[ "${actual%% *}" = "$agent_hash" ] || { rm -f "$A/agent.sh.next";echo 'Left USB-C helper copy failed.';exit 2; }
 mv "$A/agent.sh.next" "$A/agent.sh"
 rm -f "$A/cancel" "$A/state"
 chroot "$H" /usr/bin/setsid /bin/sh /tmp/dove-left-mode/agent.sh 300 </dev/null >"$A/agent.out" 2>&1 &
 for n in 1 2 3 4 5;do [ ! -s "$A/state" ] || break;sleep 1;done
 [ "$(cat "$A/state" 2>/dev/null || :)" = preparing ] || { echo 'Left USB-C helper did not start; DoveOS is unchanged.';cat "$A/agent.out" 2>/dev/null || :;exit 5; }
 echo 'LEFT_MODE_STARTED'
 echo 'DoveOS will close and release its USB stick in about 30 seconds. When the screen changes, connect the phone to the LEFT USB-C. Unplug the phone to return: DoveOS starts again by itself. If no phone is connected within 5 minutes, DoveOS returns.'
 exit 0
fi
mkdir -p "$R" "$B/diagnostics"
expected=17e1fa1f231de7cbdcf3bc3acd83b75a36b2e40d52340d6805296e61a2207a41
actual=$(sha256sum "$B/runtime.tar.gz");test "${actual%% *}" = "$expected" || { echo 'Runtime verification failed.';exit 2; }
if [ "$(cat "$R/.verified" 2>/dev/null || :)" != "$expected" ];then
 gunzip -c "$B/runtime.tar.gz" | tar -xf - -C "$R"
 (cd "$R";sha256sum -c contents.sha256 >/dev/null)
 chmod 700 "$R/adb-usb" "$R/adb-wifi" "$R/dovedex-run" "$R/dovedex-viewer" "$R/dovedex-rtk-host"
 printf '%s\n' "$expected" > "$R/.verified"
fi
# Separately verified viewer overlay. Atomic replacement keeps a running
# guarded ADB server intact; no runtime-wide extraction over live executables.
viewer_hash=80dc8b22f2e27ba94fc25e0e9dd9c905d66ff2c527f3ec7d91c13241b245e5ee
viewer_actual=$(sha256sum "$B/dovedex-viewer")
[ "${viewer_actual%% *}" = "$viewer_hash" ] || { echo 'Viewer verification failed.';exit 2; }
viewer_actual=$(sha256sum "$R/dovedex-viewer" 2>/dev/null || :)
if [ "${viewer_actual%% *}" != "$viewer_hash" ];then
 cp "$B/dovedex-viewer" "$R/dovedex-viewer.next-$$"
 viewer_actual=$(sha256sum "$R/dovedex-viewer.next-$$")
 [ "${viewer_actual%% *}" = "$viewer_hash" ] || exit 2
 chmod 700 "$R/dovedex-viewer.next-$$"
 mv "$R/dovedex-viewer.next-$$" "$R/dovedex-viewer"
fi
desktop_home=${HOME:-/root}
adb_home="$desktop_home/.config/dovedex/adb-home"
mkdir -p "$adb_home";chmod 700 "$adb_home"
adb_lib="$R/lib/android:$R/lib:/usr/lib/arm-linux-gnueabihf:/lib/arm-linux-gnueabihf"
adb(){
 adb_seconds=8
 if [ "${adb_deadline:-0}" != 0 ];then
  adb_left=$((adb_deadline-$(date +%s)))
  [ "$adb_left" -gt 0 ] || return 124
  [ "$adb_left" -ge 8 ] || adb_seconds=$adb_left
 fi
 HOME="$adb_home" LD_LIBRARY_PATH="$adb_lib" ADB_LIBUSB=1 "$R/dovedex-run" "$adb_seconds" "$R/$adbname" -P "$port" "$@"
}
# Owned ADB servers stop at their guard. A stream needs a server that outlives
# its own 1800-second guard, so an older server is renewed before streaming.
server_life=3600
ensure_server(){
server_mode=$1;server_name=$2;server_port=$3;server_need=${4:-60}
pidfile="$R/server-$server_mode.pid"
owned=0
if [ -r "$pidfile" ];then
 pid=$(cat "$pidfile")
 case "$pid" in ''|*[!0-9]*) exit 2;;esac
 if [ -r "/proc/$pid/cmdline" ];then
  cmd=$(tr '\000' ' ' < "/proc/$pid/cmdline")
  case "$cmd" in
   *"$R/dovedex-run $server_life $R/$server_name -P $server_port nodaemon server"*) owned=1;;
   *"$R/dovedex-run 1800 $R/$server_name -P $server_port nodaemon server"*) owned=2;;
   # The recorded server ended and its PID was reused. Never signal that process.
   *) echo 'Previous ADB server has ended; starting a new one.';;
  esac
 fi
fi
if [ "$owned" != 0 ];then
 started=$(cat "$R/server-$server_mode.started" 2>/dev/null || :)
 case "$started" in ''|*[!0-9]*) started=0;;esac
 if [ "$owned" = 1 ];then life=$server_life;else life=1800;fi
 if [ $(($(date +%s)-started+server_need)) -gt "$life" ];then
  echo 'Renewing the ADB server so it outlasts this session.'
  kill "$pid" 2>/dev/null || :
  n=0;while kill -0 "$pid" 2>/dev/null && [ "$n" -lt 30 ];do sleep 0.1;n=$((n+1));done
  ! kill -0 "$pid" 2>/dev/null || { echo 'The previous ADB server did not stop. See diagnostics.';exit 2; }
  owned=0
 fi
fi
if [ "$owned" = 0 ];then
 HOME="$adb_home" LD_LIBRARY_PATH="$adb_lib" ADB_LIBUSB=1 "$R/dovedex-run" "$server_life" "$R/$server_name" -P "$server_port" nodaemon server >"$B/diagnostics/adb-$server_mode.log" 2>&1 </dev/null &
 pid=$!;echo "$pid" > "$pidfile";date +%s > "$R/server-$server_mode.started";sleep 2
 kill -0 "$pid" || { echo 'ADB server startup failed. See diagnostics.';exit 2; }
fi
}
if [ "$action" = stream ];then ensure_server "$mode" "$adbname" "$port" 1860;else ensure_server "$mode" "$adbname" "$port";fi
# The USB server's claim-only backend can lose a phone that re-enumerates
# (phone restart or replug). Restart only our own recorded USB server.
restart_usb_server(){
 rpid=$(cat "$R/server-usb.pid" 2>/dev/null || :)
 case "$rpid" in ''|*[!0-9]*) ;; *)
  rcmd=$(tr '\000' ' ' < "/proc/$rpid/cmdline" 2>/dev/null || :)
  case "$rcmd" in *"$R/dovedex-run "*" $R/adb-usb -P 5040 nodaemon server"*)
   kill "$rpid" 2>/dev/null || :
   rn=0;while kill -0 "$rpid" 2>/dev/null && [ "$rn" -lt 30 ];do sleep 0.1;rn=$((rn+1));done;;
  esac;;
 esac
 rm -f "$R/server-usb.pid" "$R/server-usb.started"
 ensure_server usb adb-usb 5040
}
wifi_adb(){ HOME="$adb_home" LD_LIBRARY_PATH="$adb_lib" "$R/dovedex-run" 8 "$R/adb-wifi" -P 5039 "$@"; }
if [ "$mode" = wifi ];then
 # Keep shell arguments structured; accept an IPv4 address and numeric port only.
 case "$address" in ''|*[!0-9.:]*) echo 'Enter an IPv4 address and connection port, for example 192.0.2.10:5555.';exit 2;;esac
 case "$address" in *:*) ;;*) echo 'Add the port after the address, for example 192.0.2.10:5555.';exit 2;;esac
 host=${address%:*};number=${address##*:}
 printf '%s\n' "$host" | awk -F. 'NF != 4 {exit 1} {for(i=1;i<=4;i++) if($i !~ /^[0-9]+$/ || length($i)>3 || $i+0>255) exit 1}' || { echo 'A valid IPv4 address is required.';exit 2; }
 case "$number" in ''|*[!0-9]*) echo 'The port must be a number from 1 to 65535, for example 5555.';exit 2;;esac
 [ "$number" -gt 0 ] && [ "$number" -lt 65536 ] || { echo 'The port must be a number from 1 to 65535, for example 5555.';exit 2; }
 adb connect "$address"
 serial=$address
else
 devices=$(adb devices -l)
 serial=$(printf '%s\n' "$devices" | awk '$2 == "device" || $2 == "unauthorized" || $2 == "offline" {print $1}')
 count=$(printf '%s\n' "$serial" | awk 'NF {n++} END {print n+0}')
 usb_state=
 if [ "$count" = 1 ];then usb_state=$(adb -s "$serial" get-state 2>/dev/null || :);fi
 if [ "$count" = 0 ] || [ "$usb_state" = offline ];then
  echo 'The USB debugging connection is missing or offline; restarting its service once.'
  restart_usb_server;sleep 2
  devices=$(adb devices -l)
  serial=$(printf '%s\n' "$devices" | awk '$2 == "device" || $2 == "unauthorized" || $2 == "offline" {print $1}')
  count=$(printf '%s\n' "$serial" | awk 'NF {n++} END {print n+0}')
 fi
 printf '%s\n' "$devices"
 [ "$count" = 1 ] || { echo 'Connect one USB debugging device. Multiple-device selection is not implemented yet.';exit 2; }
fi
state=$(adb -s "$serial" get-state 2>/dev/null || :)
if [ "$state" != device ] && [ "$mode" = wifi ];then
 # TCP connect may finish before the authenticated transport goes online.
 # The owned runner bounds this wait to eight seconds.
 adb -s "$serial" wait-for-device >/dev/null 2>&1 || :
 state=$(adb -s "$serial" get-state 2>/dev/null || :)
fi
if [ "$state" != device ];then
 if [ "$mode" = wifi ];then
  echo "No authorized device at $address. Keep both devices on the same network and the phone unlocked. After a phone restart or address change, repeat Set up Wi-Fi from USB."
 else
  echo 'Not authorized yet. Unlock the phone and accept Allow USB debugging, then click Check again.'
 fi
 exit 3
fi
model=$(adb -s "$serial" shell getprop ro.product.model | tr -d '\r')
sdk=$(adb -s "$serial" shell getprop ro.build.version.sdk | tr -d '\r')
case "$sdk" in ''|*[!0-9]*) echo 'Could not read the Android version. Unlock the phone and retry.';exit 4;;esac
[ "${#sdk}" -le 3 ] || { echo 'Unexpected Android version.';exit 4; }
echo "Connected and authorized: $model (Android API $sdk)."
setup_hash=d1aa80af4517880f6a746b438a52bd8e2c2bb59cf6b4824752e2994daa4fba5f
actual=$(sha256sum "$B/desktop-setup.sh")
[ "${actual%% *}" = "$setup_hash" ] || { echo 'Android desktop setup verification failed.';exit 2; }
. "$B/desktop-setup.sh"
case "$action" in prepare-desktop|prepare-note9|restore-desktop)
 setup_lock="$R/desktop-setup.lock"
 if ! mkdir "$setup_lock" 2>/dev/null;then
  setup_pid=$(cat "$setup_lock/pid" 2>/dev/null || :)
  case "$setup_pid" in ''|*[!0-9]*) echo 'Another desktop setup is starting or has an incomplete lock. Wait for it to finish before retrying.';exit 2;;esac
  if kill -0 "$setup_pid" 2>/dev/null;then echo 'Another desktop setup is running. Wait for it to finish.';exit 2;fi
  rm -f "$setup_lock/pid"
  rmdir "$setup_lock" && mkdir "$setup_lock" || { echo 'Could not acquire the desktop setup lock.';exit 2; }
 fi
 echo $$ > "$setup_lock/pid"
 trap 'rm -f "$setup_lock/pid";rmdir "$setup_lock" 2>/dev/null || :' EXIT
 trap 'exit 130' INT TERM HUP
 ;;
esac
if [ "$action" = prepare-desktop ];then
 [ "$mode" = usb ] || { echo 'Connect an authorized USB data cable for Android desktop preparation.';exit 2; }
 if [ "$model:$sdk" = SM-N960F:29 ];then
  # Keep the existing exact-firmware check and recovery inside this branch.
  action=prepare-note9
 elif [ "$sdk" -ge 33 ];then
  echo 'Android 13 or newer uses the normal separate-display route. No special preparation is needed; click Open USB / Wi-Fi.'
  echo DOVEDEX_SETUP_READY=virtual;exit 0
 elif [ "$sdk" -lt 29 ];then
  echo 'This desktop-only route needs Android 10 or newer. No compatible desktop preparation is implemented for this older version.';exit 4
 elif desktop_existing_samsung;then
  echo 'Samsung DeX is already active. Click Open USB / Wi-Fi to use its separate desktop.'
  echo DOVEDEX_SETUP_READY=samsung;exit 0
 else
  desktop_prepare_generic;exit $?
 fi
fi
if [ "$action" = restore-desktop ];then
 [ "$mode" = usb ] || { echo 'Connect an authorized USB data cable to restore Android desktop setup.';exit 2; }
 if [ -r "$B/note9-preparation.state" ];then
  fp=$(adb -s "$serial" shell getprop ro.build.fingerprint | tr -d '\r')
  saved_serial=$(sed -n 's/^serial=//p' "$B/note9-preparation.state")
  [ "$model:$sdk:$fp" = 'SM-N960F:29:samsung/crownltexx/crownlte:10/QP1A.190711.020/N960FXXU9FVG2:user/release-keys' ] &&
   { [ -z "$saved_serial" ] || [ "$saved_serial" = "$serial" ]; } || {
   echo 'Pending Samsung preparation belongs to another phone or firmware. Its original setting is retained.';exit 4;
  }
  original=$(sed -n 's/^original=//p' "$B/note9-preparation.state")
  case "$original" in *[!A-Za-z0-9._-]*) echo 'Saved original setting is invalid; review the preparation record.';exit 5;;esac
  adb -s "$serial" shell "setprop persist.log.tag.DMS '$original'" &&
   current=$(adb -s "$serial" shell getprop persist.log.tag.DMS) &&
   [ "$(printf '%s' "$current" | tr -d '\r')" = "$original" ] || {
   echo 'Could not verify restoration. The original setting is retained.';exit 5;
  }
  rm -f "$B/note9-preparation.state";sync
  echo 'Original Samsung diagnostic setting restored. Restart the phone to clear its cached desktop commands.';exit 0
 fi
 desktop_restore_generic;exit $?
fi
note9_apply_hdmi(){
 # Owner-authorized preference: request Samsung DeX directly, without a
 # preliminary settings read. Do not mistake exit0 + an error for success:
 # unprepared Samsung firmware prints No shell command implementation.
 note9_hdmi_ok=0
 if note9_hdmi_output=$(adb -s "$serial" shell timeout 5 cmd desktopmode settings put hdmi_mode 0 2>&1);then
  note9_hdmi_text=$(printf '%s' "$note9_hdmi_output" | tr -d '\r\n[:space:]')
  [ -n "$note9_hdmi_text" ] || note9_hdmi_ok=1
 fi
 printf '%s\n' "$note9_hdmi_output" > "$B/diagnostics/note9-hdmi.log"
 if [ "$note9_hdmi_ok" = 1 ];then
  echo 'Samsung DeX HDMI mode requested.'
  return 0
 fi
 echo 'The phone blocked the automatic HDMI change. Select Samsung DeX in Settings > Connections > More connection settings > HDMI mode, then open again. See diagnostics/note9-hdmi.log.'
 return 4
}
if [ "$action" = prepare-note9 ];then
 # Owner-requested Android device preparation (verified firmware only). Samsung exposes
 # "cmd desktopmode" only after a restart with its DMS debug log tag enabled,
 # and keeps it until the next phone restart. The original tag value is saved
 # on the USB first and restored after the restart; nothing else is changed.
 [ "$mode" = usb ] || { echo 'Connect the Android device with a USB data cable to prepare it.';exit 2; }
 note9_fp='samsung/crownltexx/crownlte:10/QP1A.190711.020/N960FXXU9FVG2:user/release-keys'
 fp=$(adb -s "$serial" shell getprop ro.build.fingerprint | tr -d '\r')
 [ "$model:$sdk" = SM-N960F:29 ] && [ "$fp" = "$note9_fp" ] || {
  echo 'This Samsung preparation is only verified for the Android device SM-N960F with firmware N960FXXU9FVG2. Nothing was changed.';exit 4;
 }
 saved="$B/note9-preparation.state"
 adb_deadline=$(($(date +%s)+240))
 dms_ready(){ adb -s "$serial" shell timeout 5 cmd desktopmode help 2>&1 | tr -d '\r' | grep '^DesktopModeService commands:' >/dev/null; }
 phone_boot(){ adb -s "$serial" shell cat /proc/sys/kernel/random/boot_id 2>/dev/null | tr -d '\r'; }
 safe_value(){ case "$1" in *[!A-Za-z0-9._-]*) return 1;; esac; }
 note9_hdmi_ready(){ note9_apply_hdmi; }
 restore_value(){
  original=$(sed -n 's/^original=//p' "$saved")
  safe_value "$original" || { echo 'Saved original value is not valid; restore stopped. See note9-preparation.state.';exit 5; }
  if ! adb -s "$serial" shell "setprop persist.log.tag.DMS '$original'";then
   echo 'Could not restore the phone setting. The saved original is retained; click Prepare Android desktop again after reconnecting.';exit 5
  fi
  now_raw=$(adb -s "$serial" shell getprop persist.log.tag.DMS) || {
   echo 'Could not verify the restored setting. The saved original is retained; click Prepare Android desktop again after reconnecting.';exit 5;
  }
  now=$(printf '%s' "$now_raw" | tr -d '\r')
  [ "$now" = "$original" ] || { echo 'Could not restore the original phone setting. Click Prepare Android desktop again.';exit 5; }
  echo "Original phone setting restored (persist.log.tag.DMS='${original}')."
  rm -f "$saved";sync
 }
 restore_original(){
  restore_value
  if dms_ready;then note9_hdmi_ready || exit $?;echo 'Samsung desktop preparation is complete. Click Open USB / Wi-Fi to start the desktop.';echo DOVEDEX_SETUP_READY=samsung;exit 0;fi
  echo 'The phone restarted, but Samsung did not enable its desktop commands. Unlock the phone and click Prepare Android desktop again.';exit 5
 }
 if [ -r "$saved" ];then
  saved_serial=$(sed -n 's/^serial=//p' "$saved")
  [ -z "$saved_serial" ] || [ "$saved_serial" = "$serial" ] || {
   echo 'This preparation belongs to another phone. Connect the original Android device; no setting was changed.';exit 4;
  }
  # Resume: the phone already restarted with the debug tag -> restore now.
  current_boot=$(phone_boot)
  [ -n "$current_boot" ] || { echo 'Could not read the phone session identity. Unlock the phone and try again.';exit 5; }
  if [ "$current_boot" != "$(sed -n 's/^boot=//p' "$saved")" ];then restore_original;fi
  echo 'Preparation was started earlier but the phone has not restarted yet. Restarting it now.'
 else
  if dms_ready;then note9_hdmi_ready || exit $?;echo 'Samsung desktop is already prepared. Click Open USB / Wi-Fi.';echo DOVEDEX_SETUP_READY=samsung;exit 0;fi
  original_raw=$(adb -s "$serial" shell getprop persist.log.tag.DMS) || {
   echo 'Could not read the original phone setting; nothing was changed.';exit 4;
  }
  original=$(printf '%s' "$original_raw" | tr -d '\r')
  safe_value "$original" || { echo 'Unexpected current phone setting; nothing was changed.';exit 4; }
  boot=$(phone_boot);[ -n "$boot" ] || { echo 'Could not read the phone session identity; nothing was changed.';exit 4; }
  printf 'original=%s\nboot=%s\nserial=%s\n' "$original" "$boot" "$serial" > "$saved.new" && mv "$saved.new" "$saved" && sync || {
   echo 'Could not save the original setting on USB; nothing was changed.';exit 4;
  }
  echo 'Original setting saved. Restarting the Android device once; keep the USB cable connected.'
 fi
 adb -s "$serial" shell setprop persist.log.tag.DMS DEBUG || {
  echo 'Could not set up preparation. The original setting is saved; reconnect and click Prepare Android desktop again.';exit 5;
 }
 debug_raw=$(adb -s "$serial" shell getprop persist.log.tag.DMS) || {
  echo 'Could not verify preparation. The original setting is saved; reconnect and click Prepare Android desktop again.';exit 5;
 }
 [ "$(printf '%s' "$debug_raw" | tr -d '\r')" = DEBUG ] || {
  restore_value
  echo 'The phone did not accept the setting; nothing was kept. Unlock the phone and click Prepare Android desktop again.';exit 5;
 }
 boot=$(sed -n 's/^boot=//p' "$saved")
 adb -s "$serial" reboot || :
 misses=0;restarts=0
 while [ "$(date +%s)" -lt "$adb_deadline" ];do
  sleep 5
  if [ "$(adb -s "$serial" get-state 2>/dev/null || :)" != device ];then
   misses=$((misses+1))
   # About 40 s after the restart request a missing phone usually means the
   # USB server lost it during re-enumeration; restart that server (max 3).
   if [ "$misses" -ge 8 ] && [ "$restarts" -lt 3 ];then
    echo 'Phone not visible yet; restarting the USB debugging service.'
    restart_usb_server;restarts=$((restarts+1));misses=0
   fi
   continue
  fi
  [ "$(adb -s "$serial" shell getprop sys.boot_completed 2>/dev/null | tr -d '\r')" = 1 ] || continue
  current_boot=$(phone_boot)
  if [ -n "$current_boot" ] && [ "$current_boot" != "$boot" ];then echo 'Phone restarted.';restore_original;fi
 done
 echo 'The phone has not come back yet. Unlock it, accept Allow USB debugging if asked, then click Prepare Android desktop again to finish.'
 exit 5
fi
if [ "$action" = prepare-wifi ];then
 [ "$mode" = usb ] || { echo 'Connect an authorized USB device for Wi-Fi setup.';exit 2; }
 dock_cidr=$(ip -4 addr show wlan0 | awk '/inet / {print $2;exit}')
 gateway=$(ip route | awk '$1=="default"&&$2=="via" {for(i=4;i<NF;i++)if($i=="dev"&&$(i+1)=="wlan0"){print $3;exit}}')
 phone_ips=$(adb -s "$serial" shell ip -4 addr show | tr -d '\r' | awk '/inet / {split($2,a,"/");print a[1]}')
 phone_ip=$(printf '%s\n' "$phone_ips" | awk -v cidr="$dock_cidr" -v gateway="$gateway" -f "$B/wifi-address.awk") || {
  echo 'No unique device address on the dock Wi-Fi network. Connect DoveOS to the device hotspot, or put both on the same Wi-Fi, then repeat setup.';exit 4;
 }
 usb_identity=$(adb -s "$serial" shell getprop ro.serialno | tr -d '\r')
 [ -n "$usb_identity" ] || { echo 'Device identity unavailable; Wi-Fi setup was not saved.';exit 4; }
 if [ "$phone_ip" = "$gateway" ];then echo "Device hotspot detected: $phone_ip.";else echo "Device address on the dock Wi-Fi network: $phone_ip.";fi
 current_port=$(adb -s "$serial" shell getprop service.adb.tcp.port | tr -d '\r')
 if [ "$current_port" != 5555 ];then adb -s "$serial" tcpip 5555;fi
 ensure_server wifi adb-wifi 5039
 wifi_adb connect "$phone_ip:5555"
 wifi_state=$(wifi_adb -s "$phone_ip:5555" get-state 2>/dev/null || :)
 if [ "$wifi_state" != device ];then
  wifi_adb -s "$phone_ip:5555" wait-for-device >/dev/null 2>&1 || :
  wifi_state=$(wifi_adb -s "$phone_ip:5555" get-state 2>/dev/null || :)
 fi
 [ "$wifi_state" = device ] || { echo 'Wi-Fi ADB is not authorized or reachable. Keep USB connected, accept any debugging prompt, then repeat setup.';exit 4; }
 wifi_identity=$(wifi_adb -s "$phone_ip:5555" shell getprop ro.serialno | tr -d '\r')
 if [ "$wifi_identity" != "$usb_identity" ];then
  wifi_adb disconnect "$phone_ip:5555" >/dev/null 2>&1 || :
  echo 'Wi-Fi device identity differs from the authorized USB device. Address was not saved.';exit 4;
 fi
 echo 'Wi-Fi connection authorized; identity matches the USB device.'
 echo "DOVEDEX_WIFI_ENDPOINT=$phone_ip:5555"
 echo 'Wi-Fi address verified. Check Wi-Fi before removing only the phone USB cable. After a phone restart or network change, repeat USB setup.'
 exit 0
fi
if [ "$action" = check ];then
 if [ "$mode" = wifi ];then echo "Verified Wi-Fi connection: $address";fi
 echo 'USB/Wi-Fi ADB is ready. Click Open USB / Wi-Fi to start the desktop.'
 exit 0
fi
[ "$action" = stream ] || exit 2
provider=virtual
desktop_windows=0
if [ "$model:$sdk" = SM-N960F:29 ];then
 note9_read_state(){
  dex_raw=$(adb -s "$serial" shell dumpsys desktopmode) || return 1
  dex_state=$(printf '%s' "$dex_raw" | tr -d '\r')
  # dumpsys includes old ENABLED log entries. Only the current anchored fields
  # describe the desktop we can capture now.
  dex_display=$(printf '%s\n' "$dex_state" | sed -n 's/^ *mDesktopDisplayId=\([0-9][0-9]*\) *$/\1/p')
  case "$dex_display" in ''|0|*[!0-9]*) return 1;;esac
  printf '%s\n' "$dex_state" | grep '^ *mState=.*SemDesktopModeState(ENABLED, STATE_UNDEFINED, DISPLAY_TYPE_DUAL)' >/dev/null
 }
 if ! note9_read_state;then
  fingerprint=$(adb -s "$serial" shell getprop ro.build.fingerprint | tr -d '\r')
  [ "$fingerprint" = 'samsung/crownltexx/crownlte:10/QP1A.190711.020/N960FXXU9FVG2:user/release-keys' ] || {
   echo 'Android device DeX is inactive. Automatic activation is not verified for this phone firmware.';exit 4;
  }
  # Normal USB DeX creates the separate Samsung desktop without the boot-
  # cached debug workaround. Exact firmware and unlocked phone are verified
  # again by its owned-session supervisor before it claims CONN.
  if [ "$mode" = usb ];then
   [ "${DOVEDEX_USB_BRIDGE_CHILD:-0}" != 1 ] || { echo 'Samsung USB desktop disappeared before capture. Reconnect the phone and open again.';exit 4; }
   bridge_manifest=$(sha256sum "$B/note9-usb.sha256")
   [ "${bridge_manifest%% *}" = 90c54b45d18effd09473401221de33b4ae5e6932692254fc89d1d4d53a71be62 ] || { echo 'Samsung USB bridge manifest differs.';exit 2; }
   (cd "$B";sha256sum -c note9-usb.sha256 >/dev/null) || { echo 'Samsung USB bridge verification failed.';exit 2; }
   export DOVEDEX_BASE="$B"
   exec chroot /proc/1/root /bin/sh "$B/note9-usb.sh" "$serial" "$@"
  fi
  # The prepared Samsung service caches this capability until a phone reboot.
  # Do not change its persistent diagnostic flag or reboot the phone here.
  dex_help=$(adb -s "$serial" shell timeout 5 cmd desktopmode help 2>&1 || :)
  printf '%s\n' "$dex_help" | grep '^DesktopModeService commands:' >/dev/null || {
   echo 'Samsung desktop needs preparation after its phone restart. Choose USB, connect the phone and click Prepare Android desktop (this verified phone restarts once), then open the desktop.';exit 4;
  }
  lock_raw=$(adb -s "$serial" shell dumpsys window policy) || {
   echo 'Could not verify the phone unlock state. Check USB authorization and retry; preparation was not changed.';exit 4;
  }
  if printf '%s\n' "$lock_raw" | tr -d '\r' | grep '^ *mInputRestricted=true *$' >/dev/null;then
   echo 'Android device preparation is already complete, but the phone is locked. Unlock it using its screen or a normal unlock view, then click Open USB / Wi-Fi. Do not run Prepare again.';exit 4
  fi
  printf '%s\n' "$lock_raw" | tr -d '\r' | grep '^ *mInputRestricted=false *$' >/dev/null || {
   echo 'Phone unlock state is unavailable. Unlock the phone and retry; preparation was not changed.';exit 4;
  }
  # User requested the HDMI preference be applied directly, not just checked.
  note9_apply_hdmi || exit $?
  adb_deadline=$(($(date +%s)+20))
  echo 'Reactivating the prepared Android device DeX desktop...'
  : >"$B/diagnostics/note9-activation.log"
  # Exit DeX can remove the desktop without clearing Samsung's forced-screen
  # latch. "on" is then a no-op. Reset only a verified inactive internal
  # session with no physical display; never interrupt a connected display.
  if printf '%s\n' "$dex_state" | grep '^ *mDesktopDisplayId=-1 *$' >/dev/null &&
     printf '%s\n' "$dex_state" | grep '^ *mForcedInternalScreenModeEnabled=true *$' >/dev/null &&
     printf '%s\n' "$dex_state" | grep '^ *mConnectedDisplay=null *$' >/dev/null &&
     printf '%s\n' "$dex_state" | grep '^ *mIsExternalDisplayConnected=false *$' >/dev/null;then
   echo 'Resetting the inactive Samsung internal-screen state...'
   adb -s "$serial" shell timeout 5 cmd desktopmode off >>"$B/diagnostics/note9-activation.log" 2>&1 || :
   dex_reset_ok=0
   for reset_attempt in 1 2 3 4 5 6;do
    if note9_read_state;then
     echo 'Samsung activated a desktop while resetting; reconnect after closing that session.';exit 4
    fi
    if printf '%s\n' "$dex_state" | grep '^ *mForcedInternalScreenModeEnabled=false *$' >/dev/null;then dex_reset_ok=1;break;fi
    sleep 0.5
   done
   [ "$dex_reset_ok" = 1 ] || {
    echo 'Samsung internal-screen reset did not complete. Unlock the phone and retry.';exit 4;
   }
  fi
  adb -s "$serial" shell timeout 5 cmd desktopmode on >>"$B/diagnostics/note9-activation.log" 2>&1 || :
  dex_ready=0
  while [ "$(date +%s)" -lt "$adb_deadline" ];do
   if note9_read_state;then dex_ready=1;break;fi
   sleep 0.5
  done
  [ "$dex_ready" = 1 ] || {
   echo 'Android device DeX did not become active. Unlock the phone and retry. See diagnostics/note9-activation.log.';exit 4;
  }
  adb_deadline=0
 fi
 provider=note9
 if [ "${DOVEDEX_USB_BRIDGE_CHILD:-0}" = 1 ];then
  echo "Using Samsung USB DeX display $dex_display; its owning USB session closes with this viewer."
 else
  echo "Using existing Samsung DeX display $dex_display. Your phone desktop stays active when the viewer closes."
 fi
elif [ "$sdk" -ge 33 ];then
 : # Existing Android13+ route: no special preparation or phone settings change.
 # Samsung One UI 8 (API 36+) puts the DeX taskbar on this display; switching
 # only this display to freeform gives DeX desktop windows. Nothing is saved
 # on the phone: the mode ends with the display (verified S25, 2026-11-08).
 maker=$(adb -s "$serial" shell getprop ro.product.manufacturer | tr -d '\r')
 # Settings > Samsung DeX desktop: overlay = Full DeX, window = Light DeX.
 desktop_route=${11:-${DOVEDEX_DESKTOP_ROUTE:-overlay}}
 case "$desktop_route" in overlay|window);;*) exit 2;;esac
 # Preferred: an Android overlay (simulated external) display. One UI 8 runs
 # full DeX on it (title bars, taskbar with running apps, DeX lock screen;
 # verified S25, 2026-11-08). It is created after the cleanup trap below and
 # always removed again. DOVEDEX_DESKTOP_ROUTE=window keeps the window route.
 if [ "$maker" = samsung ] && [ "$sdk" -ge 36 ] && [ "$desktop_route" = overlay ];then
  provider=samsung-overlay
 elif [ "$maker" = samsung ] && [ "$sdk" -ge 36 ] && [ "${DOVEDEX_DESKTOP_WINDOWS:-1}" = 1 ];then
  desktop_windows=1
  echo 'Light DeX: movable DeX windows without the phone preview. Keep the phone unlocked (or use phone screen off) so the DeX taskbar shows apps.'
 fi
elif [ "$sdk" -ge 29 ];then
 if desktop_existing_samsung;then
  provider=existing-samsung
  echo "Using the already-active Samsung desktop on display $dex_display."
 else
  desktop_generic_ready || exit $?
  provider=virtual-legacy
  echo 'Using the prepared Android developer desktop. Its features depend on this phone firmware.'
 fi
else
 echo 'This desktop-only route needs Android 10 or newer. This phone has no supported desktop preparation method.';exit 4
fi
# Validated profile fields. Never interpolate phone or user text into a shell command.
bitrate=${4:-4};fps=${5:-30};size=${6:-720};codec=${7:-h264};audio=${8:-0}
audio_delay=${9:-0}
phone_screen_off=${10:-0}
case "$phone_screen_off" in 0) keep_active=false;;1) keep_active=true;;*) exit 2;;esac
case "$audio_delay" in ''|*[!0-9]*) exit 2;;esac
[ "$audio_delay" -le 250 ] || exit 2
case "$bitrate:$fps:$size" in *[!0-9:]*) exit 2;;esac
[ "$bitrate" -ge 1 ] && [ "$bitrate" -le 20 ] && [ "$fps" -ge 15 ] && [ "$fps" -le 60 ] || { echo 'This receiver supports up to 20 Mb/s and 60 FPS.';exit 4; }
case "$size" in 720) display=1280x720/160;max_size=1280;;1080) display=1920x1080/184;max_size=1920;;*) exit 4;;esac
display_option="new_display=$display"
case "$provider" in note9|existing-samsung) display_option="display_id=$dex_display";;esac
test_option=log_level=info
case "${DOVEDEX_TEST_APP:-}" in ''|org.doveos.dovedexmotion) ;;*) exit 4;;esac
case "$codec" in h264|h265) ;;hevc) codec=h265;;*) exit 4;;esac
if [ "$provider:$mode" = note9:usb ];then
 codec=h265
 echo 'Using H.265 for Android device USB desktop capture (verified Samsung encoder compatibility).'
fi
case "$audio" in 0|1) ;;*) exit 4;;esac
# Settings > Sound > Play sound on: 1 = dock and phone (Android 13+).
sound_dup=${12:-0}
case "$sound_dup" in 0|1) ;;*) exit 2;;esac
# Physical keyboard support uses scrcpy's standard UHID control messages.
keyboard_mode=${DOVEDEX_KEYBOARD:-auto}
case "$keyboard_mode" in auto|uhid|sdk);;*)exit 2;;esac
if [ "$keyboard_mode" != sdk ];then
 keyboard_access=$(adb -s "$serial" shell 'test -r /dev/uhid && test -w /dev/uhid && echo UHID_ACCESS_OK' </dev/null 2>/dev/null | tr -d '\r' || :)
 if [ "$keyboard_access" = UHID_ACCESS_OK ];then keyboard_mode=uhid
 elif [ "$keyboard_mode" = uhid ];then echo 'This phone does not allow UHID keyboard access.';exit 4
 else keyboard_mode=sdk;echo 'Physical keyboard access unavailable; using software keys with limited language support.';fi
fi
export DOVEDEX_KEYBOARD="$keyboard_mode"
if [ "$keyboard_mode" = uhid ];then echo 'Physical keyboard mode: select Arabic and English in the phone keyboard settings once. Shift+Space switches input language; Alt+K opens physical keyboard settings.';fi
audio10=0
native_audio_requested=0
if [ "$audio" = 1 ] && [ "${DOVEDEX_USB_BRIDGE_CHILD:-0}" = 1 ];then
 native_audio_requested=1;audio=0
 echo 'Sound requested through the Samsung USB audio stream; no Android playback-capture app is needed.'
elif [ "$audio" = 1 ] && [ "$sdk" = 29 ];then
 audio10=1;audio=0
 echo 'Android10 sound uses a phone permission/capture prompt. Set phone media volume to zero for dock-only sound. Apps may restrict audio capture.'
elif [ "$audio" = 1 ] && [ "$sdk" -lt 30 ];then
 echo 'This Android version cannot forward sound; continuing with video only.'
 audio=0
fi
sound_option=false
[ "$audio" = 0 ] || sound_option=true
audio_source=output;audio_dup=false
if [ "$sound_option" = true ] && [ "$sound_dup" = 1 ];then
 if [ "$sdk" -ge 33 ];then audio_source=playback;audio_dup=true;echo 'Sound plays on the dock and on the phone.'
 else echo 'Dock and phone sound needs Android 13 or newer; playing on the dock only.';fi
fi
mkdir "$R/session-lock" 2>/dev/null || { echo 'A viewer is already active. Close it with Alt+Q before starting another.';exit 4; }
printf '%s\n' "$$" > "$R/session-lock/owner"
decoder= phone= viewer= quit= pointer= pointer_token= watcher= audio_player= audio10_player= wifi_power= windows_helper= dex_logcat= dex_watch=
overlay_active=0
overlay_mark="$desktop_home/.config/dovedex/overlay-pending"
overlay_restore(){
 # DoveDeX only creates the overlay when the phone had none, so restoring
 # the original value is always a delete. The mark survives a crash so the
 # next start knows the leftover overlay is ours.
 [ "$overlay_active" = 1 ] || return 0
 overlay_active=0
 adb -s "$serial" shell settings delete global overlay_display_devices </dev/null >/dev/null 2>&1 || :
 if [ "$(adb -s "$serial" shell settings get global overlay_display_devices </dev/null 2>/dev/null | tr -d '\r')" = null ];then
  rm -f "$overlay_mark";echo 'Simulated DeX display removed from the phone.'
 else
  echo 'Could not confirm removal of the simulated DeX display; it is removed on the next DoveDeX start, or in phone Developer options > Simulate secondary displays.'
 fi
}
cleanup(){
 # A second signal (the GUI guard or closing DoveDeX) must not stop cleanup
 # before the session lock and display handoff are released.
 trap - EXIT;trap '' INT TERM HUP PIPE
 if [ -n "$audio10_player" ];then
  audio10_cmd=$(tr '\000' ' ' <"/proc/$audio10_player/cmdline" 2>/dev/null || :)
  audio10_parent=$(awk '/^PPid:/ {print $2}' "/proc/$audio10_player/status" 2>/dev/null || :)
  case "$audio10_cmd" in "/bin/sh $B/audio10.sh "*)
   [ "$audio10_parent" = "$$" ] || audio10_player=;;
   *) audio10_player=;;
  esac
 fi
 [ -z "$watcher" ] || kill "$watcher" 2>/dev/null || :
 if [ -n "$pointer_token" ];then
  adb -s "$serial" shell touch "/data/local/tmp/$pointer_token.stop" >/dev/null 2>&1 || :
  sleep 1
 fi
 # Closing the viewer releases its socket. Let the decoder stop VOUT and free
 # its firmware instance before terminating the broker process group.
 for pid in "$viewer" "$phone" "$quit" "$pointer" "$audio_player" "$audio10_player" "$windows_helper" "$dex_logcat" "$dex_watch";do [ -z "$pid" ] || kill "$pid" 2>/dev/null || :;done
 if [ -n "$decoder" ];then
  closing=0
  while kill -0 "$decoder" 2>/dev/null && ! grep -q '^DIRECT_SESSION_CLOSED$' "$B/diagnostics/decoder.log" && [ "$closing" -lt 12 ];do
   sleep 1;closing=$((closing+1))
  done
  kill "$decoder" 2>/dev/null || :
 fi
 sleep 2
 if [ -n "$audio10_player" ];then
  # Allow the audio child to close its owned socket and phone capture normally.
  for n in $(seq 1 40);do kill -0 "$audio10_player" 2>/dev/null || break;sleep 0.5;done
 fi
 for pid in "$viewer" "$phone" "$decoder" "$quit" "$pointer" "$watcher" "$audio_player" "$audio10_player" "$windows_helper" "$dex_logcat" "$dex_watch";do [ -z "$pid" ] || { kill -9 "$pid" 2>/dev/null || :;wait "$pid" 2>/dev/null || :; };done
 if [ -n "$wifi_power" ];then
  kill -TERM "$wifi_power" 2>/dev/null || :
  wait "$wifi_power" 2>/dev/null || :
 fi
 rm -f "$R/audio.fifo"
 if [ "$(cat /tmp/doveos-direct-display 2>/dev/null || :)" = "$decoder" ];then rm -f /tmp/doveos-direct-display /tmp/doveos-direct-display.ready;fi
 # Older running desktop bridges paint one stale fb0 snapshot on handoff.
 # Clear it after their first frame; updated bridges no longer create it.
 if [ -x "$R/dovedex-refresh-overlay" ];then
  sleep 1
  "$R/dovedex-refresh-overlay" || :
 fi
 adb -s "$serial" forward --remove tcp:27193 >/dev/null 2>&1 || :
 overlay_restore
 rm -f "$R/session-lock/owner"
 rmdir "$R/session-lock" 2>/dev/null || :
}
trap cleanup EXIT INT TERM HUP
rm -f "$R/session.stop"
if [ "$mode" = wifi ];then
 # The owned helper restores the original radio setting on stream exit,
 # parent exit or its deadline. No adapter reset or global policy change.
 "$R/wifi-stream-power" --guard "$$" > "$B/diagnostics/wifi-power.log" 2>&1 </dev/null &
 wifi_power=$!
 for n in $(seq 1 40);do
  grep -qE 'PS_READY=1|PS_ALREADY_DISABLED=1' "$B/diagnostics/wifi-power.log" && break
  kill -0 "$wifi_power" 2>/dev/null || break
  sleep 0.1
 done
 if grep -qE 'PS_READY=1|PS_ALREADY_DISABLED=1' "$B/diagnostics/wifi-power.log";then
  echo 'Low-delay Wi-Fi mode active; original power saving returns when streaming ends.'
 else
  echo 'Wi-Fi power-saving control unavailable; streaming continues. See diagnostics/wifi-power.log.'
 fi
fi
"$R/dovedex-run" 1800 "$R/dovedex-quit" --stop-file "$R/session.stop" >"$B/diagnostics/quit.log" 2>&1 </dev/null &
quit=$!
if [ "$provider" = samsung-overlay ];then
 overlay_now=$(adb -s "$serial" shell settings get global overlay_display_devices </dev/null 2>/dev/null | tr -d '\r' || :)
 overlay_ours=0
 if [ "$overlay_now" = null ];then overlay_ours=1
 elif [ -f "$overlay_mark" ] && printf '%s\n' "$overlay_now" | grep -Eq '^[0-9]+x[0-9]+/[0-9]+$';then overlay_ours=1
 fi
 dex_display=
 if [ "$overlay_ours" = 1 ];then
  mkdir -p "${overlay_mark%/*}";: > "$overlay_mark"
  overlay_active=1
  # The overlay copies the phone refresh rate when created, so create it
  # with the phone screen awake (dozing gives 30 Hz).
  adb -s "$serial" shell input keyevent WAKEUP </dev/null >/dev/null 2>&1 || :
  adb -s "$serial" shell settings delete global overlay_display_devices </dev/null >/dev/null 2>&1 || :
  sleep 1
  # $display is one of the fixed values set above (e.g. 1920x1080/240).
  adb -s "$serial" shell settings put global overlay_display_devices "$display" </dev/null >/dev/null 2>&1 || :
  for n in $(seq 1 20);do
   dex_display=$(adb -s "$serial" shell cmd display get-displays </dev/null 2>/dev/null | tr -d '\r' | sed -n 's/^Display id \([0-9][0-9]*\): DisplayInfo{"Overlay #1".*/\1/p' | head -n 1 || :)
   [ -z "$dex_display" ] || break
   sleep 0.5
  done
 fi
 if [ -n "$dex_display" ];then
  display_option="display_id=$dex_display"
  echo "Samsung DeX external-display mode on display $dex_display. Unlock the phone once; use phone screen off to keep it unlocked with a dark panel."
  # Shrink Android's preview of the simulated display on the phone screen:
  # one two-finger pinch inside its window (Android minimum 30%). Best effort;
  # verified helper, coordinates from the window frame (S25 test 2026-11-09:
  # 960x540 -> 576x324). DOVEDEX_PREVIEW_SHRINK=0 skips it.
  if [ "${DOVEDEX_PREVIEW_SHRINK:-1}" = 1 ];then
   shrink_hash=6839bba2dc98bd4a08a503d47fe2f5f88d55962749eb174da5b93d70ce2dbae8
   shrink_local=$(sha256sum "$B/dovedex-preview-shrink.jar" 2>/dev/null || :)
   if [ "${shrink_local%% *}" = "$shrink_hash" ] && adb -s "$serial" push "$B/dovedex-preview-shrink.jar" /data/local/tmp/dovedex-preview-shrink.jar </dev/null >/dev/null 2>&1;then
    shrink_remote=$(adb -s "$serial" shell sha256sum /data/local/tmp/dovedex-preview-shrink.jar </dev/null 2>/dev/null || :)
    frame=
    for n in 1 2 3 4 5 6;do
     frame=$(adb -s "$serial" shell dumpsys window windows </dev/null 2>/dev/null | tr -d '\r' | awk '/u0 Overlay #1: /{p=1} p && /Frames:/{print; exit}' | grep -oE 'frame=\[[0-9]+,[0-9]+\]\[[0-9]+,[0-9]+\]' || :)
     [ -z "$frame" ] || break
     sleep 0.5
    done
    fl=$(printf %s "$frame" | tr -c '0-9' ' ')
    fx=$(echo $fl | cut -d' ' -f1);fy=$(echo $fl | cut -d' ' -f2);fr=$(echo $fl | cut -d' ' -f3);fb=$(echo $fl | cut -d' ' -f4)
    case "$fx:$fy:$fr:$fb" in *[!0-9:]*|:*|*::*|*:) fr=0;;esac
    if [ "${shrink_remote%% *}" = "$shrink_hash" ] && [ -n "$frame" ] && [ "${fr:-0}" -gt $((fx+200)) ] && [ "${fb:-0}" -gt $((fy+120)) ];then
     fw=$((fr-fx));fh=$((fb-fy));fcx=$((fx+fw/2));fcy=$((fy+fh/2))
     shrink_out=$(adb -s "$serial" shell CLASSPATH=/data/local/tmp/dovedex-preview-shrink.jar app_process / PreviewShrink $((fx+fw/10)) $((fy+fh/5)) $((fr-fw/10)) $((fb-fh/5)) $((fcx-fw/12)) $((fcy-fh/12)) $((fcx+fw/12)) $((fcy+fh/12)) </dev/null 2>&1 | tr -d '\r' || :)
     echo "PREVIEW_SHRINK frame=$frame result=$(printf %s "$shrink_out" | tail -n 1)" >> "$B/diagnostics/preview-shrink.log"
    else
     echo "PREVIEW_SHRINK_SKIPPED frame=${frame:-none}" >> "$B/diagnostics/preview-shrink.log"
    fi
   fi
  fi
 else
  if [ "$overlay_ours" = 1 ];then
   echo 'The simulated DeX display did not start; using the DeX window route instead.'
   overlay_restore
  else
   echo 'The phone already has its own simulated display; using the DeX window route instead.'
  fi
  provider=virtual;desktop_windows=1
 fi
fi
adb -s "$serial" push "$R/scrcpy-server-4.1" /data/local/tmp/dovedex-scrcpy-server-4.1.jar >/dev/null
hash=$(adb -s "$serial" shell sha256sum /data/local/tmp/dovedex-scrcpy-server-4.1.jar)
[ "${hash%% *}" = deacb991ed2509715160ffdc7907e47b4160eb30d1566217e9047fd5b8850cae ] || { echo 'Phone server verification failed.';exit 5; }
adb -s "$serial" forward tcp:27193 localabstract:scrcpy_0d0e0303 >/dev/null
rm -f /tmp/dovedex-rtk.sock /tmp/doveos-direct-display.ready
DOVEDEX_BASE="$B" chroot /proc/1/root /bin/sh "$B/native-decoder.sh" >"$B/diagnostics/decoder.log" 2>&1 </dev/null &
decoder=$!
ticks=0
while [ ! -S /tmp/dovedex-rtk.sock ] && kill -0 "$decoder" 2>/dev/null && [ "$ticks" -lt 12 ];do sleep 1;ticks=$((ticks+1));done
[ -S /tmp/dovedex-rtk.sock ] && kill -0 "$decoder" 2>/dev/null || { cat "$B/diagnostics/decoder.log";exit 5; }
if [ "$audio" = 1 ];then
 rm -f "$R/audio.fifo";mkfifo "$R/audio.fifo";chmod 600 "$R/audio.fifo"
 chmod 700 "$R/dovedex-pcm"
 "$R/dovedex-run" 1800 chroot /proc/1/root "$R/dovedex-pcm" "$R/audio.fifo" >"$B/diagnostics/audio.log" 2>&1 </dev/null &
 audio_player=$!
fi
HOME="$adb_home" LD_LIBRARY_PATH="$adb_lib" ADB_LIBUSB=1 "$R/dovedex-run" 1800 "$R/$adbname" -P "$port" -s "$serial" shell CLASSPATH=/data/local/tmp/dovedex-scrcpy-server-4.1.jar app_process / com.genymobile.scrcpy.Server 4.1 scid=0d0e0303 tunnel_forward=true audio="$sound_option" audio_codec=opus audio_bit_rate=128000 audio_source="$audio_source" audio_dup="$audio_dup" control=true video_codec="$codec" video_bit_rate="${bitrate}000000" max_fps="$fps" "$display_option" max_size="$max_size" cleanup=true keep_active="$keep_active" "$test_option" >"$B/diagnostics/scrcpy-server.log" 2>&1 </dev/null &
phone=$!
sleep 2
if [ "$provider" = virtual-legacy ];then desktop_launch_secondary || exit $?;fi
if [ "$provider" = note9 ];then
 adb -s "$serial" push "$R/dovedex-pointer.jar" /data/local/tmp/dovedex-pointer.jar >/dev/null
 localhash=$(sha256sum "$R/dovedex-pointer.jar");remotehash=$(adb -s "$serial" shell sha256sum /data/local/tmp/dovedex-pointer.jar)
 [ "${localhash%% *}" = "${remotehash%% *}" ] || { echo 'Pointer helper transfer verification failed.';exit 5; }
 pointer_token="dovedex-$$"
 adb -s "$serial" shell rm -f "/data/local/tmp/$pointer_token.stop"
 HOME="$adb_home" LD_LIBRARY_PATH="$adb_lib" ADB_LIBUSB=1 "$R/dovedex-run" 1800 "$R/$adbname" -P "$port" -s "$serial" shell CLASSPATH=/data/local/tmp/dovedex-pointer.jar app_process / PointerLease "$dex_display" "$pointer_token" >"$B/diagnostics/pointer.log" 2>&1 </dev/null &
 pointer=$!
fi
forward_text=$sound_option
[ "$audio10" = 0 ] || forward_text='Android10 playback capture (approve on phone)'
[ "$native_audio_requested" = 0 ] || forward_text='Samsung USB AAC (native session)'
echo "Starting direct hardware display: ${size}p, up to ${fps} FPS. Ctrl+Alt+Shift+Q returns to DoveOS. Forward sound: $forward_text."
if [ "$audio" = 1 ];then
 export DOVEDEX_AUDIO_FIFO="$R/audio.fifo"
 export DOVEDEX_AUDIO_DELAY_MS="$audio_delay"
else
 unset DOVEDEX_AUDIO_FIFO
 unset DOVEDEX_AUDIO_DELAY_MS
fi
export DOVEDEX_PHONE_SCREEN_OFF="$phone_screen_off"
"$R/dovedex-run" 1800 "$R/dovedex-viewer" 27193 --direct >"$B/diagnostics/viewer.log" 2>&1 &
viewer=$!
if [ "$desktop_windows" = 1 ];then
 # scrcpy creates the display after the viewer connects and logs its id.
 # The id is digits only (sed match) before it reaches the phone command.
 (
  n=0
  while [ "$n" -lt 40 ];do
   vd=$(sed -n 's/^.*INFO: New display: [0-9x/]* (id=\([0-9][0-9]*\)).*$/\1/p' "$B/diagnostics/scrcpy-server.log" 2>/dev/null | tail -n 1)
   if [ -n "$vd" ];then
    if adb -s "$serial" shell cmd window set-display-windowing-mode -d "$vd" 5 </dev/null;then
     echo "DESKTOP_WINDOWS_ON display=$vd"
    else
     echo "DESKTOP_WINDOWS_FAILED display=$vd"
    fi
    exit 0
   fi
   n=$((n+1));sleep 0.5
  done
  echo 'DESKTOP_WINDOWS_NO_DISPLAY_ID'
 ) >"$B/diagnostics/desktop-windows.log" 2>&1 </dev/null &
 windows_helper=$!
fi
if [ "$provider" = samsung-overlay ] || [ "$desktop_windows" = 1 ];then
 # DeX quick panel "Disconnect display" only broadcasts a Wireless DeX
 # disconnect (log tag HoneySpace.Dex.SwitchOrDisconnectTile, seen on the S25
 # 2026-11-09), which nothing answers for this display. Treat it like
 # Ctrl+Alt+Shift+Q: the viewer exits on session.stop and cleanup runs.
 phone_now=$(adb -s "$serial" shell 'date "+%m-%d %H:%M:%S.000"' </dev/null 2>/dev/null | tr -d '\r' || :)
 case "$phone_now" in [0-9][0-9]-[0-9][0-9]\ [0-9][0-9]:[0-9][0-9]:[0-9][0-9].000)
  rm -f "$R/dex-disconnect.log"
  HOME="$adb_home" LD_LIBRARY_PATH="$adb_lib" ADB_LIBUSB=1 "$R/dovedex-run" 1800 "$R/$adbname" -P "$port" -s "$serial" logcat -T "$phone_now" -v brief 'HoneySpace.Dex.SwitchOrDisconnectTile:I' '*:S' >"$R/dex-disconnect.log" 2>&1 </dev/null &
  dex_logcat=$!
  (
   while kill -0 "$dex_logcat" 2>/dev/null;do
    if grep -q 'send Disconnect' "$R/dex-disconnect.log" 2>/dev/null;then
     : > "$R/session.stop";echo 'DEX_DISCONNECT_TILE_EXIT';break
    fi
    sleep 1
   done
  ) >"$B/diagnostics/dex-disconnect.log" 2>&1 </dev/null &
  dex_watch=$!;;
 esac
fi
if [ "$audio10" = 1 ];then
 # Independent child: denied/unsupported playback capture never breaks video.
 DOVEDEX_BASE="$B" /bin/sh "$B/audio10.sh" "$adbname" "$port" "$serial" "$audio_delay" >"$B/diagnostics/audio10.log" 2>&1 </dev/null &
 audio10_player=$!
fi
if [ "$provider" = note9 ];then
 HOME="$adb_home" LD_LIBRARY_PATH="$adb_lib" ADB_LIBUSB=1 "$R/dovedex-run" 1800 /bin/sh "$B/watch-desktop-mode.sh" "$adbname" "$port" "$serial" "$$" >"$B/diagnostics/dex-exit.log" 2>&1 </dev/null &
 watcher=$!
fi
result=0;wait "$viewer" || result=$?
cat "$B/diagnostics/viewer.log"
echo 'Viewer closed; DoveOS desktop remains running.'
exit "$result"
