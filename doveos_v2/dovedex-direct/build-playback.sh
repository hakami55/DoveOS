#!/bin/sh
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$HERE/../.." && pwd)
F=$HOME/doveos-mpv-trial-20261007/bundle/lib
H=$HOME/doveplayer-sdk/root/usr/include/arm-linux-gnueabihf
export LD_LIBRARY_PATH=/opt/lapdock-focal-cross/usr/lib/x86_64-linux-gnu
CC=/opt/lapdock-focal-cross/usr/bin/arm-linux-gnueabihf-gcc
CFLAGS='--sysroot=/opt/lapdock-focal-cross -O2 -std=gnu11 -Wall -Wextra -march=armv7-a -mfpu=neon-vfpv4 -mfloat-abi=hard'
mkdir -p "$HERE/artifacts"
"$CC" $CFLAGS -Wno-deprecated-declarations -I"$H" -I"$HERE/../doveplayer" -I"$HERE/../dex-legacy" "$HERE/playback.c" -L"$F" -Wl,-rpath-link,"$F" -l:libavformat.so.58 -l:libavcodec.so.58 -l:libavutil.so.56 -l:libswresample.so.3 -lpthread -lm -o "$HERE/artifacts/playback-armhf"
"$CC" $CFLAGS -I"$ROOT/hp_lapdock_usb_research/wireless_updater_20260927/decoder_probe/include" "$HERE/broker/broker.c" -lpthread -ldl -rdynamic -o "$HERE/artifacts/broker-direct-armhf"
# Fault injection into the exact copied teardown implementation; no hardware.
"$CC" $CFLAGS -Werror -Wno-misleading-indentation "$HERE/broker/test_exit_guard.c" -o "$HERE/artifacts/test-exit-armhf"
qemu-arm -L /opt/lapdock-focal-cross "$HERE/artifacts/test-exit-armhf"
"$CC" $CFLAGS -Werror "$HERE/broker/test_frame_stats.c" -o "$HERE/artifacts/test-frame-stats-armhf"
qemu-arm -L /opt/lapdock-focal-cross "$HERE/artifacts/test-frame-stats-armhf"
sha256sum "$HERE/artifacts/playback-armhf" "$HERE/artifacts/broker-direct-armhf"
