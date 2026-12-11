#!/bin/sh
. "$(dirname -- "$0")/common.sh"
. "$STAGE/negotiation.sh"
[ "$1" = p2p0 ] || exit 0
[ ! -e "$STAGE/stop" ] && [ ! -e "$STAGE/restore-lock" ] || exit 0
set -f
# wpa_cli supplies the complete event as argument 2. Never log its PSK fields.
set -- $2
event=${1:-};peer=${2:-};role=${3:-}
case "$event" in
 P2P-DEVICE-FOUND)
  # Authorize the expected phone as soon as it is seen, before it taps the
  # display. The supplicant then answers its provision discovery and GO
  # negotiation itself. Live 7 Nov 2026 12:20Z: a p2p_connect sent in reaction
  # to the phone's request arrived mid-negotiation (GO_NEG -> IDLE -> CONNECT),
  # the phone's Confirm was lost and it waited 30 s as GO. "auth" never starts
  # a negotiation, it only permits the phone's own.
  case "$peer" in *[!0-9a-fA-F:]*|'') exit 1;;esac
  [ "${#peer}" = 17 ] || exit 1
  [ "$peer" = "$(cat "$STAGE/expected-peer")" ] || exit 0
  [ ! -e "$STAGE/connect-once" ] || exit 0
  mkdir "$STAGE/auth-once" 2>/dev/null || exit 0
  if ok p2p_connect "$peer" pbc auth go_intent=0;then
   : > "$STAGE/peer-authorized";echo P2P_PEER_PREAUTHORIZED >> "$STAGE/events.log"
  else rmdir "$STAGE/auth-once" 2>/dev/null;echo P2P_PREAUTHORIZE_FAILED >> "$STAGE/events.log";fi;;
 P2P-PROV-DISC-PBC-REQ|P2P-GO-NEG-REQUEST)
  case "$peer" in *[!0-9a-fA-F:]*|'') exit 1;;esac
  [ "${#peer}" = 17 ] || exit 1
  [ "$peer" = "$(cat "$STAGE/expected-peer")" ] || { echo OTHER_PEER_IGNORED >> "$STAGE/events.log";exit 0; }
  # Pre-authorized: send nothing that could reset the running negotiation.
  # An authorization still in flight gets up to 2 s to report its result.
  n=0;while [ -d "$STAGE/auth-once" ] && [ ! -f "$STAGE/peer-authorized" ] && [ "$n" -lt 2 ];do n=$((n+1));sleep 1;done
  if [ -f "$STAGE/peer-authorized" ];then
   mkdir "$STAGE/request-logged" 2>/dev/null && echo P2P_REQUEST_PREAUTHORIZED >> "$STAGE/events.log"
   exit 0
  fi
  mkdir "$STAGE/connect-once" 2>/dev/null || exit 0
  echo P2P_REQUEST_ACCEPTED >> "$STAGE/events.log"
  if ! ok p2p_connect "$peer" pbc go_intent=0;then
   negotiation_command_failed
  else echo P2P_CONNECT_REPLY_OK >> "$STAGE/events.log";fi;;
 P2P-GO-NEG-SUCCESS) negotiation_confirmed;;
 P2P-GROUP-STARTED)
  [ "$peer" = p2p0 ] || { echo UNEXPECTED_INTERFACE >> "$STAGE/events.log";touch "$STAGE/stop";exit 1; }
  echo "P2P_GROUP role=$role" >> "$STAGE/events.log"
  [ "$role" = client ] || { echo GO_ROLE_NOT_IN_THIS_PROBE >> "$STAGE/events.log";touch "$STAGE/stop";exit 1; }
  mkdir "$STAGE/dhcp-once" 2>/dev/null || exit 0
  # Keep the single radio on the group channel for the session. Earlier traces
  # show discovery listen and 490 ms extended-listen cycles on 2462 MHz while
  # the group ran on 5220 MHz, including the run that lost its M4 reply.
  # P2P_SET disabled 1 (DoveOS Wi-Fi pause) clears the same timing via
  # p2p_flush, so this is not a new radio state. Recorded for restoration.
  if ok p2p_stop_find;then echo P2P_FIND_STOPPED >> "$STAGE/events.log";fi
  if ok p2p_ext_listen;then : > "$STAGE/ext-listen-cleared";echo P2P_EXT_LISTEN_CLEARED >> "$STAGE/events.log";
  else echo P2P_EXT_LISTEN_CLEAR_FAILED >> "$STAGE/events.log";fi
  /bin/busybox udhcpc -f -n -q -B -t 5 -T 2 -i p2p0 -s "$STAGE/dhcp.sh" -p "$STAGE/dhcp.pid" >> "$STAGE/dhcp.log" 2>&1 &
  save_pid "$!" dhcp;;
 P2P-GO-NEG-FAILURE|P2P-GROUP-FORMATION-FAILURE|P2P-GROUP-REMOVED)
  echo "$event" >> "$STAGE/events.log";touch "$STAGE/stop";;
esac
