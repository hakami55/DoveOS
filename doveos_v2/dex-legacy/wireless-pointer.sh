#!/bin/sh
# Shared, read-only selection. Source from the preflight and native host.
# Only the exact value 8 opts in. All other values keep the original helper.
dex_pointer_select(){
 dex_pointer_ms=16
 dex_pointer_file="$1/dex-input"
 dex_pointer_hash=4435fe26c8587a6edec0e15a72f63801153e00ffab33ddb70b2e7f6a550844ee
 if [ "$(cat "$1/home/legacy-wireless-pointer-ms" 2>/dev/null)" = 8 ];then
  dex_pointer_ms=8
  dex_pointer_file="$1/DeX-Legacy/wireless-input-8ms"
  dex_pointer_hash=fde282e7ead63b3145ae64a4f0e3f63637c7885b06052ba5861ca93a932ae0ca
 fi
 if [ "$(sha256sum "$dex_pointer_file" 2>/dev/null | cut -d ' ' -f1)" != "$dex_pointer_hash" ];then
  echo "Wireless DeX ${dex_pointer_ms} ms mouse component is missing or differs. Check the app installation." >&2
  return 1
 fi
}
