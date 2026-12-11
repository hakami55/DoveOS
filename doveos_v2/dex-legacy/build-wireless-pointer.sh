#!/bin/sh
# Rebuild the exact 8 ms helper used in the owner's two bounded comparisons.
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
output=${1:-$HERE/artifacts/wireless-input-8ms}
export LD_LIBRARY_PATH=/opt/lapdock-focal-cross/usr/lib/x86_64-linux-gnu
CC=/opt/lapdock-focal-cross/usr/bin/arm-linux-gnueabihf-gcc
"$CC" --sysroot=/opt/lapdock-focal-cross -std=c11 -O2 -Wall -Wextra -Werror \
 -I"$HERE/.." "$HERE/dex_input_matched_8ms.c" -ldl -lpthread -o "$output"
test "$(sha256sum "$output" | cut -d ' ' -f1)" = fde282e7ead63b3145ae64a4f0e3f63637c7885b06052ba5861ca93a932ae0ca
echo WIRELESS_POINTER_8MS_MATCHES_TESTED_BUILD
