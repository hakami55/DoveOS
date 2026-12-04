#!/bin/sh
set -eu
DOVEOS_WORKSPACE=${DOVEOS_WORKSPACE:-$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)}
B=$DOVEOS_WORKSPACE
Q=$B/doveos_v2/doveplayer
D=$HOME/doveos-v2-build/desktop-extracted
F=$HOME/doveos-mpv-trial-20261007/bundle/lib
H=$HOME/doveplayer-sdk/root/usr/include/arm-linux-gnueabihf
export LD_LIBRARY_PATH=/opt/lapdock-focal-cross/usr/lib/x86_64-linux-gnu
CC=/opt/lapdock-focal-cross/usr/bin/arm-linux-gnueabihf-gcc
CFLAGS='--sysroot=/opt/lapdock-focal-cross -O2 -std=gnu11 -Wall -Wextra -march=armv7-a -mfpu=neon-vfpv4 -mfloat-abi=hard'
"$CC" $CFLAGS -I"$B/hp_lapdock_usb_research/wireless_updater_20260927/decoder_probe/include" "$Q/broker.c" -lpthread -ldl -rdynamic -o "$Q/doveplayer-broker" 2>"$Q/broker-build.log"
"$CC" $CFLAGS -Werror -I"$B/analysis/gpu-integration-20261007/include" "$Q/audio-host.c" -ldl -o "$Q/doveplayer-audio"
"$CC" $CFLAGS -Wno-deprecated-declarations -I"$H" "$Q/player.c" -L"$F" -Wl,-rpath-link,"$F" -l:libavformat.so.58 -l:libavcodec.so.58 -l:libavutil.so.56 -l:libswresample.so.3 -lpthread -lm -o "$Q/doveplayer-core"
if [ -f "$Q/ui.c" ];then sh "$B/doveos_v2/sdk/build-app.sh" "$Q/ui.c" "$Q/doveplayer-ui";fi
