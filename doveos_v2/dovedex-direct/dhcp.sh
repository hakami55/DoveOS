#!/bin/sh
. "$(dirname -- "$0")/common.sh"
[ "${interface:-}" = p2p0 ] || exit 2
case "$1" in
 deconfig) exit 0;;
 bound|renew)
  ipv4 "${ip:-}" && ipv4 "${subnet:-}" || exit 3
  peer=${router%% *}
  [ -n "$peer" ] || peer=${serverid:-}
  ipv4 "$peer" || exit 3
  [ ! -e "$STAGE/stop" ] && [ ! -e "$STAGE/restore-lock" ] || exit 4
  ifconfig p2p0 "$ip" netmask "$subnet" up || exit 5
  # No default route, resolver, station interface or saved profile changes.
  printf '%s %s\n' "$ip" "$peer" > "$STAGE/addresses.new"
  mv "$STAGE/addresses.new" "$STAGE/addresses"
  echo DHCP_BOUND >> "$STAGE/events.log";;
esac
