#!/bin/sh
. "$(dirname -- "$0")/common.sh"
# Bound in seconds from trial.sh: 200 for probes, session bound + 120, or 0 for
# an unbounded session. The guard always restores when the owner disappears
# or the stop flag appears; only the absolute timer is optional.
bound=$(cat "$STAGE/guard-limit" 2>/dev/null || echo 200)
case "$bound" in ''|*[!0-9]*) bound=200;;esac
count=0
while { [ "$bound" = 0 ] || [ "$count" -lt "$bound" ]; } && [ ! -e "$STAGE/restored" ];do
 read p tick < "$STAGE/owner.identity"
 [ "$(awk '{print $22}' /proc/"$p"/stat 2>/dev/null)" = "$tick" ] || break
 [ ! -e "$STAGE/stop" ] || break
 count=$((count+1));sleep 1
done
sh "$STAGE/restore.sh" >> "$STAGE/guard.log" 2>&1
