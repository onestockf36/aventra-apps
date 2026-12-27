#!/bin/sh
# Runs the finished ARM worker file with qemu-arm. This covers the entry code, calling convention, library
# loading and struct offsets; it does not show that QNX accepts the file.
# usage: test_hindsight_arm.sh WORKER   (CROSS, ARM_CC, ARM_LIBS and QEMU override the tools)
set -eu
here="$(cd "$(dirname "$0")" && pwd)"
cc="${ARM_CC:-${CROSS:-arm-linux-gnueabi-}gcc}"
qemu="${QEMU:-qemu-arm}"
libs="${ARM_LIBS:-$(dirname "$("$cc" -print-file-name=libc.so.6)")}"
root="$(mktemp -d)"
trap 'rm -rf "$root"' EXIT
mkdir -p "$root/usr/lib" "$root/lib" "$root/data"
cp -L "$libs/libc.so.6" "$root/lib/"
cp -L "$libs/ld-linux.so.3" "$root/lib/"
cp -L "$libs/ld-linux.so.3" "$root/usr/lib/ldqnx.so.2"
echo 'typedef int empty;' > "$root/empty.c"
library() {   # NAME SOURCE
    "$cc" -shared -fPIC -marm -march=armv7-a -mfloat-abi=soft -Wall -Wextra -Werror -nostdlib -I"$here/../src" \
        -Wl,-soname,"$1" "$2" "$root/lib/libc.so.6" -lgcc -o "$root/lib/$1"
}
library libm.so.2 "$root/empty.c"
library libsocket.so.3 "$root/empty.c"
library libc.so.3 "$here/arm_qnx_libc.c"

run() { HINDSIGHT_TRACE="$root/trace" "$qemu" -L "$root" -E LD_LIBRARY_PATH="$root/lib" "$worker" --host 169.254.199.99 "$@" --dir "$root/data"; }
expect() {
    if [ "$1" != "$2" ]; then printf 'FAIL arm worker: expected "%s", got "%s"\n' "$2" "$1"; exit 1; fi
}
worker="$1"
run --mode 0 > "$root/out" || true
expect "$(cat "$root/out")" "Run Setup first."
run --mode 1 --seconds 1 > "$root/out" 2> "$root/err" || true
expect "$(cat "$root/out")" "No car network access on this iDrive."
grep -q "MOST unavailable" "$root/err"

library libsys_dsi_base.cpp-ne.so.4 "$here/arm_fake_dsi.c"
run --mode 1 --seconds 1 > "$root/out"
expect "$(cat "$root/out")" "Camera request saved. Try Open camera."
expect "$(tr '\n' ' ' < "$root/data/CamDeck.request")" "camdeck1 0123 c0 03 c05 2 0105 end "
[ ! -e "$root/trace" ] || { echo "FAIL arm worker: Setup sent a command"; exit 1; }
run --mode 0 > "$root/out"
expect "$(cat "$root/out")" "Camera request sent."
case "$(cat "$root/trace")" in
    *2301*c003050c02*0105) ;;
    *) printf 'FAIL arm worker: sent %s\n' "$(cat "$root/trace")"; exit 1 ;;
esac
echo "PASS Hindsight ARM worker"
