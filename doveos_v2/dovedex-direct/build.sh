#!/bin/sh
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
mkdir -p "$HERE/artifacts"
# Full-support receiver links the accepted dex-legacy Samsung mouse encoder.
gcc -std=c11 -O2 -Wall -Wextra -Werror -Wno-misleading-indentation "$HERE/receiver.c" "$HERE/../dex-legacy/uibc.c" -o "$HERE/artifacts/receiver-host"
CC=/opt/lapdock-focal-cross/usr/bin/arm-linux-gnueabihf-gcc
export LD_LIBRARY_PATH=/opt/lapdock-focal-cross/usr/lib/x86_64-linux-gnu
"$CC" --sysroot=/opt/lapdock-focal-cross -std=c11 -O2 -Wall -Wextra -Werror -Wno-misleading-indentation -mno-unaligned-access "$HERE/receiver.c" "$HERE/../dex-legacy/uibc.c" -o "$HERE/artifacts/receiver-armhf"
cd "$HERE"
python3 "$HERE/test_receiver.py" "$HERE/artifacts/receiver-host"
python3 "$HERE/test_receiver.py" qemu-arm -L /opt/lapdock-focal-cross "$HERE/artifacts/receiver-armhf"
python3 "$HERE/test_uibc_session.py" "$HERE/artifacts/receiver-host"
python3 "$HERE/test_uibc_session.py" qemu-arm -L /opt/lapdock-focal-cross "$HERE/artifacts/receiver-armhf"
gcc -std=c11 -O2 -Wall -Wextra -Werror "$HERE/test_uibc_direct.c" -o "$HERE/artifacts/test-uibc-direct"
"$HERE/artifacts/test-uibc-direct"
sha256sum "$HERE/artifacts/receiver-armhf"
gcc -std=c11 -O2 -Wall -Wextra -Werror "$HERE/events.c" -o "$HERE/artifacts/events-host"
"$CC" --sysroot=/opt/lapdock-focal-cross -std=c11 -O2 -Wall -Wextra -Werror -mno-unaligned-access "$HERE/events.c" -o "$HERE/artifacts/events-armhf"
python3 "$HERE/test_events.py" "$HERE/artifacts/events-host"
python3 "$HERE/test_events.py" qemu-arm -L /opt/lapdock-focal-cross "$HERE/artifacts/events-armhf"
sha256sum "$HERE/artifacts/events-armhf"
