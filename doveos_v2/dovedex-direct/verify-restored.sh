#!/bin/sh
# Read-only recovery verification followed by release of this trial's control
# record. Never removes a hardware/display marker or changes network state.
set -u
. "$(dirname -- "$0")/common.sh"
. "$STAGE/station-recovery.sh"
fail(){ echo "LATE_RESTORE_CHECK_FAILED $1";exit 1; }
test -f "$STAGE/stop" || fail not_stopped
test ! -e "$STAGE/restore-lock" || fail restoration_running
test "$(cat /tmp/dovedex-direct-owner/stage 2>/dev/null)" = "$STAGE" || fail owner_mismatch
for label in owner guard events receiver player broker dhcp;do
 if [ -r "$STAGE/$label.identity" ];then
  read p tick < "$STAGE/$label.identity"
  case "$p:$tick" in *[!0-9:]*|:*|*:)fail bad_identity;;esac
  test "$(awk '{print $22}' /proc/"$p"/stat 2>/dev/null)" != "$tick" || fail "active_$label"
 fi
done
for label in hp monitor;do
 read p tick < "$STAGE/$label.identity" || fail missing_original
 test "$(awk '{print $22}' /proc/"$p"/stat 2>/dev/null)" = "$tick" || fail changed_original
 state=$(awk '{print $3}' /proc/"$p"/stat)
 case "$state" in S|R|D);;*)fail original_not_resumed;;esac
done
for marker in /tmp/doveos-direct-display /tmp/doveplayer/broker-child.pid /tmp/doveplayer/playing /tmp/doveplayer/retained;do
 test ! -e "$marker" || fail hardware_marker_present
done
# Teardown evidence is required only when the broker opened a decoder session.
# A session that ended before video (no SHARED/ACQUIRED lines) owns no hardware;
# the absent markers above already verify that.
if [ -f "$STAGE/broker.log" ] && grep -qE '^(DOVEPLAYER_DISPLAY_ACQUIRED|SHARED_SESSION_REAPED)' "$STAGE/broker.log";then
 grep -q 'DOVEPLAYER_TEARDOWN_COMPLETE$' "$STAGE/broker.log" || fail no_teardown
 grep -q '^DOVEPLAYER_DISPLAY_RELEASED$' "$STAGE/broker.log" || fail no_display_release
 grep -q '^SHARED_SESSION_REAPED status=0$' "$STAGE/broker.log" || fail no_clean_reap
fi
test "$(ctrl get device_name)" = "$(cat "$STAGE/original-name")" || fail name
test "$(ctrl wfd_subelem_get 0)" = "$(cat "$STAGE/original-wfd")" || fail wfd
test "$(ctrl get p2p_disabled)" = "$(cat "$STAGE/original-disabled")" || fail disabled
now_cidr=$(ip -4 addr show p2p0 | awk '/inet / {print $2}');original_cidr=$(cat "$STAGE/original-p2p-cidr")
# Same two known HP idle states as preflight/post-restore (see post-restore.sh).
if [ "$now_cidr" != "$original_cidr" ];then
 [ -z "$original_cidr" ] && [ "$now_cidr" = 192.168.49.200/24 ] || fail p2p_address
fi
test "$(cat /sys/class/net/p2p0/carrier)" = 0 || fail p2p_active
station_network_ready || fail station_network
sleep 2
station_network_ready || fail station_network_second_check
rm /tmp/dovedex-direct-owner/stage && rmdir /tmp/dovedex-direct-owner || fail owner_release
touch "$STAGE/restored"
echo RESTORE_LATE_VERIFIED >> "$STAGE/events.log"
echo RESTORE_LATE_VERIFIED
