#!/bin/sh
STAGE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
case "$STAGE" in /tmp/dovedex-direct-trial-*) ;; *) echo INVALID_STAGE >&2; exit 2;;esac
PATH=/usr/sbin:/usr/bin:/sbin:/bin
export PATH STAGE
umask 077
ctrl(){ /usr/sbin/wpa_cli -p /var/run/wpa_supplicant -i p2p0 "$@"; }
ok(){ ctrl_result=$(ctrl "$@" 2>&1); [ "$ctrl_result" = OK ]; }
mono_seconds(){ awk '{print int($1)}' /proc/uptime; }
save_pid(){
 p=$1; label=$2
 case "$p" in ''|*[!0-9]*) return 1;; esac
 [ "$p" -gt 1 ] || return 1
 tick=$(awk '{print $22}' /proc/"$p"/stat) || return 1
 printf '%s %s\n' "$p" "$tick" > "$STAGE/$label.identity"
}
signal_saved(){
 label=$1; sig=$2
 [ -r "$STAGE/$label.identity" ] || return 0
 read p tick < "$STAGE/$label.identity"
 case "$p:$tick" in *[!0-9:]*|:*) return 1;; esac
 [ "$(awk '{print $22}' /proc/"$p"/stat 2>/dev/null)" = "$tick" ] || return 0
 kill -"$sig" "$p" 2>/dev/null || :
}
ipv4(){
 printf '%s\n' "$1" | awk -F. 'NF!=4 {exit 1} {for(i=1;i<=4;i++)if($i !~ /^[0-9]+$/ || $i>255)exit 1}'
}
# Run a command for at most $1 seconds (driver private ioctls can block).
bounded_run(){
 br_limit=$1;shift
 "$@" >/dev/null 2>&1 &
 br_pid=$!;br_n=0
 while kill -0 "$br_pid" 2>/dev/null;do
  [ "$br_n" -lt "$br_limit" ] || { kill -9 "$br_pid" 2>/dev/null;wait "$br_pid" 2>/dev/null;return 124; }
  br_n=$((br_n+1));sleep 1
 done
 wait "$br_pid"
}
