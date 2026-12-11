#!/bin/sh
# Enter from native host root. Reuse the boot-initialized HP Miracast receiver.
# The existing desktop's dex action owns teardown and desktop restoration.
set -eu
ROOT=/media/usb0/DoveOS-v2
M=/tmp/doveos-v2-root
action=${1:-check}
case "$action" in check|start);;*)exit 2;;esac
umask 077
mkdir -p /tmp/dex-legacy-native
exec > /tmp/dex-legacy-native/wireless-launch.log 2>&1
fail(){ echo "$1" >&2;exit 2; }
test ! -e /tmp/dex-legacy-native/live-running || fail 'Exit USB DeX first.'
test ! -e /tmp/dex-legacy-native/setup-running || fail 'Wait for USB preparation to finish.'
test ! -e /tmp/doveos-direct-display || fail 'Exit the current fullscreen player first.'
test ! -e /tmp/doveos-dex-host.pid || fail 'A Wireless DeX handoff is already active.'
test -S /var/run/wpa_supplicant/p2p0 || fail 'Native Wi-Fi Direct control is unavailable.'
test -p /tmp/divine || fail 'Native receiver input is unavailable.'
receiver=$(pidof wfd_dfb 2>/dev/null || :)
case "$receiver" in ''|*[!0-9]*)fail 'The initialized HP receiver is unavailable.';;esac
test "$(sha256sum /usr/local/bin/IMS_Modules/wfd_dfb | cut -d ' ' -f1)" = cb3b26154ce5f07113c614a2d7f03c59ac113333340f96966c31f9e7cdb295c2 || fail 'This HP receiver build has not been qualified.'
test -p /tmp/aeicmdpipe || fail 'HP wireless receiver startup is incomplete.'
command_handles=0
for handle in /proc/"$receiver"/fd/*;do
 if test "$(readlink "$handle" 2>/dev/null || :)" = /tmp/aeicmdpipe;then
  command_handles=$((command_handles+1))
 fi
done
test "$command_handles" -ge 2 || fail 'HP wireless receiver command service is unavailable.'
verify(){ test "$(sha256sum "$ROOT/$1" | cut -d ' ' -f1)" = "$2" || fail "Wireless DeX component differs: $1"; }
verify dex-v2-host.sh 96c03fccddf41074e119d9555c81e37ead62749bbc7800c4bca369967ba17325
verify dex-input 4435fe26c8587a6edec0e15a72f63801153e00ffab33ddb70b2e7f6a550844ee
verify DeX-Legacy/wireless-pointer.sh b44bfeff2751372e7cd4628af5dc558f2c644f677fc2749a80f0a610c513e7e2
. "$ROOT/DeX-Legacy/wireless-pointer.sh"
dex_pointer_select "$ROOT" || fail 'Check the Wireless DeX mouse component before starting.'
echo "WIRELESS_DEX_MOUSE_UPDATE_MS=$dex_pointer_ms"
verify dex-keyboard-route 594b73c45de1d8ab3dd66d14320756b6de1eb6f398f32b0e30750db354d71466
verify moonlight-quit-combo b70fb56d1cfb16bb120cddb23528aee26a93fd61dfa1c65d714818c644742f79
test -x /tmp/drmosa-usb-menu-runtime/lib/ld-linux-armhf.so.3 || fail 'Native application runtime is unavailable.'
test -r "$M/usr/bin/jwm" || fail 'The DoveOS desktop is unavailable.'
grep -q 'dex-v2-host.sh' "$ROOT/start-desktop.sh" || fail 'This desktop does not support the Wireless DeX handoff.'
echo WIRELESS_DEX_COMPONENTS_VERIFIED
test "$action" != check || exit 0
# The launcher asks the owner to save work before reaching this point.
tmp=/tmp/doveos-v2-action.next.$$
umask 077
printf 'dex\n' > "$tmp"
mv "$tmp" /tmp/doveos-v2-action
chroot "$M" /bin/sh -c 'DISPLAY=:7 LD_LIBRARY_PATH=/usr/lib/arm-linux-gnueabihf:/lib/arm-linux-gnueabihf jwm -exit'
