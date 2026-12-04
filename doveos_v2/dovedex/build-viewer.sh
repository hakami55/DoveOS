#!/bin/sh
set -eu
DOVEOS_WORKSPACE=${DOVEOS_WORKSPACE:-$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)}
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
SDKROOT=${DOVEOS_SDK_SYSROOT:-$HOME/doveos-gtk-sdk/sysroot}
LIBROOT=${DOVEOS_RUNTIME:-$HOME/doveos-v2-build/desktop-extracted}
CC=${DOVEOS_CC:-/opt/lapdock-focal-cross/usr/bin/arm-linux-gnueabihf-gcc}
export PKG_CONFIG_LIBDIR="$SDKROOT/usr/lib/arm-linux-gnueabihf/pkgconfig:$SDKROOT/usr/share/pkgconfig"
export PKG_CONFIG_SYSROOT_DIR="$SDKROOT"
export LD_LIBRARY_PATH=/opt/lapdock-focal-cross/usr/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
source=${1:-$HERE/../settings_gtk.c}
output=${2:-$HERE/../artifacts/doveos-settings-ui}
cflags=$(pkg-config --cflags gtk+-2.0)
libs=$(pkg-config --libs gtk+-2.0)
# GTK2 itself marks a few header declarations deprecated with newer GCC.
"$CC" --sysroot=/opt/lapdock-focal-cross -std=c11 -O2 -Wall -Wextra -Werror -Wno-deprecated-declarations \
 $cflags -I"$DOVEOS_WORKSPACE/doveos_v2/sdk" -I"$LIBROOT/usr/include" "$source" \
 -L"$LIBROOT/usr/lib/arm-linux-gnueabihf" -L"$LIBROOT/lib/arm-linux-gnueabihf" \
 -Wl,-rpath-link,"$LIBROOT/usr/lib/arm-linux-gnueabihf:$LIBROOT/lib/arm-linux-gnueabihf" \
 $libs -lX11 -lpthread -ldl -o "$output"
file "$output"
