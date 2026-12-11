#!/bin/sh
set -eu
DOVEOS_WORKSPACE=${DOVEOS_WORKSPACE:-$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)}
B=$DOVEOS_WORKSPACE
Q=$B/doveos_v2/dex-legacy
F=$HOME/doveos-mpv-trial-20261007/bundle/lib
H=$HOME/doveplayer-sdk/root/usr/include/arm-linux-gnueabihf
export LD_LIBRARY_PATH=/opt/lapdock-focal-cross/usr/lib/x86_64-linux-gnu
CC=/opt/lapdock-focal-cross/usr/bin/arm-linux-gnueabihf-gcc
"$CC" --sysroot=/opt/lapdock-focal-cross -O2 -std=gnu11 -Wall -Wextra -Werror -Wno-misleading-indentation -Wno-deprecated-declarations -I"$H" -I"$B/doveos_v2/doveplayer" "$Q/live_player.c" -L"$F" -Wl,-rpath-link,"$F" -l:libavformat.so.58 -l:libavcodec.so.58 -l:libavutil.so.56 -l:libswresample.so.3 -lpthread -lm -o "$Q/artifacts/dex-legacy-player"
sh "$B/doveos_v2/sdk/build-app.sh" "$Q/live_input.c" "$Q/artifacts/dex-legacy-input" "$Q/kms.c" "$Q/json_fields.c" -Wno-misleading-indentation
sh "$B/doveos_v2/sdk/build-app.sh" "$Q/ui.c" "$Q/artifacts/dex-legacy-ui" -Wno-misleading-indentation
