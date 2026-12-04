#!/bin/sh
set -eu
DOVEOS_WORKSPACE=${DOVEOS_WORKSPACE:-$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)}
P=$DOVEOS_WORKSPACE/doveos_v2/moonlight-ui
B=$DOVEOS_WORKSPACE/moonlight_dock_prototype
arm-linux-gnueabihf-gcc -O2 -Wall -Wextra -Werror -I"$B/src/libgamestream" -I"$B/src/third_party/moonlight-common-c/src" "$P/host-control.c" -L"$B/build-armhf/libgamestream" -lgamestream -o "$P/host-control"
