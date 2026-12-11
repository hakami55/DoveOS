#!/bin/sh
# Runs in the native host root; stage only this app in RAM.
set -eu
umask 077
B=/media/usb0/DoveOS-v2/DeX-Legacy
D=/tmp/dex-legacy-native
M=/tmp/doveos-v2-root
action=${1:-start}
case "$action" in start|check);;*)exit 2;;esac
mkdir -p "$D"
test ! -e "$D/live-running" || { echo 'DeX is already running.';exit 2; }
mkdir "$D/setup-running" 2>/dev/null || { echo 'DeX is being prepared.';exit 2; }
trap 'rmdir "$D/setup-running" 2>/dev/null || :' EXIT
trap 'exit 143' INT TERM
(cd "$B";sha256sum -c files.sha256) > "$D/package-check.log" 2>&1
for name in transport player input libcrypto.so.0 libavformat.so.58 live.sh;do
 cp "$B/$name" "$D/$name.new.$$"
 expected=$(awk -v file="$name" '$2==file{print $1}' "$B/files.sha256")
 actual=$(sha256sum "$D/$name.new.$$");test "${actual%% *}" = "$expected"
 chmod 700 "$D/$name.new.$$";mv "$D/$name.new.$$" "$D/$name"
done
rmdir "$D/setup-running"
trap - EXIT
if [ "$action" = check ];then
 exec "$M/lib/ld-linux-armhf.so.3" --library-path "$D:$M/usr/lib/arm-linux-gnueabihf:$M/lib/arm-linux-gnueabihf:/usr/lib:/lib" "$D/transport" --list > "$D/device.log" 2>&1
fi
export DEX_LEGACY_SECONDS=0
exec /bin/sh "$D/live.sh" > "$D/live-launch.log" 2>&1
