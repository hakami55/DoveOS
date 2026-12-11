#!/bin/sh
# Sourced by trial/restore. No profile, DNS or interface reset is performed here.
station_state_now(){ /usr/sbin/wpa_cli -p /tmp/doveos-wifi/ctrl -i wlan0 status | sed -n 's/^wpa_state=//p'; }
station_carrier_now(){ cat /sys/class/net/wlan0/carrier 2>/dev/null; }
station_ipv4_now(){ ip -4 addr show dev wlan0 | awk '/inet / {print $2;exit}'; }
station_gateway_now(){ ip route show default dev wlan0 | awk '$1=="default" && $2=="via" {print $3;exit}'; }
station_selected_route_now(){ ip route get 1.1.1.1 2>/dev/null; }
# Read-only one-word summary of the first unmet readiness condition, for logs.
station_not_ready_reason(){
 [ "$(station_state_now)" = COMPLETED ] || { echo "state_$(station_state_now)";return; }
 [ "$(station_carrier_now)" = 1 ] || { echo no_carrier;return; }
 [ -n "$(station_ipv4_now)" ] || { echo no_address;return; }
 sr_why_gw=$(station_gateway_now);[ -n "$sr_why_gw" ] || { echo no_default_route;return; }
 station_selected_route_now | grep -q "dev wlan0" || { echo route_not_wlan0;return; }
 station_ping "$sr_why_gw" || { echo router_no_reply;return; }
 echo transient
}
# Any reply of three (busybox exits 0 when at least one arrives): one lost
# ICMP packet on Wi-Fi is not a network failure (live 7 Nov 2026 rechecks).
station_ping(){ ping -I wlan0 -c 3 -W 1 "$1" >/dev/null 2>&1; }
station_wait(){ sleep 1; }
station_network_ready(){
 [ "$(station_state_now)" = COMPLETED ] && [ "$(station_carrier_now)" = 1 ] || return 1
 sr_cidr=$(station_ipv4_now);sr_ip=${sr_cidr%/*};sr_prefix=${sr_cidr#*/}
 [ "$sr_ip" != "$sr_cidr" ] && ipv4 "$sr_ip" || return 1
 case "$sr_prefix" in ''|*[!0-9]*)return 1;;esac
 [ "$sr_prefix" -ge 1 ] && [ "$sr_prefix" -le 30 ] || return 1
 sr_gateway=$(station_gateway_now);ipv4 "$sr_gateway" || return 1
 # A lower-metric default on idle p2p0 can coexist with the station route.
 # Bound-interface router ping alone would miss that broken Internet route.
 # route get only queries the kernel; no packet is sent to this address.
 station_selected_route_now | awk -v gateway="$sr_gateway" '
  {for(i=1;i<NF;i++){if($i=="dev")dev=$(i+1);if($i=="via")via=$(i+1)}}
  END{exit !(dev=="wlan0" && via==gateway)}' || return 1
 station_ping "$sr_gateway"
}
station_dhcp_identity(){
 case "$1" in ''|*[!0-9]*)return 1;;esac
 [ "$1" -gt 1 ] || return 1
 tr '\000' '\n' < /proc/"$1"/cmdline | grep -qx udhcpc &&
 tr '\000' '\n' < /proc/"$1"/cmdline | grep -qx /tmp/doveos-wifi/dhcp.pid &&
 tr '\000' '\n' < /proc/"$1"/cmdline | grep -qx /tmp/doveos-wifi/wifi-dhcp.sh
}
station_renew_owned(){
 [ -r "$STAGE/station_dhcp.identity" ] || return 1
 read sr_pid sr_tick < "$STAGE/station_dhcp.identity"
 case "$sr_pid:$sr_tick" in *[!0-9:]*|:*)return 1;;esac
 [ "$(awk '{print $22}' /proc/"$sr_pid"/stat 2>/dev/null)" = "$sr_tick" ] || return 1
 station_dhcp_identity "$sr_pid" || return 1
 kill -USR1 "$sr_pid"
}
station_restore_network(){
 sr_associated=0;sr_attempt=0
 while [ "$sr_attempt" -lt 15 ];do
  if [ "$(station_state_now)" = COMPLETED ] && [ "$(station_carrier_now)" = 1 ];then sr_associated=1;break;fi
  sr_attempt=$((sr_attempt+1));station_wait
 done
 if [ "$sr_associated" != 1 ];then echo STATION_LINK_NOT_RESTORED >> "$STAGE/events.log";return 1;fi
 echo STATION_LINK_RESTORED >> "$STAGE/events.log"
 if station_network_ready;then echo STATION_NETWORK_RESTORED >> "$STAGE/events.log";return 0;fi
 # A reused/replaced PID must never receive this signal. Its new owner may
 # still restore the link normally; allow the bounded verification below.
 if station_renew_owned;then echo STATION_DHCP_RENEW_REQUESTED >> "$STAGE/events.log"
 else echo STATION_DHCP_RENEW_SKIPPED_IDENTITY >> "$STAGE/events.log";fi
 sr_attempt=0
 while [ "$sr_attempt" -lt 30 ];do
  if station_network_ready;then echo STATION_NETWORK_RESTORED >> "$STAGE/events.log";return 0;fi
  sr_attempt=$((sr_attempt+1));station_wait
 done
 echo STATION_NETWORK_NOT_RESTORED >> "$STAGE/events.log"
 return 1
}
