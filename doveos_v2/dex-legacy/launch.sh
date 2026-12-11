#!/bin/sh
# Entered from the DoveOS desktop runtime.
set -eu
B=/media/usb0/DoveOS-v2/DeX-Legacy
R=/tmp/dex-legacy-ui
mkdir -p "$R"
(cd "$B";sha256sum -c files.sha256) >/dev/null
cp "$B/ui" "$R/ui.new.$$"
expected=$(awk '$2=="ui"{print $1}' "$B/files.sha256")
actual=$(sha256sum "$R/ui.new.$$");test "${actual%% *}" = "$expected"
chmod 755 "$R/ui.new.$$";mv "$R/ui.new.$$" "$R/ui"
export DISPLAY=:7 HOME=/root GTK_PATH=/tmp/doveos-theme/gtk-modules
export GDK_PIXBUF_MODULE_FILE=/tmp/doveos-v2-pixbuf.cache
export LD_LIBRARY_PATH=/usr/lib/arm-linux-gnueabihf:/lib/arm-linux-gnueabihf
exec "$R/ui"
