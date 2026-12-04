#!/bin/sh
set -eu
DOVEOS_WORKSPACE=${DOVEOS_WORKSPACE:-$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)}
BASE=$DOVEOS_WORKSPACE/moonlight_dock_prototype
arm-linux-gnueabihf-gcc -O2 -Wall -Wextra -Werror \
  -I"$BASE/src/libgamestream" \
  -I"$BASE/src/third_party/moonlight-common-c/src" \
  "$BASE/pair_only.c" -L"$BASE/build-armhf/libgamestream" -lgamestream \
  -o "$BASE/dock-moonlight-pair"
arm-linux-gnueabihf-readelf -h "$BASE/dock-moonlight-pair" | grep 'Machine:'
