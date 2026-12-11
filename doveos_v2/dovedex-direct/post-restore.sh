#!/bin/sh
# Observe after HP resumes: its delayed address assignment can undo an earlier
# successful restore. Do not silently repair an unknown new owner or route.
post_restore_cidr(){ ip -4 addr show p2p0 | awk '/inet / {print $2}'; }
post_restore_carrier(){ cat /sys/class/net/p2p0/carrier 2>/dev/null; }
post_restore_wait(){ sleep 5; }
post_restore_routes(){ ip route | awk '$1=="default" && $3=="p2p0" {print}'; }
post_restore_stock_hash(){ sha256sum /etc/network/udhcpc_p2p.script | awk '{print $1}'; }
post_restore_dhcp_failed(){ [ "$(cat /tmp/dhcpstatus 2>/dev/null)" = fail ]; }
post_restore_stock_busy(){
 for pr_pid in $(pidof udhcpc);do
  tr '\000' '\n' < /proc/"$pr_pid"/cmdline | grep -qx /etc/network/udhcpc_p2p.script || continue
  if tr '\000' '\n' < /proc/"$pr_pid"/cmdline | grep -qx p2p0;then
   printf 'FACTORY_DHCP_ACTIVE pid=%s parent=%s\n' "$pr_pid" "$(awk '{print $4}' /proc/"$pr_pid"/stat)" >> "$STAGE/events.log"
   return 0
  fi
 done
 return 1
}
post_restore_identity(){
 [ "$(cat /tmp/dovedex-direct-owner/stage 2>/dev/null)" = "$STAGE" ] || return 1
 [ ! -e /tmp/doveos-direct-display ] && [ ! -e /tmp/doveplayer/broker-child.pid ] || return 1
 read pr_pid pr_tick < "$STAGE/hp.identity" || return 1
 [ "$(awk '{print $22}' /proc/"$pr_pid"/stat 2>/dev/null)" = "$pr_tick" ] || return 1
 [ "$(awk '{print $3}' /proc/"$pr_pid"/stat)" != T ]
}
post_restore_p2p_state(){ ctrl status | sed -n 's/^wpa_state=//p'; }
post_restore_repair_factory_fallback(){
 # Exact factory deconfig hook sets random 169.254/16 plus default dev p2p0.
 # Only restore this known idle failure after its DHCP worker has finished.
 # No script overlay, receiver kill, radio reset, or unrelated route removal.
 post_restore_identity || return 1
 [ "$(post_restore_stock_hash)" = 3e58cec00d65dc7e54201d17651884b6d4b1cf7f3e821bc9050bd2d7ec0f86fe ] || return 1
 [ "$(cat "$STAGE/original-p2p-cidr")" = 192.168.49.200/24 ] || return 1
 [ "$(post_restore_carrier)" = 0 ] || return 1
 case "$(post_restore_p2p_state)" in SCANNING|DISCONNECTED);;*)return 1;;esac
 pr_cidr=$(post_restore_cidr)
 printf '%s\n' "$pr_cidr" | awk -F'[./]' 'NF!=5 {exit 1} {exit !($1==169 && $2==254 && $3~/^[0-9]+$/ && $4~/^[0-9]+$/ && $3>=1 && $3<=253 && $4>=1 && $4<=253 && $5==16)}' || return 1
 [ "$(post_restore_routes | awk '{$1=$1;print}')" = 'default dev p2p0' ] || return 1
 post_restore_stock_busy && return 2
 post_restore_dhcp_failed || return 1
 ip route del default dev p2p0 || return 1
 ip addr del "$pr_cidr" dev p2p0 || return 1
 ip addr add 192.168.49.200/24 brd 192.168.49.255 dev p2p0 || return 1
 echo FACTORY_IDLE_DHCP_FALLBACK_RESTORED >> "$STAGE/events.log"
}
post_restore_network_ready(){
 [ -r "$STAGE/original-p2p-cidr" ] || return 1
 pr_original=$(cat "$STAGE/original-p2p-cidr");pr_now=$(post_restore_cidr)
 # Preflight accepts two known HP idle states: no address, or 192.168.49.200/24.
 # From "no address", HP re-adding its own idle address after resume is normal
 # (observed live 7 Nov 2026 12:22Z); any other address remains a change.
 if [ "$pr_now" != "$pr_original" ];then
  [ -z "$pr_original" ] && [ "$pr_now" = 192.168.49.200/24 ] || return 1
 fi
 [ "$(post_restore_carrier)" = 0 ] || return 1
 # A station probe failure is not evidence that P2P acquired a new address.
 # Keep observing it within the bound; never invoke address repair for it.
 if [ -f "$STAGE/station-was-connected" ];then station_network_ready || return 2;fi
 return 0
}
post_restore_settled(){
 pr_count=0;pr_elapsed=0;pr_repaired=0
 # 45 seconds continuously healthy; at most 110 seconds including a finished
 # stock DHCP fallback. Never repeatedly fight another network owner.
 while [ "$pr_elapsed" -le 22 ];do
  post_restore_network_ready
  pr_network_rc=$?
  if [ "$pr_network_rc" = 2 ];then
   pr_count=0
   pr_why=unknown
   if command -v station_not_ready_reason >/dev/null 2>&1;then pr_why=$(station_not_ready_reason);fi
   echo "RESTORE_STATION_RECHECK reason=$pr_why" >> "$STAGE/events.log"
  elif [ "$pr_network_rc" != 0 ];then
   [ "$pr_repaired" = 0 ] || { echo RESTORE_NETWORK_CHANGED_TWICE >> "$STAGE/events.log";return 1; }
   post_restore_repair_factory_fallback
   pr_repair_rc=$?
   case "$pr_repair_rc" in
    0)pr_repaired=1;pr_count=0;;
    2)pr_count=0;;
    *)echo RESTORE_NETWORK_CHANGED_AFTER_RESUME >> "$STAGE/events.log";return 1;;
   esac
  else
   [ "$pr_count" = 9 ] && { echo RESTORE_NETWORK_SETTLED_45S >> "$STAGE/events.log";return 0; }
   pr_count=$((pr_count+1))
  fi
  [ "$pr_elapsed" = 22 ] && break
  post_restore_wait
  pr_elapsed=$((pr_elapsed+1))
 done
 echo RESTORE_NETWORK_SETTLE_TIMEOUT >> "$STAGE/events.log"
 return 1
}
