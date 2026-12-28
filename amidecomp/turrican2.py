"""Turrican II (Rainbow Arts, 1991): Dateitabelle der Trackloader-Disk und PAK+-Entpacker.

Tabelle ab 0x1600: Name[4], Offset, Laenge, Merker (0x100 = gepackt). MAIN ist der ungepackte
Hauptcode, wird nach 0xC0 geladen und enthaelt bei 0xDCC den Entpacker. Dieser arbeitet am Platz:
Die gepackten Daten liegen buendig am Ende des Zielpuffers.
"""
from __future__ import annotations

import struct
from dataclasses import dataclass

from . import emu

TABLE, TABLE_END = 0x1600, 0x17E0
MAIN_BASE, DEPACK, WORK = 0xC0, 0xDCC, 0x1F0000
DEPACK_CODE = bytes.fromhex("2f182f18303c04002649")
BUFFER = 0x40000


@dataclass
class DiskFile:
    name: str
    offset: int
    size: int
    flags: int
    data: bytes = b""
    status: str = ""


def detect(disk: bytes) -> bool:
    names = {disk[o:o + 4] for o in range(TABLE, TABLE_END, 16)}
    return {b"MAIN", b"L1-1", b"MUS1"} <= names


def entries(disk: bytes) -> list[DiskFile]:
    out = []
    for o in range(TABLE, TABLE_END, 16):
        name, off, size, flags = struct.unpack_from(">4sIII", disk, o)
        if not name.strip(b"\0") or not all(32 < b < 127 for b in name):
            break
        out.append(DiskFile(name.decode(), off, size, flags))
    return out


def depack(main: bytes, packed: bytes) -> bytes:
    total = struct.unpack_from(">I", packed)[0]
    if not len(packed) < total < 0x80000:
        raise emu.EmuError("kein gueltiger PAK-Kopf")
    m = emu.call({MAIN_BASE: main, BUFFER + total - len(packed): packed}, DEPACK,
                 {"a0": BUFFER + total - len(packed), "a1": BUFFER, "a2": WORK})
    return m.read(BUFFER, total)


def extract(disk: bytes) -> list[DiskFile]:
    files = entries(disk)
    main = next(f for f in files if f.name == "MAIN")
    code = disk[main.offset:main.offset + main.size]
    if code[DEPACK - MAIN_BASE:][:len(DEPACK_CODE)] != DEPACK_CODE:
        raise emu.EmuError("Entpacker nicht an der erwarteten Stelle, andere Turrican-II-Version?")
    for f in files:
        if f.offset + f.size > len(disk):
            f.status = "liegt nicht auf dieser Disk"
            continue
        f.data = disk[f.offset:f.offset + f.size]
        if not f.flags & 0x100 or f is main:
            f.status = "ungepackt"
            continue
        if f.data[:4] == code[:4]:
            f.status = "ungepackt (Code)"
            continue
        try:
            f.data = depack(code, f.data)
            f.status = "entpackt"
        except emu.EmuError as e:
            f.status = f"nicht entpackbar: {e}"
    return files
