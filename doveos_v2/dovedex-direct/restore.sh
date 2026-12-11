#!/bin/sh
. "$(dirname -- "$0")/common.sh"
. "$STAGE/station-recovery.sh"
. "$STAGE/post-restore.sh"
# Both the independent guard and the owner call this idempotently.
mkdir "$STAGE/restore-lock" 2>/dev/null || exit 0
trap 'rmdir "$STAGE/restore-lock" 2>/dev/null || :' EXIT
[ ! -f "$STAGE/restored" ] || exit 0
echo RESTORE_BEGIN >> "$STAGE/events.log"
: > "$STAGE/stop"
# Input window first (it releases held keys/buttons through the receiver),
# then the receiver sends RTSP TEARDOWN and closes UIBC.
signal_saved input TERM
for label in events dhcp receiver;do signal_saved "$label" TERM;done
sleep 3
for label in input events dhcp receiver;do signal_saved "$label" KILL;done
if [ -f "$STAGE/ext-listen-cleared" ];then
 # HP's exact extended-listen values are not readable; DoveOS's own Wi-Fi
 # pause (P2P_SET disabled 1 -> p2p_flush) leaves the same cleared state.
 echo P2P_EXT_LISTEN_LEFT_CLEARED >> "$STAGE/events.log"
fi
result=0
display_retained=0
if [ -f "$STAGE/playback-owned" ];then
 if ! sh "$STAGE/playback.sh" stop;then display_retained=1;result=1;fi
fi
if [ -f "$STAGE/interface-cycle" ];then
 ip link set wlan0 up || result=1
 ip link set p2p0 up || result=1
 signal_saved station CONT
 signal_saved p2p_control CONT
fi
if [ -f "$STAGE/radio-owned" ];then
 ok p2p_stop_find || result=1
 # Only this trial's nonpersistent group can exist: preflight requires none.
 ctrl p2p_group_remove p2p0 >/dev/null 2>&1 || :
 ok disconnect || result=1
 ip addr flush dev p2p0 >/dev/null 2>&1 || result=1
 if [ -s "$STAGE/original-p2p-cidr" ];then
  old_cidr=$(cat "$STAGE/original-p2p-cidr")
  if [ "$old_cidr" = 192.168.49.200/24 ];then
   ip addr add "$old_cidr" brd 192.168.49.255 dev p2p0 || result=1
  else result=1;fi
 fi
 old_name=$(cat "$STAGE/original-name")
 old_wfd=$(cat "$STAGE/original-wfd")
 old_disabled=$(cat "$STAGE/original-disabled")
 ok set device_name "$old_name" || result=1
 ok wfd_subelem_set 0 "$old_wfd" || result=1
 ok p2p_set disabled "$old_disabled" || result=1
 [ "$(ctrl get device_name)" = "$old_name" ] || result=1
 [ "$(ctrl wfd_subelem_get 0)" = "$old_wfd" ] || result=1
 [ "$(ctrl get p2p_disabled)" = "$old_disabled" ] || result=1
fi
if [ -f "$STAGE/lps-active" ];then
 lps_original=$(cat "$STAGE/lps-original" 2>/dev/null || :)
 case "$lps_original" in
  0|1|2) if bounded_run 10 /usr/bin/iwpriv p2p0 pm_set "lps=$lps_original";then
          rm -f "$STAGE/lps-active";echo "RADIO_LPS_RESTORED mode=$lps_original" >> "$STAGE/events.log"
         else echo RADIO_LPS_RESTORE_FAILED >> "$STAGE/events.log";result=1;fi;;
  *) echo RADIO_LPS_RESTORE_UNKNOWN >> "$STAGE/events.log";result=1;;
 esac
fi
if [ -f "$STAGE/station-quiet" ];then
 read station_pid station_tick < "$STAGE/station.identity"
 if [ "$(awk '{print $22}' /proc/"$station_pid"/stat 2>/dev/null)" = "$station_tick" ];then
  # Recovery may be retried after a logging/verification failure. Do not
  # disrupt a healthy station connection that the first attempt restored.
  if station_network_ready;then
   echo STATION_ALREADY_READY >> "$STAGE/events.log"
  elif [ "$(/usr/sbin/wpa_cli -p /tmp/doveos-wifi/ctrl -i wlan0 reassociate)" = OK ];then
   echo STATION_RECONNECT_RESUMED >> "$STAGE/events.log"
  else result=1;fi
 else result=1;fi
fi
[ "$display_retained" = 1 ] || signal_saved hp CONT
signal_saved monitor CONT
# Verify association, address, default route and router reachability.
station_result=0
if [ -f "$STAGE/station-was-connected" ];then
 station_restore_network || station_result=1
fi
if [ "$result" = 0 ] && [ -f "$STAGE/radio-owned" ];then
 # A late factory P2P default can explain the station route failure. The
 # guarded settlement may restore only that exact known idle pattern.
 if post_restore_settled;then station_result=0;else result=1;fi
fi
[ "$station_result" = 0 ] || result=1
if [ "$result" = 0 ] && [ "$(cat /tmp/dovedex-direct-owner/stage 2>/dev/null)" = "$STAGE" ];then
 rm -f /tmp/dovedex-direct-owner/stage
 rmdir /tmp/dovedex-direct-owner 2>/dev/null || result=1
fi
if [ "$result" = 0 ];then
 : > "$STAGE/restored";echo RESTORE_VERIFIED >> "$STAGE/events.log"
else
 echo RESTORE_NEEDS_CHECK >> "$STAGE/events.log"
fi
exit "$result"
