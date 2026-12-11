#!/bin/sh
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
OUT=${1:?output directory required}
mkdir -p "$OUT"
D=$HOME/doveos-v2-build/desktop-extracted
CC=/opt/lapdock-focal-cross/usr/bin/arm-linux-gnueabihf-gcc
gcc -std=c11 -O2 -Wall -Wextra -Werror "$HERE/tests/touchpad_drag_test.c" -o "$OUT/touchpad-drag-test"
"$OUT/touchpad-drag-test"
BRIDGE_OUTPUT="$OUT/x11-bridge" sh "$HERE/build_bridge.sh"
"$CC" --sysroot=/opt/lapdock-focal-cross -std=c11 -O2 -Wall -Wextra -Werror \
 -march=armv7-a -mfpu=neon-vfpv4 -mfloat-abi=hard -DCLICKPAD_RAM_TRIAL \
 -I"$D/usr/include" -I"$HERE/../usb_desktop_poc/third_party/libyuv/include" \
 "$HERE/gpu/desktop/gpu_input.c" -L"$D/usr/lib/arm-linux-gnueabihf" -L"$D/lib/arm-linux-gnueabihf" \
 -Wl,-rpath-link,"$D/usr/lib/arm-linux-gnueabihf:$D/lib/arm-linux-gnueabihf" \
 -lX11 -lXtst -lXfixes -lpthread -ldl -o "$OUT/gpu-input"
"$CC" --sysroot=/opt/lapdock-focal-cross -std=c11 -O2 -Wall -Wextra -Werror \
 -march=armv7-a -mfpu=neon-vfpv4 -mfloat-abi=hard "$HERE/clickpad_ram_read.c" -o "$OUT/clickpad-reader"
"$CC" --sysroot=/opt/lapdock-focal-cross -std=c11 -O2 -Wall -Wextra -Werror \
 "$HERE/tests/touchpad_drag_test.c" -o "$OUT/touchpad-drag-test-arm"
