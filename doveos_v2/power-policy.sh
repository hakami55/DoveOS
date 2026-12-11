#!/bin/sh
# DoveOS power policy hook. Called by the power manager (stock namespace) as
#   power-policy.sh <blank|wake|ac|battery|unknown|exit> <ac|battery|unknown> <idle_bt_off 0|1>
# on every screen-off/wake and charger transition. It never blocks the caller
# for long and never suspends Linux. Everything here is reversible on wake.
#
# Actions
#   idle_bt_off=1, screen off on battery, no active Bluetooth link and no
#   saved input device waiting: power the Bluetooth controller down; wake or
#   charger power brings it back up. Default off (DOVE_POWER3 third flag).
#   home/power-cpu1-offline present: take the second core offline while the
#   screen is off on battery; wake brings it back. Opt-in file, default off.
# The CPU governor and clock cap are handled inside the power manager itself.
PATH=/usr/local/bin/bluetooth:/usr/bin:/bin:/usr/sbin:/sbin
export PATH
umask 077
event=${1:-};power=${2:-unknown};bt_idle=${3:-0}
S=/tmp/doveos-power-policy
H=/media/usb0/DoveOS-v2/home
mkdir -p "$S"
log(){ printf '%s %s %s: %s\n' "$(cut -d ' ' -f1 /proc/uptime)" "$event" "$power" "$1" >> "$S/log"; }
status(){ printf '%s\n' "$1" > "$S/status.next";mv "$S/status.next" "$S/status"; }
bt_linked(){ hcitool con 2>/dev/null | grep -Eq 'state 1([[:space:]]|$)'; }
bt_wanted(){
    for kind in mouse keyboard;do
        d=$(cat /tmp/doveos-bluetooth/input-services/$kind/desired 2>/dev/null)
        [ -z "$d" ] || return 0
    done
    return 1
}
bt_down(){
    [ -d /sys/class/bluetooth/hci0 ] || return 0
    [ ! -e "$S/bt-off" ] || return 0
    if bt_linked || bt_wanted;then log 'Bluetooth kept on: link or saved input device present';return 0;fi
    if hciconfig hci0 down >/dev/null 2>&1;then : > "$S/bt-off";log 'Bluetooth radio powered down';else log 'Bluetooth down failed';fi
}
bt_up(){
    [ -e "$S/bt-off" ] || return 0
    rm -f "$S/bt-off"
    # The owner switched Bluetooth off in Settings: never power it back up.
    if [ -e /media/usb0/DrMoSa/Bluetooth/radio-off ];then log 'Bluetooth kept off (Settings switch)';return 0;fi
    if hciconfig hci0 up >/dev/null 2>&1;then log 'Bluetooth radio powered up';else log 'Bluetooth up failed';fi
}
cpu1_offline(){
    [ -e "$H/power-cpu1-offline" ] || return 0
    [ -w /sys/devices/system/cpu/cpu1/online ] || return 0
    [ "$(cat /sys/devices/system/cpu/cpu1/online 2>/dev/null)" = 1 ] || return 0
    if printf '0\n' > /sys/devices/system/cpu/cpu1/online 2>/dev/null;then : > "$S/cpu1-off";log 'cpu1 offline';else log 'cpu1 offline failed';fi
}
cpu1_online(){
    [ -e "$S/cpu1-off" ] || return 0
    rm -f "$S/cpu1-off"
    if printf '1\n' > /sys/devices/system/cpu/cpu1/online 2>/dev/null;then log 'cpu1 online';else log 'cpu1 online failed';fi
}
# Low-battery warning box inside the desktop (2026-11-10). The binary is
# hash-checked against power-policy.sha256, run from RAM (USB is noexec),
# one box at a time, never waited on.
P=/media/usb0/DoveOS-v2/Power
alert(){
    want=$(awk '$2=="battery-alert"{print $1}' "$P/power-policy.sha256" 2>/dev/null)
    [ -n "$want" ] && [ -r "$P/battery-alert" ] || { log 'battery alert unavailable';return 0; }
    cp "$P/battery-alert" /tmp/doveos-battery-alert.next || return 0
    [ "$(sha256sum /tmp/doveos-battery-alert.next | cut -d ' ' -f1)" = "$want" ] || { rm -f /tmp/doveos-battery-alert.next;log 'battery alert hash mismatch';return 0; }
    chmod 755 /tmp/doveos-battery-alert.next && mv /tmp/doveos-battery-alert.next /tmp/doveos-battery-alert
    old=$(cat "$S/alert.pid" 2>/dev/null)
    case "$old" in ''|*[!0-9]*) ;; *) kill "$old" 2>/dev/null || :;;esac
    M=/tmp/doveos-v2-root
    [ -x "$M/usr/bin/env" ] || { log 'desktop not running; no battery box';return 0; }
    setsid chroot "$M" /usr/bin/env DISPLAY=:7 HOME=/root GTK_PATH=/tmp/doveos-theme/gtk-modules \
        GDK_PIXBUF_MODULE_FILE=/tmp/doveos-v2-pixbuf.cache /tmp/doveos-battery-alert "$1" </dev/null >/dev/null 2>&1 &
    echo $! > "$S/alert.pid"
    log "battery alert shown: $1"
}
case "$event" in
 low10)
    alert 'Battery low: 10%. Connect the charger.'
    status 'Battery low (10%).'
    ;;
 low5)
    alert 'Battery very low: 5%. Connect the charger now. At 3% DoveOS saves, closes and releases the USB to protect your files.'
    status 'Battery very low (5%).'
    ;;
 critical)
    # 3% for a minute on battery: close DoveOS and release the system USB
    # through the verified Power helper (same path as Safe unmount).
    log 'critical battery: requesting DoveOS close and USB release'
    sync
    if sh "$P/host.sh" --request battery >> "$S/log" 2>&1;then log 'battery release accepted';else log 'battery release refused; retry in 60 s';fi
    ;;
 blank)
    if [ "$power" = battery ];then
        [ "$bt_idle" = 1 ] && bt_down
        cpu1_offline
        status 'Screen off on battery: idle power policy applied.'
    else
        status 'Screen off while charging: no extra policy.'
    fi
    ;;
 wake|ac|exit)
    bt_up;cpu1_online
    status "Awake ($power): full policy restored."
    ;;
 battery|unknown)
    status "Power source: $power."
    ;;
 *) exit 2;;
esac
# Keep the log small.
if [ "$(wc -l < "$S/log" 2>/dev/null || echo 0)" -gt 400 ];then tail -n 200 "$S/log" > "$S/log.next" && mv "$S/log.next" "$S/log";fi
exit 0
