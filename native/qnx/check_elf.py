#!/usr/bin/env python3
"""Check that a worker built without the QNX SDK has the shape of the shipped SDK-built workers."""
import struct
import sys
from pathlib import Path

INTERPRETER = b"/usr/lib/ldqnx.so.2\0"
NEEDED = ["libm.so.2", "libsocket.so.3", "libc.so.3"]
E_FLAGS = 0x05000002
STACK_NOTE = struct.pack("<3I4s2I", 4, 8, 3, b"QNX\0", 0, 0x1000)
PT_LOAD, PT_DYNAMIC, PT_INTERP, PT_NOTE, PT_PHDR = 1, 2, 3, 4, 6
# Every dynamic tag used by the shipped workers. A newer tag could confuse the 2010-era loader.
TAGS = {0, 1, 2, 3, 4, 5, 6, 7, 10, 11, 12, 13, 17, 18, 19, 20, 21, 23, 25, 26, 27, 28,
        0x6FFFFFF0, 0x6FFFFFFE, 0x6FFFFFFF}
R_ARM_JUMP_SLOT = 22


def check(data):
    """Return the image with SDK-compatible header flags; raise ValueError on any difference that matters."""
    if data[:8] != b"\x7fELF\x01\x01\x01\0":
        raise ValueError("not a little-endian ELF32 file")
    kind, machine, _, entry, phoff, _, flags, _, phsize, count = struct.unpack_from("<HHIIIIIHHH", data, 16)
    if (kind, machine, phsize) != (2, 40, 32) or flags >> 24 != 5 or flags & 0x400:
        raise ValueError("not a soft-float ARM EABI5 executable")
    segments = [struct.unpack_from("<8I", data, phoff + 32 * i) for i in range(count)]
    known = {PT_LOAD, PT_DYNAMIC, PT_INTERP, PT_NOTE, PT_PHDR}
    if any(s[0] not in known for s in segments):
        raise ValueError("unexpected program header")
    loads = [s for s in segments if s[0] == PT_LOAD]
    if len(loads) != 2 or loads[0][2] != 0x100000 or any(s[7] != 0x1000 or (s[1] - s[2]) % 0x1000 for s in loads):
        raise ValueError("unexpected load segments")
    if loads[0][6] != 5 or loads[1][6] != 6 or not loads[0][2] <= entry < loads[0][2] + loads[0][4]:
        raise ValueError("unexpected segment permissions or entry point")

    def part(kind):
        found = [s for s in segments if s[0] == kind]
        if len(found) != 1:
            raise ValueError(f"expected one program header of type {kind}")
        return data[found[0][1]:found[0][1] + found[0][4]]

    def at(address, size):
        for _, offset, start, _, filesize, *_ in loads:
            if start <= address and address + size <= start + filesize:
                return data[offset + address - start:offset + address - start + size]
        raise ValueError("address outside the file")

    if part(PT_INTERP) != INTERPRETER or part(PT_NOTE) != STACK_NOTE:
        raise ValueError("wrong interpreter or stack note")
    dynamic = list(struct.iter_unpack("<II", part(PT_DYNAMIC)))
    unknown = {tag for tag, _ in dynamic} - TAGS
    if unknown:
        raise ValueError(f"unexpected dynamic tags: {sorted(map(hex, unknown))}")
    table = dict(dynamic)
    strings = at(table[5], table[10])

    def text(offset):
        return strings[offset:strings.index(b"\0", offset)].decode("ascii")

    if [text(value) for tag, value in dynamic if tag == 1] != NEEDED:
        raise ValueError("wrong library list")
    if table.get(18):
        raise ValueError("data imports are not allowed: their layout belongs to the SDK")
    relocations = struct.iter_unpack("<II", at(table[23], table[2]))
    if any(info & 0xFF != R_ARM_JUMP_SLOT for _, info in relocations):
        raise ValueError("unexpected relocation")
    return data[:36] + struct.pack("<I", E_FLAGS) + data[40:]


if __name__ == "__main__":
    path = Path(sys.argv[1])
    try:
        path.write_bytes(check(path.read_bytes()))
    except (ValueError, KeyError) as error:
        sys.exit(f"{path.name}: {error}")
