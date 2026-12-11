#!/bin/sh
# Cross-build the DoveDeX Direct dock input window (plain Xlib; see input_x11.c).
# input.c (GTK) is kept for reference: GTK clients crash during a DeX session.
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
LIBROOT=${DOVEOS_RUNTIME:-$HOME/doveos-v2-build/desktop-extracted}
CC=/opt/lapdock-focal-cross/usr/bin/arm-linux-gnueabihf-gcc
export LD_LIBRARY_PATH=/opt/lapdock-focal-cross/usr/lib/x86_64-linux-gnu
mkdir -p "$HERE/artifacts"
"$CC" --sysroot=/opt/lapdock-focal-cross -std=c11 -O2 -Wall -Wextra -Werror -Wno-misleading-indentation \
 -I"$LIBROOT/usr/include" "$HERE/input_x11.c" "$HERE/../dex-legacy/kms.c" "$HERE/../dex-legacy/json_fields.c" \
 -L"$LIBROOT/usr/lib/arm-linux-gnueabihf" -L"$LIBROOT/lib/arm-linux-gnueabihf" \
 -Wl,-rpath-link,"$LIBROOT/usr/lib/arm-linux-gnueabihf:$LIBROOT/lib/arm-linux-gnueabihf" -lX11 -o "$HERE/artifacts/input-armhf"
sha256sum "$HERE/artifacts/input-armhf"
