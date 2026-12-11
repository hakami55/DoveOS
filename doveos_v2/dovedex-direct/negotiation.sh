#!/bin/sh
# A command FAIL can precede a successful incoming GO negotiation on this
# firmware. Wait briefly for that event; never treat FAIL itself as success.
# Control-socket errors and explicit channel/configuration failures still stop.
negotiation_command_failed(){
 case "$ctrl_result" in
  FAIL)
   ng_now=$(mono_seconds)
   case "$ng_now" in ''|*[!0-9]*)echo P2P_CLOCK_INVALID >> "$STAGE/events.log";touch "$STAGE/stop";return;;esac
   printf '%s\n' "$((ng_now+20))" > "$STAGE/connect-pending.new"
   mv "$STAGE/connect-pending.new" "$STAGE/connect-pending"
   echo P2P_CONNECT_REPLY_FAIL_WAITING_EVENT >> "$STAGE/events.log";;
  *)echo P2P_CONNECT_FAILED_UNEXPECTED_REPLY >> "$STAGE/events.log";touch "$STAGE/stop";;
 esac
}
negotiation_confirmed(){
 : > "$STAGE/negotiated"
 rm -f "$STAGE/connect-pending"
 echo P2P_NEGOTIATED >> "$STAGE/events.log"
}
negotiation_check(){
 [ ! -e "$STAGE/stop" ] || return 1
 [ -f "$STAGE/connect-pending" ] || return 0
 [ ! -f "$STAGE/negotiated" ] || return 0
 ng_deadline=$(cat "$STAGE/connect-pending" 2>/dev/null)
 ng_now=$(mono_seconds)
 # The action helper may confirm and remove the pending file during this read.
 [ ! -f "$STAGE/negotiated" ] || return 0
 case "$ng_deadline:$ng_now" in *[!0-9:]*|:*|*:)echo P2P_CLOCK_INVALID >> "$STAGE/events.log";touch "$STAGE/stop";return 1;;esac
 if [ "$ng_now" -ge "$ng_deadline" ];then
  echo P2P_CONNECT_EVENT_TIMEOUT >> "$STAGE/events.log"
  touch "$STAGE/stop"
  return 1
 fi
 return 0
}
