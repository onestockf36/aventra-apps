#!/bin/sh
# Builds the Hindsight worker without the QNX SDK. Uses GCC for 32-bit ARM Linux (Debian and Ubuntu:
# gcc-arm-linux-gnueabi) as a plain ARM compiler, with the declarations and entry code in this folder.
# usage: build.sh OUTPUT   CROSS=prefix overrides arm-linux-gnueabi-; ARM_CC and ARM_LD override each tool
set -eu
here="$(cd "$(dirname "$0")" && pwd)"
src="$here/../src"
cross="${CROSS:-arm-linux-gnueabi-}"
cc="${ARM_CC:-${cross}gcc}"
ld="${ARM_LD:-${cross}ld}"
out="$1"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

flags="-std=c99 -O2 -Wall -Wextra -Werror -ffreestanding -nostdinc -fno-pic -fno-pie -fno-stack-protector
 -fno-asynchronous-unwind-tables -fno-unwind-tables -march=armv7-a -marm -mfloat-abi=soft -mno-unaligned-access
 -U__linux__ -Ulinux -U__gnu_linux__"
includes="-isystem $("$cc" -print-file-name=include) -I$here/include -I$src"

# Link stubs: only names, so the linker records which QNX library provides each function.
printf '%s\n' _init_libc _exit alarm signal write unlink rename fopen fclose fread fwrite snprintf vsnprintf strtoul \
    memcpy memmove memset memcmp strlen strcmp strncmp strcpy nanosleep dlopen dlsym dlclose dlerror \
    pthread_create pthread_join pthread_mutex_lock pthread_mutex_unlock > "$work/names"
{
    echo '.text'
    while read -r name; do printf '.global %s\n.type %s, %%function\n%s: bx lr\n' "$name" "$name" "$name"; done < "$work/names"
} > "$work/libc.S"
echo '.text' > "$work/empty.S"
"$cc" -c "$work/libc.S" -o "$work/libc.o"
"$cc" -c "$work/empty.S" -o "$work/empty.o"
stub() { "$ld" -shared --hash-style=sysv -soname "$1" "$2" -o "$work/$1"; }
stub libm.so.2 "$work/empty.o"
stub libsocket.so.3 "$work/empty.o"
stub libc.so.3 "$work/libc.o"

objects=
for file in "$here/start.S" "$here/shim.c" "$src/hindsight_worker.c" "$src/camera_request.c" \
            "$src/most/dsi_client.c" "$src/most/dsi_bind.c"; do
    object="$work/$(basename "$file").o"
    # shellcheck disable=SC2086
    "$cc" $flags $includes -c "$file" -o "$object"
    "${cross}objcopy" --remove-section=.note.GNU-stack "$object"   # SDK workers carry only QNX's own stack note
    objects="$objects $object"
done
# libsocket is listed although nothing here calls it: the DSI library uses it without listing it itself.
# shellcheck disable=SC2086
"$ld" -e _start -dynamic-linker /usr/lib/ldqnx.so.2 --hash-style=sysv --build-id=none -z norelro \
    -z max-page-size=0x1000 -z common-page-size=0x1000 -z noseparate-code -Ttext-segment=0x100000 --no-as-needed \
    $objects "$work/libm.so.2" "$work/libsocket.so.3" "$work/libc.so.3" \
    "$("$cc" -print-libgcc-file-name)" -o "$work/worker"
python3 "$here/check_elf.py" "$work/worker"
install -m 755 "$work/worker" "$out"
