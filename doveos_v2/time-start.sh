#!/bin/sh
M=/tmp/doveos-v2-root
T=/tmp/doveos-theme
P=/tmp/doveos-timekeeper.pid
cp "$T/wifi-dhcp.sh" /tmp/drmosa-usb-menu-runtime/wifi-dhcp.sh
if [ -f "$P" ] && kill -0 "$(cat "$P")" 2>/dev/null;then exit 0;fi
cp "$T/doveos-timekeeper" /tmp/doveos-timekeeper
chmod 700 /tmp/doveos-timekeeper
/tmp/doveos-timekeeper --restore
# The Wi-Fi manager owns the wlan0 DHCP client when its daemon is alive. Only
# run the one-shot fallback when no owned client exists, so two clients never
# negotiate the same lease at once.
wifi_dhcp_owned(){
 pid=$(cat /tmp/doveos-wifi/dhcp.pid 2>/dev/null)
 case "$pid" in ''|*[!0-9]*) return 1;;esac
 [ "$pid" -gt 1 ] && kill -0 "$pid" 2>/dev/null &&
  tr '\000' ' ' < "/proc/$pid/cmdline" 2>/dev/null | grep -qF /tmp/doveos-wifi/dhcp.pid
}
(
 if [ -f /tmp/doveos-wifi/lease ] && [ ! -f /tmp/doveos-wifi/router ] && ! wifi_dhcp_owned;then
  /bin/busybox udhcpc -B -n -q -t 2 -T 2 -i wlan0 -s /tmp/drmosa-usb-menu-runtime/wifi-dhcp.sh >/tmp/doveos-time-dhcp.log 2>&1 || :
 fi
 exec /tmp/doveos-timekeeper --daemon
) >/tmp/doveos-timekeeper.log 2>&1 </dev/null &
echo $! > "$P"
